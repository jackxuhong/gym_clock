#include "i18n.h"
#include <stdio.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

using std::wstring;
namespace fs = std::filesystem;
typedef std::map<wstring, wstring> Strings;

static Strings g_en, g_cur;
static wstring g_code, g_log;
static std::set<wstring> g_logged;

static wstring trim(const wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n\xFEFF"), b = s.find_last_not_of(L" \t\r\n");
    return a == wstring::npos ? L"" : s.substr(a, b - a + 1);
}
static Strings readFile(const fs::path& p) {
    Strings m;
    FILE* f = _wfopen(p.c_str(), L"r, ccs=UTF-8");
    if (!f) return m;
    wchar_t b[2048];
    while (fgetws(b, 2048, f)) {
        wstring s = trim(b);
        size_t i = s.find(L'=');
        if (s.empty() || s[0] == L'#' || i == wstring::npos) continue;
        m[trim(s.substr(0, i))] = trim(s.substr(i + 1));
    }
    fclose(f);
    return m;
}

std::vector<Lang> langList(const wstring& dir) {
    std::vector<Lang> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == L".txt") {
            Strings m = readFile(e.path());
            wstring code = e.path().stem().wstring();
            v.push_back({ code, m.count(L"lang.name") ? m[L"lang.name"] : code });
        }
    // a fixed order, not the folder's: a profile's name falls back through the languages in this order
    std::sort(v.begin(), v.end(), [](const Lang& a, const Lang& b) { return a.code < b.code; });
    return v;
}

wstring langMatch(const std::vector<Lang>& langs, const wstring& locale) {
    auto has = [&](const wstring& c) { for (auto& l : langs) if (_wcsicmp(l.code.c_str(), c.c_str()) == 0) return true; return false; };
    if (has(locale)) return locale;
    wstring first = locale.substr(0, locale.find(L'-'));
    if (first == L"zh" && (locale == L"zh-TW" || locale == L"zh-HK" || locale == L"zh-MO" || locale.find(L"Hant") != wstring::npos) && has(L"zh-Hant"))
        return L"zh-Hant";
    for (auto& l : langs)
        if (_wcsicmp(l.code.substr(0, l.code.find(L'-')).c_str(), first.c_str()) == 0) return l.code;
    return L"en";
}

bool langLoad(const wstring& dir, const wstring& code, const wstring& logFile) {
    g_log = logFile;
    g_en = readFile(fs::path(dir) / L"en.txt");
    g_cur = code == L"en" ? Strings() : readFile(fs::path(dir) / (code + L".txt"));
    g_code = code == L"en" || !g_cur.empty() ? code : L"en";
    return !g_en.empty();
}
const wstring& langCode() { return g_code; }

static const wstring* find(const Strings& m, const wstring& k) {
    auto i = m.find(k);
    return i == m.end() ? nullptr : &i->second;
}
// The current language's suffixed key, then its plain key, then the same in English.
static wstring lookup(const wstring& key, const wchar_t* suffix) {
    for (const Strings* m : { &g_cur, &g_en }) {
        if (suffix)
            if (auto v = find(*m, key + suffix)) return *v;
        if (auto v = find(*m, key)) return *v;
    }
    if (g_logged.insert(key).second && !g_log.empty())
        if (FILE* f = _wfopen(g_log.c_str(), L"a, ccs=UTF-8")) { fwprintf(f, L"missing string: %ls\n", key.c_str()); fclose(f); }
    return key;
}
static wstring fill(wstring s, const std::vector<wstring>& args) {
    for (size_t i = 0; i < args.size(); i++) {
        wstring tag = L"{" + std::to_wstring(i) + L"}";
        for (size_t p = s.find(tag); p != wstring::npos; p = s.find(tag, p + args[i].size())) s.replace(p, tag.size(), args[i]);
    }
    return s;
}
wstring tr(const wchar_t* key, std::initializer_list<wstring> args) { return fill(lookup(key, nullptr), args); }
wstring trn(const wchar_t* key, long long n, std::initializer_list<wstring> more) {
    std::vector<wstring> args = { std::to_wstring(n) };
    args.insert(args.end(), more);
    return fill(lookup(key, n == 1 ? L".one" : L".other"), args);
}
std::map<wstring, wstring> langStrings(const wstring& dir, const wstring& code) { return readFile(fs::path(dir) / (code + L".txt")); }
