// Auto-update over HTTPS from the repo's GitHub Releases (see update.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <atomic>
#include <mutex>
#include <thread>
#include "update.h"
#include "version.h"
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

using std::string;
using std::wstring;

static const wchar_t* kLatest = L"https://api.github.com/repos/jackxuhong/gym_clock/releases/latest";
static std::atomic<Update> g_state{ Update::None };
static std::mutex g_m;  // guards g_rel and g_err
static Release g_rel;
static wstring g_err;

static wstring wide(const string& s) {
    wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], (int)w.size());
    return w;
}

// GETs an https URL into *body; true on 200. WinHTTP follows GitHub's redirect from a download link to its file server.
static bool get(const wstring& url, const wchar_t* headers, string* body) {
    wchar_t host[256], path[4096];
    URL_COMPONENTS u = { sizeof u };
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;  // with the query string, since lpszExtraInfo isn't asked for
    u.dwUrlPathLength = 4096;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return false;
    bool ok = false;
    HINTERNET s = WinHttpOpen(L"GymClock", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = nullptr, r = nullptr;
    if (s) {
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;  // GitHub needs TLS 1.2; ask for it rather than rely on 8.1's defaults
        WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls);
        WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
        c = WinHttpConnect(s, host, u.nPort, 0);
    }
    if (c) r = WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    DWORD status = 0, len = sizeof status;
    if (r && WinHttpSendRequest(r, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr) &&
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX) &&
        status == 200) {
        body->clear();
        char buf[16384];
        DWORD n;
        while ((ok = WinHttpReadData(r, buf, sizeof buf, &n) != FALSE) && n && body->size() < 50000000) body->append(buf, n);
        ok = ok && body->size() < 50000000;
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}

static string sha256(const string& d) {
    string hex;
    BCRYPT_ALG_HANDLE a;
    BCRYPT_HASH_HANDLE h;
    UCHAR out[32];
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return hex;
    if (BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        if (BCryptHashData(h, (PUCHAR)d.data(), (ULONG)d.size(), 0) == 0 && BCryptFinishHash(h, out, sizeof out, 0) == 0)
            for (UCHAR b : out) { char x[3]; sprintf(x, "%02x", b); hex += x; }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(a, 0);
    return hex;
}

// Runs a command line and waits for it; true if it exits with 0.
static bool run(wstring cmd, DWORD flags, bool wait) {
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi)) return false;
    DWORD code = 0;
    if (wait) { WaitForSingleObject(pi.hProcess, 120000); GetExitCodeProcess(pi.hProcess, &code); }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

bool updateCheck(const wstring& exeDir, bool quiet) {
    if (GetFileAttributesW((exeDir + L"\\uninstall.cmd").c_str()) == INVALID_FILE_ATTRIBUTES) return false;  // a development copy
    Update s = g_state;
    if (s == Update::Checking || s == Update::Downloading || s == Update::Installing) return true;
    g_state = Update::Checking;
    std::thread([quiet] {
        string j;
        Release r;
        if (!get(kLatest, L"Accept: application/vnd.github+json\r\n", &j) || !parseRelease(j, &r)) { g_state = quiet ? Update::None : Update::CheckFailed; return; }
        if (versionNumber(r.version) <= versionNumber(APP_VERSION)) { g_state = quiet ? Update::None : Update::UpToDate; return; }
        { std::lock_guard<std::mutex> l(g_m); g_rel = r; }
        g_state = Update::Available;
    }).detach();
    return true;
}

Update updateState() { return g_state; }
wstring updateVersion() { std::lock_guard<std::mutex> l(g_m); return wide(g_rel.version); }
wstring updateError() { std::lock_guard<std::mutex> l(g_m); return g_err; }

void updateInstall() {
    Update was = g_state;
    if (was != Update::Available && was != Update::Failed) return;
    g_state = Update::Downloading;
    std::thread([] {
        Release r;
        { std::lock_guard<std::mutex> l(g_m); r = g_rel; }
        auto fail = [](const wchar_t* why) { std::lock_guard<std::mutex> l(g_m); g_err = why; g_state = Update::Failed; };
        string zip;
        if (!get(wide(r.url), WINHTTP_NO_ADDITIONAL_HEADERS, &zip)) return fail(L"update.err.download");
        if (sha256(zip) != r.sha256) return fail(L"update.err.damaged");
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        wstring dir = wstring(tmp) + L"GymClock-update", zipPath = dir + L".zip";
        HANDLE f = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD n = 0;
        bool wrote = f != INVALID_HANDLE_VALUE && WriteFile(f, zip.data(), (DWORD)zip.size(), &n, nullptr) && n == zip.size();
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (!wrote) return fail(L"update.err.save");
        // Paths go through the environment so quotes in them can't break the command. The tablet's PowerShell 4 has no
        // Expand-Archive, but Windows 8.1's .NET 4.5 can unzip.
        SetEnvironmentVariableW(L"GC_ZIP", zipPath.c_str());
        SetEnvironmentVariableW(L"GC_DIR", dir.c_str());
        if (!run(L"powershell -NoProfile -Command \"Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $env:GC_DIR; "
                 L"Add-Type -AssemblyName System.IO.Compression.FileSystem; [IO.Compression.ZipFile]::ExtractToDirectory($env:GC_ZIP, $env:GC_DIR)\"",
                 CREATE_NO_WINDOW, true))
            return fail(L"update.err.unzip");
        // install.cmd /update waits for this app to quit, then copies the files and starts the new version.
        if (!run(L"cmd /c \"\"" + dir + L"\\install.cmd\" /update\"", CREATE_NEW_CONSOLE, false))
            return fail(L"update.err.start");
        g_state = Update::Installing;
    }).detach();
}
