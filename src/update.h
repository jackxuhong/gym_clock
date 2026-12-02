#pragma once
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <string>

// Auto-update: at startup, and when Check for updates is tapped in Settings, asks GitHub for the latest release on a
// background thread. If it's newer, the app offers it; updateInstall() downloads the zip, checks its SHA-256, unzips it
// and starts its install.cmd /update, which waits for the app to quit, copies the files and starts the new version.
enum class Update { None, Checking, UpToDate, CheckFailed, Available, Downloading, Failed, Installing };
// False for a development copy (no uninstall.cmd next to the exe), which never updates. `quiet` (the startup check) ends
// in None instead of UpToDate or CheckFailed. Does nothing while a check or install is under way.
bool updateCheck(const std::wstring& exeDir, bool quiet = true);
Update updateState();
std::wstring updateVersion();  // the newer version, e.g. L"1.1.0"
std::wstring updateError();    // why the last updateInstall() failed, as a string key (update.err.*)
void updateInstall();          // state goes Downloading, then Installing (the app should quit) or Failed

// ---- pure helpers, checked by selftest

// "v1.2.3" or "1.2.3" as one comparable number, -1 if it isn't one.
inline long versionNumber(const std::string& s) {
    int a, b, c;
    char extra;
    if (sscanf(s.c_str() + (!s.empty() && s[0] == 'v'), "%d.%d.%d%c", &a, &b, &c, &extra) != 3) return -1;
    if (a < 0 || b < 0 || c < 0 || a > 999 || b > 999 || c > 999) return -1;
    return a * 1000000L + b * 1000L + c;
}

// The string value of the first "key" at or after `from`, with *at just past it. False if there's no such key, or its
// value isn't a plain string. shortcut: no escapes inside values; the fields read here (tags, file names, URLs, digests) have none.
inline bool jsonString(const std::string& j, const char* key, size_t from, std::string* out, size_t* at) {
    size_t p = j.find("\"" + std::string(key) + "\"", from);
    if (p == std::string::npos) return false;
    p += strlen(key) + 2;
    while (p < j.size() && isspace((unsigned char)j[p])) p++;
    if (p >= j.size() || j[p++] != ':') return false;
    while (p < j.size() && isspace((unsigned char)j[p])) p++;
    if (p >= j.size() || j[p++] != '"') return false;
    size_t e = j.find('"', p);
    if (e == std::string::npos || j.find('\\', p) < e) return false;
    *out = j.substr(p, e - p);
    *at = e + 1;
    return true;
}

// From GitHub's releases/latest reply: the version, and the URL and SHA-256 of its GymClock-<version>.zip.
struct Release { std::string version, url, sha256; };
inline bool parseRelease(const std::string& j, Release* r) {
    std::string tag, name, digest;
    size_t at = 0;
    if (!jsonString(j, "tag_name", 0, &tag, &at) || versionNumber(tag) < 0) return false;
    r->version = tag.substr(tag[0] == 'v');
    std::string zip = "GymClock-" + r->version + ".zip";
    for (at = 0; jsonString(j, "name", at, &name, &at);) {
        if (name != zip) continue;
        // In an asset, "digest" and "browser_download_url" come after "name".
        size_t a = at;
        if (!jsonString(j, "digest", a, &digest, &a) || digest.compare(0, 7, "sha256:") != 0) return false;
        r->sha256 = digest.substr(7);
        return jsonString(j, "browser_download_url", at, &r->url, &a) && r->url.compare(0, 8, "https://") == 0;
    }
    return false;
}
