// UI strings from lang\<code>.txt ("key = value" lines, UTF-8). English is always loaded underneath, so a key
// missing from the current language shows in English and is logged once, never blank. A new language is a new file.
#pragma once
#include <string>
#include <vector>
#include <initializer_list>
#include <map>

struct Lang { std::wstring code, name; };
std::vector<Lang> langList(const std::wstring& dir);
// Best file for a locale name like "zh-CN": exact, then zh-TW/HK/MO -> zh-Hant, then same first part, then "en".
std::wstring langMatch(const std::vector<Lang>& langs, const std::wstring& locale);
bool langLoad(const std::wstring& dir, const std::wstring& code, const std::wstring& logFile);
const std::wstring& langCode();

// tr(L"key"); tr(L"key", { a, b }) fills {0} {1}; trn(L"key", n, ...) uses "key.one" when n is 1, else "key.other",
// else "key", and fills {0} with n.
std::wstring tr(const wchar_t* key, std::initializer_list<std::wstring> args = {});
std::wstring trn(const wchar_t* key, long long n, std::initializer_list<std::wstring> more = {});
// One language file's strings as they are, without English underneath.
std::map<std::wstring, std::wstring> langStrings(const std::wstring& dir, const std::wstring& code);
