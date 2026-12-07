#include "store.h"
#include <windows.h>
#include <stdio.h>
#include <algorithm>
#include <filesystem>
#include <set>
#include <utility>

namespace fs = std::filesystem;
using std::wstring;
typedef std::vector<std::pair<wstring, wstring>> Pairs;  // in file order: some keys repeat

static wstring g_dir;
static void importStrength();
void storeInit(const wstring& d) {
    g_dir = d;
    std::error_code ec;
    fs::create_directories(fs::path(d) / L"History", ec);
    importStrength();
}
const wstring& dataDir() { return g_dir; }
static fs::path at(const wchar_t* name) { return fs::path(g_dir) / name; }

static wstring trimNl(wstring s) { while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back(); return s; }
// Reads key=value lines; a blank line ends a block (pushed as an empty key).
static Pairs readPairs(const fs::path& p) {
    Pairs v;
    FILE* f = _wfopen(p.c_str(), L"r, ccs=UTF-8");
    if (!f) return v;
    wchar_t b[2048];
    while (fgetws(b, 2048, f)) {
        wstring s = trimNl(b);
        size_t i = s.find(L'=');
        if (s.empty()) v.push_back({ L"", L"" });
        else if (i != wstring::npos) v.push_back({ s.substr(0, i), s.substr(i + 1) });
    }
    fclose(f);
    return v;
}
// Writes to a temp file and swaps it in, so a crash mid-write never leaves half a file.
static bool writeText(const fs::path& p, const wstring& text) {
    fs::path tmp = p;
    tmp += L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"w, ccs=UTF-8");
    if (!f) return false;
    bool ok = fputws(text.c_str(), f) >= 0;
    ok = fclose(f) == 0 && ok;
    return ok && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static int num(const wstring& s) { return _wtoi(s.c_str()); }
static wstring kv(const wchar_t* k, const wstring& v) { return wstring(k) + L"=" + v + L"\n"; }
static wstring kv(const wchar_t* k, long long v) { return kv(k, std::to_wstring(v)); }
static std::vector<wstring> split(const wstring& s, wchar_t sep, size_t maxParts) {  // the last part keeps any seps
    std::vector<wstring> v;
    size_t a = 0;
    while (v.size() + 1 < maxParts) {
        size_t b = s.find(sep, a);
        if (b == wstring::npos) break;
        v.push_back(s.substr(a, b - a));
        a = b + 1;
    }
    v.push_back(s.substr(a));
    return v;
}

static const double LB_PER_KG = 2.20462262185;
double shownWeight(double kg, bool lb) { return lb ? std::round(kg * LB_PER_KG * 2) / 2 : std::round(kg * 10) / 10; }
double weightKg(double shown, bool lb) { return lb ? shown / LB_PER_KG : shown; }

// ---- settings
Settings loadSettings() {
    Settings s;
    for (auto& [k, v] : readPairs(at(L"settings.txt"))) {
        if (k == L"lang") s.lang = v;
        else if (k == L"digit") s.digit = num(v);
        else if (k == L"h24") s.h24 = num(v) != 0;
        else if (k == L"lb") s.lb = num(v) != 0;
        else if (k == L"vol_beep") s.volBeep = num(v);
        else if (k == L"vol_round") s.volRound = num(v);
        else if (k == L"vol_buzz") s.volBuzz = num(v);
        else if (k == L"vol_voice") s.volVoice = num(v);
        else if (k == L"spoken_beep") s.spoken[0] = num(v) != 0;
        else if (k == L"spoken_round") s.spoken[1] = num(v) != 0;
        else if (k == L"spoken_buzz") s.spoken[2] = num(v) != 0;
        else if (k == L"speech") s.speech = num(v) != 0;
        else if (k.compare(0, 6, L"voice.") == 0) s.voice[k.substr(6)] = v;
        else if (k == L"profile") s.profile = v;
        else if (k == L"equip_missing") s.equipMissing = (unsigned)_wtoi64(v.c_str());
    }
    return s;
}
bool saveSettings(const Settings& s) {
    wstring t = kv(L"lang", s.lang) + kv(L"digit", s.digit) + kv(L"h24", s.h24) + kv(L"lb", s.lb) + kv(L"vol_beep", s.volBeep) +
                kv(L"vol_round", s.volRound) + kv(L"vol_buzz", s.volBuzz) + kv(L"vol_voice", s.volVoice) +
                kv(L"spoken_beep", s.spoken[0]) + kv(L"spoken_round", s.spoken[1]) + kv(L"spoken_buzz", s.spoken[2]) +
                kv(L"speech", s.speech) + kv(L"profile", s.profile) + kv(L"equip_missing", (long long)s.equipMissing);
    for (auto& [code, name] : s.voice) t += kv((L"voice." + code).c_str(), name);
    return writeText(at(L"settings.txt"), t);
}

// ---- plans
static const wchar_t* kModeId[kModes] = { L"stopwatch", L"countdown", L"amrap", L"emom", L"tabata", L"custom", L"rest" };
static const wchar_t* kKindId[3] = { L"warmup", L"work", L"rest" };
static wstring planText(const Plan& p) {
    wstring s = kv(L"name", p.name) + kv(L"key", p.key) + kv(L"mode", kModeId[(int)p.mode]) + kv(L"warmup", p.warmup) +
                kv(L"work", p.work) + kv(L"rest", p.rest) + kv(L"rounds", p.rounds) + kv(L"sets", p.sets) + kv(L"setrest", p.setRest);
    for (auto& st : p.custom) s += kv(L"step", wstring(kKindId[(int)st.kind]) + L"|" + std::to_wstring(st.secs) + L"|" + st.name);
    return s;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// Applies one key of a plan; false if the key isn't a plan's. Values are clamped: the file may be hand-edited.
static bool planKey(Plan& p, const wstring& k, const wstring& v) {
    if (k == L"name") p.name = v;
    else if (k == L"key") p.key = v;
    else if (k == L"mode") { for (int i = 0; i < kModes; i++) if (v == kModeId[i]) p.mode = (Mode)i; }
    else if (k == L"warmup") p.warmup = clampi(num(v), 0, 600);
    else if (k == L"work") p.work = clampi(num(v), 1, 99 * 60);
    else if (k == L"rest") p.rest = clampi(num(v), 0, 99 * 60);
    else if (k == L"rounds") p.rounds = clampi(num(v), 1, 99);
    else if (k == L"sets") p.sets = clampi(num(v), 1, 20);
    else if (k == L"setrest") p.setRest = clampi(num(v), 0, 99 * 60);
    else if (k == L"step") {
        auto f = split(v, L'|', 3);
        if (f.size() < 2 || p.custom.size() >= kMaxCustomSteps) return true;
        Step st;
        st.kind = f[0] == L"rest" ? Kind::Rest : Kind::Work;
        st.secs = clampi(num(f[1]), 1, 99 * 60);
        if (f.size() > 2) st.name = f[2];
        p.custom.push_back(st);
    } else return false;
    return true;
}

std::vector<Plan> builtinPresets() {
    auto make = [](const wchar_t* key, Mode m, auto edit) { Plan p = defaultPlan(m); p.key = key; edit(p); return p; };
    auto none = [](Plan&) {};
    return {
        make(L"preset.tabata", Mode::Tabata, none),
        make(L"preset.emom10", Mode::Emom, none),
        make(L"preset.amrap20", Mode::Amrap, none),
        make(L"preset.ladder", Mode::Custom, [](Plan& p) {
            p.rounds = 2;
            p.custom = { { Kind::Work, 30 }, { Kind::Rest, 30 }, { Kind::Work, 45 }, { Kind::Rest, 45 }, { Kind::Work, 60 }, { Kind::Rest, 60 } };
        }),
        make(L"preset.boxing", Mode::Custom, [](Plan& p) { p.rounds = 6; p.custom = { { Kind::Work, 180 }, { Kind::Rest, 60 } }; }),
        make(L"preset.core", Mode::Custom, [](Plan& p) { p.rounds = 10; p.custom = { { Kind::Work, 45 }, { Kind::Rest, 15 } }; }),
    };
}
std::vector<Plan> loadPresets() {
    if (!fs::exists(at(L"presets.txt"))) {
        auto v = builtinPresets();
        savePresets(v);
        return v;
    }
    std::vector<Plan> v;
    Plan p;
    p.custom.clear();
    bool any = false;
    Pairs pairs = readPairs(at(L"presets.txt"));
    pairs.push_back({ L"", L"" });
    for (auto& [k, val] : pairs) {
        if (k.empty()) {
            if (any) v.push_back(p);
            p = Plan();
            any = false;
        } else any |= planKey(p, k, val);
    }
    return v;
}
bool savePresets(const std::vector<Plan>& v) {
    wstring s;
    for (auto& p : v) s += planText(p) + L"\n";
    return writeText(at(L"presets.txt"), s);
}

// ---- a strength session's exercises and sets, as lines in running.txt and the history:
//   lift=sets|rest|name    liftex=id|kind (that lift's exercise)    set=lift|reps|kg*10[|secs (a hold)]
static wstring liftsText(const std::vector<Lift>& lifts, const std::vector<SetLog>& log) {
    wstring s;
    for (auto& l : lifts)
        s += kv(L"lift", std::to_wstring(l.sets) + L"|" + std::to_wstring(l.rest) + L"|" + l.name) +
             kv(L"liftex", l.id + L"|" + kExKindId[(int)l.kind]);
    for (auto& g : log) {
        wstring v = std::to_wstring(g.lift) + L"|" + std::to_wstring(g.reps) + L"|" + std::to_wstring((long long)(g.kg * 10 + 0.5));
        if (g.secs) v += L"|" + std::to_wstring(g.secs);
        s += kv(L"set", v);
    }
    return s;
}
// Applies a lift, liftex or set line; false for any other key.
static bool liftKey(std::vector<Lift>& lifts, std::vector<SetLog>& log, const wstring& k, const wstring& v) {
    if (k == L"lift") {
        auto f = split(v, L'|', 3);
        if (f.size() < 3) return true;
        Lift l;
        l.name = f[2];
        l.sets = clampi(num(f[0]), 0, 99);
        l.rest = clampi(num(f[1]), 0, 600);
        lifts.push_back(l);
    } else if (k == L"liftex") {
        auto f = split(v, L'|', 2);
        if (lifts.empty() || f.size() < 2) return true;
        lifts.back().id = f[0];
        for (int i = 0; i < 3; i++) if (f[1] == kExKindId[i]) lifts.back().kind = (ExKind)i;
    } else if (k == L"set") {
        auto f = split(v, L'|', 4);
        if (f.size() < 3 || num(f[0]) < 0 || num(f[0]) >= (int)lifts.size()) return true;
        SetLog g = { num(f[0]), num(f[1]), num(f[2]) / 10.0 };
        if (f.size() == 4) g.secs = num(f[3]);
        log.push_back(g);
    } else return false;
    return true;
}

// ---- the workout in progress
bool saveRunning(const Running& r, long long now, long long wallNow) {
    if (r.kind == Running::NONE) { clearRunning(); return true; }
    const Timer& t = r.timer;
    wstring s = kv(L"kind", r.kind == Running::WORKOUT ? L"workout" : L"strength") + planText(r.plan) + kv(L"idx", t.idx) +
                kv(L"stepstart", t.stepStart) + kv(L"active", t.active(now)) + kv(L"paused", t.paused()) + kv(L"wall", wallNow) +
                kv(L"amrap", r.amrapRounds);
    for (long long l : r.laps) s += kv(L"lap", l);
    const Session& se = r.session;
    s += kv(L"profile", se.profile) + kv(L"startwall", se.startWall);
    if (r.kind == Running::STRENGTH)
        s += kv(L"resting", se.resting) + kv(L"reps", se.reps) + kv(L"kg10", (long long)(se.kg * 10 + 0.5)) + kv(L"holdsecs", se.secs) +
             liftsText(se.lifts, se.log);
    return writeText(at(L"running.txt"), s);
}
bool loadRunning(Running& r, long long now, long long wallNow) {
    r = Running();
    r.plan.custom.clear();
    int idx = 0;
    long long stepStart = 0, active = 0, wall = wallNow;
    bool paused = false;
    for (auto& [k, v] : readPairs(at(L"running.txt"))) {
        if (k == L"kind") r.kind = v == L"workout" ? Running::WORKOUT : v == L"strength" ? Running::STRENGTH : Running::NONE;
        else if (planKey(r.plan, k, v)) {}
        else if (k == L"idx") idx = num(v);
        else if (k == L"stepstart") stepStart = _wtoi64(v.c_str());
        else if (k == L"active") active = _wtoi64(v.c_str());
        else if (k == L"paused") paused = num(v) != 0;
        else if (k == L"wall") wall = _wtoi64(v.c_str());
        else if (k == L"amrap") r.amrapRounds = num(v);
        else if (k == L"lap") r.laps.push_back(_wtoi64(v.c_str()));
        else if (k == L"profile") r.session.profile = v;
        else if (k == L"startwall") r.session.startWall = _wtoi64(v.c_str());
        else if (k == L"resting") r.session.resting = num(v) != 0;
        else if (k == L"reps") r.session.reps = num(v);
        else if (k == L"kg10") r.session.kg = num(v) / 10.0;
        else if (k == L"holdsecs") r.session.secs = num(v);
        else liftKey(r.session.lifts, r.session.log, k, v);
    }
    if (r.session.profile.empty()) r.session.profile = kGuest;  // saved by version 1
    if (!r.session.startWall) r.session.startWall = wall - active;
    if (r.kind == Running::STRENGTH && (r.session.lifts.empty() || !validProfile(r.session.profile))) r.kind = Running::NONE;
    if (r.kind == Running::NONE) return false;
    r.timer.restore(expand(r.plan), idx, stepStart, active, paused, wallNow - wall, now);
    return true;
}
void clearRunning() { DeleteFileW(at(L"running.txt").c_str()); }

// ---- profiles
const wchar_t* const kGuest = L"Guest";
bool isGuest(const wstring& n) { return _wcsicmp(n.c_str(), kGuest) == 0; }
bool validProfile(const wstring& n) {
    if (n.empty() || n.size() > 24 || n.find_first_of(L"\\/:*?\"<>|") != wstring::npos || n.back() == L'.' || n.back() == L' ' || n[0] == L' ')
        return false;
    for (wchar_t c : n) if (c < 32) return false;
    wstring u = n.substr(0, n.find(L'.'));
    for (auto& c : u) c = towupper(c);
    static const wchar_t* dev[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8",
                                    L"COM9", L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9" };
    for (auto d : dev) if (u == d) return false;
    return true;
}
static fs::path histPath(const wstring& profile) { return fs::path(g_dir) / L"History" / ((isGuest(profile) ? kGuest : profile) + L".txt"); }
std::vector<wstring> listProfiles() {
    std::vector<wstring> v;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(fs::path(g_dir) / L"History", ec)) {
        wstring n = e.path().stem().wstring();
        if (e.path().extension() == L".txt" && validProfile(n) && !isGuest(n)) v.push_back(n);
    }
    std::sort(v.begin(), v.end(), [](const wstring& a, const wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    v.insert(v.begin(), kGuest);
    return v;
}
bool hasProfile(const wstring& n) { std::error_code ec; return isGuest(n) || (validProfile(n) && fs::exists(histPath(n), ec)); }
bool addProfile(const wstring& n) { return validProfile(n) && (hasProfile(n) || writeText(histPath(n), L"")); }
bool renameProfile(const wstring& from, const wstring& to) {
    if (isGuest(from) || isGuest(to) || !validProfile(to) || (hasProfile(to) && _wcsicmp(from.c_str(), to.c_str()))) return false;
    return MoveFileW(histPath(from).c_str(), histPath(to).c_str()) != 0;  // also a change of case only
}
bool deleteProfile(const wstring& n) {
    if (isGuest(n)) return false;
    return DeleteFileW(histPath(n).c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}
// profiles.txt: a block per profile, "profile=<id>" then "name.<language code>=<name>" lines
std::map<wstring, Names> loadProfileNames() {
    std::map<wstring, Names> m;
    wstring id;
    for (auto& [k, v] : readPairs(at(L"profiles.txt"))) {
        if (k.empty()) id.clear();
        else if (k == L"profile") { id = v; m[id]; }
        else if (!id.empty() && k.compare(0, 5, L"name.") == 0 && !v.empty()) m[id][k.substr(5)] = v;
    }
    return m;
}
bool saveProfileNames(const std::map<wstring, Names>& m) {
    wstring s;
    for (auto& [id, names] : m) {
        s += kv(L"profile", id);
        for (auto& [code, n] : names) if (!n.empty()) s += L"name." + code + L"=" + n + L"\n";
        s += L"\n";
    }
    return writeText(at(L"profiles.txt"), s);
}
wstring nameIn(const Names& n, const wstring& lang, const std::vector<wstring>& order) {
    auto has = [&](const wstring& c) { auto it = n.find(c); return it != n.end() && !it->second.empty(); };
    if (has(lang)) return n.at(lang);
    for (auto& c : order) if (has(c)) return n.at(c);
    return L"";
}

// ---- history: History\<profile>.txt, a block of key=value lines per workout, oldest first
static wstring entryText(const Entry& e) {
    wstring s = kv(L"when", e.when) + kv(L"secs", e.secs) + kv(L"finished", e.finished) + kv(L"kind", e.strength ? L"strength" : L"workout");
    if (!e.strength) {
        s += planText(e.plan) + kv(L"rounds_done", e.rounds);
        for (long long l : e.laps) s += kv(L"lap", l);
    }
    return s + liftsText(e.lifts, e.log) + L"\n";
}
std::vector<Entry> loadHistory(const wstring& profile) {
    std::vector<Entry> v;
    Entry e;
    Pairs pairs = readPairs(histPath(profile));
    pairs.push_back({ L"", L"" });
    for (auto& [k, val] : pairs) {
        if (k.empty()) {
            if (e.when) v.push_back(e);
            e = Entry();
        } else if (k == L"when") e.when = _wtoi64(val.c_str());
        else if (k == L"secs") e.secs = std::max(0, num(val));
        else if (k == L"finished") e.finished = num(val) != 0;
        else if (k == L"kind") e.strength = val == L"strength";
        else if (k == L"rounds_done") e.rounds = std::max(0, num(val));
        else if (k == L"lap") e.laps.push_back(_wtoi64(val.c_str()));
        else if (!liftKey(e.lifts, e.log, k, val)) planKey(e.plan, k, val);
    }
    std::stable_sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) { return a.when < b.when; });
    return v;
}
static bool saveHistory(const wstring& profile, const std::vector<Entry>& v) {
    wstring s;
    for (auto& e : v) s += entryText(e);
    return writeText(histPath(profile), s);
}
bool saveEntry(const wstring& profile, const Entry& e) {
    if (!validProfile(profile)) return false;
    auto v = loadHistory(profile);
    auto i = std::find_if(v.begin(), v.end(), [&](const Entry& x) { return x.when == e.when; });
    if (i != v.end()) *i = e;
    else v.insert(std::upper_bound(v.begin(), v.end(), e, [](const Entry& a, const Entry& b) { return a.when < b.when; }), e);
    return saveHistory(profile, v);
}
bool deleteEntry(const wstring& profile, long long when) {
    auto v = loadHistory(profile);
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Entry& x) { return x.when == when; }), v.end());
    return saveHistory(profile, v);
}
std::vector<wstring> recentExercises(const wstring& profile, size_t max) {
    std::vector<wstring> out;
    std::set<wstring> seen;
    auto v = loadHistory(profile);
    for (auto e = v.rbegin(); e != v.rend(); ++e)
        for (auto l = e->lifts.rbegin(); l != e->lifts.rend() && out.size() < max; ++l)
            if (!l->id.empty() && seen.insert(l->id).second) out.push_back(l->id);
    return out;
}
bool lastLift(const wstring& profile, const wstring& id, Lift* lift, SetLog* set) {
    auto v = loadHistory(profile);
    for (auto e = v.rbegin(); e != v.rend(); ++e)
        for (auto s = e->log.rbegin(); s != e->log.rend(); ++s)
            if (e->lifts[s->lift].id == id) { *lift = e->lifts[s->lift]; *set = *s; return true; }
    return false;
}

// ---- exercises.txt: a "hide=<id>" line per built-in taken off the lists, then a block per exercise of your own
std::wstring lower(wstring s) { for (auto& c : s) c = towlower(c); return s; }
std::vector<Exercise> loadExercises() {
    auto v = builtinExercises();
    Exercise e;
    Pairs pairs = readPairs(at(L"exercises.txt"));
    pairs.push_back({ L"", L"" });
    for (auto& [k, val] : pairs) {
        if (k == L"hide") { for (auto& b : v) if (b.id == val) b.hidden = true; }
        else if (k.empty()) {
            if (!e.id.empty() && !e.name.empty()) {
                e.own = true;
                v.push_back(e);
            }
            e = Exercise();
        } else if (k == L"id") e.id = val;
        else if (k == L"name") e.name = val;
        else if (k == L"kind") { for (int i = 0; i < 3; i++) if (val == kExKindId[i]) e.kind = (ExKind)i; }
        else if (k == L"part") { for (int i = 0; i < kParts; i++) if (val == kPartId[i]) e.part = i; }
        else if (k == L"sets") e.sets = clampi(num(val), 1, 20);
        else if (k == L"reps") e.reps = clampi(num(val), 0, 999);
        else if (k == L"secs") e.secs = clampi(num(val), 0, 99 * 60);
        else if (k == L"rest") e.rest = clampi(num(val), 0, 600);
    }
    return v;
}
bool saveExercises(const std::vector<Exercise>& v) {
    wstring s;
    for (auto& e : v) if (!e.own && e.hidden) s += kv(L"hide", e.id);
    for (auto& e : v)
        if (e.own)
            s += L"\n" + kv(L"id", e.id) + kv(L"name", e.name) + kv(L"kind", kExKindId[(int)e.kind]) + kv(L"part", kPartId[e.part]) +
                 kv(L"sets", e.sets) + kv(L"reps", e.reps) + kv(L"secs", e.secs) + kv(L"rest", e.rest);
    return writeText(at(L"exercises.txt"), s);
}
wstring newExerciseId(const std::vector<Exercise>& v) {
    int n = 0;
    for (auto& e : v) if (e.own && e.id.size() > 1 && e.id[0] == L'u') n = std::max(n, num(e.id.substr(1)));
    return L"u" + std::to_wstring(n + 1);
}
bool linkLifts(const std::map<wstring, wstring>& builtinNames) {
    auto ex = loadExercises();
    size_t had = ex.size();
    bool ok = true;
    std::vector<std::pair<wstring, std::vector<Entry>>> changed;
    for (auto& p : listProfiles()) {
        auto v = loadHistory(p);
        bool any = false;
        for (auto& e : v)
            for (int i = 0; i < (int)e.lifts.size(); i++) {
                Lift& l = e.lifts[i];
                if (!l.id.empty()) continue;
                wstring low = lower(l.name);
                int x = -1;
                auto b = builtinNames.find(low);
                for (int j = 0; j < (int)ex.size() && x < 0; j++)
                    if (b != builtinNames.end() ? ex[j].id == b->second : ex[j].own && lower(ex[j].name) == low) x = j;
                if (x < 0) {  // a new one of your own: weighted if it was ever done with weight
                    Exercise n;
                    n.own = true;
                    n.id = newExerciseId(ex);
                    n.name = l.name;
                    n.sets = clampi(l.sets, 1, 20);
                    n.rest = l.rest;
                    n.kind = ExKind::Bodyweight;
                    for (auto& s : e.log) if (s.lift == i && s.kg > 0) n.kind = ExKind::Weighted;
                    ex.push_back(n);
                    x = (int)ex.size() - 1;
                }
                l.id = ex[x].id;
                l.kind = ex[x].kind;
                any = true;
            }
        if (any) changed.push_back({ p, v });
    }
    if (ex.size() > had) ok = saveExercises(ex);  // first, so no history points at an exercise that isn't saved
    for (auto& [p, v] : changed) ok = ok && saveHistory(p, v);
    return ok;
}

long long localDay(long long wall) {
    ULARGE_INTEGER x;
    x.QuadPart = (unsigned long long)wall * 10000;
    FILETIME u = { x.LowPart, x.HighPart }, l;
    FileTimeToLocalFileTime(&u, &l);
    x.LowPart = l.dwLowDateTime;
    x.HighPart = l.dwHighDateTime;
    return (long long)(x.QuadPart / 864000000000ULL);
}
std::vector<Week> weekTotals(const std::vector<Entry>& v, long long now, int n) {
    long long w0 = localDay(now) / 7 - (n - 1);
    std::vector<Week> out(n);
    for (int i = 0; i < n; i++) out[i].day0 = (w0 + i) * 7;
    for (auto& e : v) {
        long long i = localDay(e.when) / 7 - w0;
        if (i >= 0 && i < n) { out[(size_t)i].workouts++; out[(size_t)i].secs += e.secs; }
    }
    return out;
}
std::vector<Point> progress(const std::vector<Entry>& v, const wstring& id, Unit* unit) {
    auto is = [&](const Entry& e, const SetLog& s) { return s.lift < (int)e.lifts.size() && e.lifts[s.lift].id == id; };
    bool kg = false;
    ExKind kind = ExKind::Weighted;
    for (auto& e : v)
        for (auto& s : e.log)
            if (is(e, s)) { kg |= s.kg > 0; kind = e.lifts[s.lift].kind; }
    *unit = kg ? U_KG : kind == ExKind::Hold ? U_SECS : U_REPS;
    std::vector<Point> out;
    for (auto& e : v) {
        double val = 0;
        bool any = false;
        for (auto& s : e.log) {
            if (!is(e, s)) continue;
            any = true;
            switch (*unit) {
            case U_KG: val = std::max(val, s.kg); break;
            case U_SECS: val = std::max(val, (double)s.secs); break;
            default: val += s.reps;
            }
        }
        if (any) out.push_back({ e.when, val });
    }
    return out;
}

// ---- version 1's strength logs: Strength\<profile>.csv, "date,time,exercise,set,reps,weight_kg,rest_s", a row per set,
// the date and time being the session's start. Copied into History once, then the folder is renamed. Entries are
// matched by start time, so if the rename fails, the next start copies them again without doubling them.
std::vector<wstring> csvFields(const wstring& line) {
    std::vector<wstring> v(1);
    bool quoted = false;
    for (size_t i = 0; i < line.size(); i++) {
        wchar_t c = line[i];
        if (quoted && c == L'"' && i + 1 < line.size() && line[i + 1] == L'"') { v.back() += c; i++; }
        else if (c == L'"') quoted = !quoted;
        else if (c == L',' && !quoted) v.emplace_back();
        else v.back() += c;
    }
    return v;
}
static long long localToWall(const wstring& date, const wstring& time) {
    SYSTEMTIME l = {}, u;
    int y, mo, d, h, mi;
    if (swscanf(date.c_str(), L"%d-%d-%d", &y, &mo, &d) != 3 || swscanf(time.c_str(), L"%d:%d", &h, &mi) != 2) return 0;
    l.wYear = (WORD)y; l.wMonth = (WORD)mo; l.wDay = (WORD)d; l.wHour = (WORD)h; l.wMinute = (WORD)mi;
    FILETIME f;
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &l, &u) || !SystemTimeToFileTime(&u, &f)) return 0;
    return (long long)(((unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000);
}
static void importStrength() {
    fs::path old = fs::path(g_dir) / L"Strength";
    std::error_code ec;
    if (!fs::is_directory(old, ec)) return;
    bool ok = true;
    for (auto& f : fs::directory_iterator(old, ec)) {
        wstring prof = f.path().stem().wstring();
        if (f.path().extension() != L".csv" || !validProfile(prof)) continue;
        FILE* in = _wfopen(f.path().c_str(), L"r, ccs=UTF-8");
        if (!in) { ok = false; continue; }
        std::vector<Entry> got;
        wstring at;  // the date and time of the session being read
        wchar_t b[1024];
        for (bool header = true; fgetws(b, 1024, in); header = false) {
            auto c = csvFields(trimNl(b));
            if (header || c.size() < 7 || c[2].empty()) continue;
            if (got.empty() || c[0] + L" " + c[1] != at) {
                at = c[0] + L" " + c[1];
                got.emplace_back();
                got.back().strength = true;
                got.back().when = localToWall(c[0], c[1]);
            }
            Entry& e = got.back();
            if (e.lifts.empty() || e.lifts.back().name != c[2] || num(c[3]) == 1) e.lifts.push_back({ c[2], 0, clampi(num(c[6]), 0, 600) });
            e.lifts.back().sets++;
            e.log.push_back({ (int)e.lifts.size() - 1, num(c[4]), _wtof(c[5].c_str()) });
        }
        fclose(in);
        for (auto& e : got) ok = e.when && saveEntry(prof, e) && ok;
    }
    if (ok) fs::rename(old, fs::path(g_dir) / L"Strength.imported", ec);
}
