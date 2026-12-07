// Self-checks for the engine, strings and store. build.cmd runs this after every build.
#include "audio.h"
#include "engine.h"
#include "i18n.h"
#include "store.h"
#include "update.h"
#include <windows.h>
#include <stdio.h>
#include <filesystem>
#include <map>
#include <set>

namespace fs = std::filesystem;
using std::wstring;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void write(const fs::path& p, const wchar_t* s) {
    FILE* f = _wfopen(p.c_str(), L"w, ccs=UTF-8");
    fputws(s, f);
    fclose(f);
}

int main() {
    {   // louder speech: quiet parts get the full gain, loud parts are held under the ceiling, never clipped
        CHECK(std::abs(voiceGain(5) - 1) < 1e-9 && voiceGain(10) > 5.5 && voiceGain(1) < 0.3 && voiceGain(99) == voiceGain(10));
        std::vector<short> v(22050);
        for (size_t i = 0; i < v.size(); i++) v[i] = (short)((i < 11025 ? 1000 : 30000) * std::sin(i * 0.3));
        std::vector<short> q(v.begin(), v.begin() + 2000);
        louder(q, 4, 22050);
        bool exact = true;
        for (size_t i = 0; i < q.size(); i++) exact &= std::abs(q[i] - v[i] * 4) <= 1;
        CHECK(exact);
        louder(v, 5.6, 22050);
        int peak = 0;
        for (short s : v) peak = std::max(peak, std::abs((int)s));
        CHECK(peak <= 32000 && peak > 30000);
    }
    {   // a 60 minute countdown ends at exactly 60:00 however ragged the ticks are: no drift
        Plan p = defaultPlan(Mode::Countdown);
        p.warmup = 0;
        p.work = 3600;
        Timer t;
        long long now = 5000;
        t.start(expand(p), now);
        int moved = 0;
        while (!t.done() && now < 5000 + 3700000) { now += 97 + now % 23; moved += t.update(now); }  // uneven, late ticks
        CHECK(moved == 1 && t.stepStart == 3600000 && now - 5000 >= 3600000 && now - 5000 < 3600000 + 120);
    }
    {   // pause doesn't count, skip moves on, update passes several steps at once
        Plan p = defaultPlan(Mode::Tabata);  // 10 warm-up, 8 x (20 work, 10 rest), no rest after the last
        auto v = expand(p);
        CHECK(v.size() == 1 + 8 + 7 && v[0].kind == Kind::Warmup && v.back().kind == Kind::Work && v.back().round == 8);
        CHECK(totalSecs(v) == 10 + 8 * 20 + 7 * 10);
        Timer t;
        t.start(v, 0);
        CHECK(t.update(9999) == 0 && t.idx == 0 && t.left(9999) == 1);
        t.pause(5000);
        CHECK(t.update(60000) == 0 && t.left(60000) == 5000);  // frozen while paused
        t.resume(60000);
        CHECK(t.update(65000) == 1 && t.idx == 1 && t.cur()->kind == Kind::Work && t.cur()->round == 1);
        t.skip(70000);  // 5 s into work 1
        CHECK(t.idx == 2 && t.cur()->kind == Kind::Rest && t.inStep(70000) == 0);
        CHECK(t.update(70000 + 10000 + 20000 + 1) == 2 && t.idx == 4);  // rest, work 2 done; into rest 2
        t.start(v, 0);  // restart
        CHECK(t.idx == 0 && !t.paused());
    }
    {   // restore after a restart: running time goes on by the wall clock, paused time doesn't
        Plan p = defaultPlan(Mode::Emom);
        Timer t;
        t.restore(expand(p), 3, 190000, 200000, false, 25000, 777);  // step 3 began at 190 s; saved at 200 s; back 25 s later
        CHECK(t.idx == 3 && t.inStep(777) == 35000 && !t.paused());
        t.restore(expand(p), 3, 190000, 200000, false, 200000, 777);  // away 200 s: 3 steps further on
        CHECK(t.idx == 6 && t.inStep(777) == 400000 - 370000);
        t.restore(expand(p), 3, 190000, 200000, true, 500000, 777);
        CHECK(t.idx == 3 && t.paused() && t.inStep(99999) == 10000);
        t.restore(expand(p), 3, 190000, 200000, false, -50000, 777);  // clock went back: ignore it
        CHECK(t.inStep(777) == 10000);
    }
    {   // custom: steps x rounds x sets, rest between sets, stopwatch counts up
        Plan p = defaultPlan(Mode::Custom);
        p.warmup = 0;
        p.rounds = 2;
        p.sets = 2;
        p.setRest = 90;
        p.custom = { { Kind::Work, 30, L"Sprint" }, { Kind::Rest, 15 } };
        auto v = expand(p);
        CHECK(v.size() == 3 + 1 + 3 && v[0].name == L"Sprint" && v[0].set == 1 && v[3].secs == 90 && v[4].set == 2 && v.back().kind == Kind::Work);
        p.sets = 1;
        CHECK(expand(p)[0].sets == 0);
        auto s = expand(defaultPlan(Mode::Stopwatch));
        CHECK(s.size() == 2 && s[1].secs == 0 && totalSecs(s) == 0);
        Timer t;
        t.start(s, 0);
        CHECK(t.update(999999999) == 1 && t.idx == 1);  // the warm-up ends; the count-up never does
        t.skip(1000000);
        CHECK(t.done() && t.stepStart == 1000000);
        CHECK(expand(defaultPlan(Mode::Rest)).size() == 1);  // no warm-up before a rest
    }

    fs::path dir = fs::temp_directory_path() / L"gymclock_selftest";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / L"lang");
    {   // strings: placeholders, plurals, English fallback, logging
        write(dir / L"lang" / L"en.txt", L"# comment\nlang.name = English\nhi = Hello {0}, {1}\nrounds.one = {0} round\nrounds.other = {0} rounds\nonly.en = Only English\n");
        write(dir / L"lang" / L"zh-Hans.txt", L"lang.name = ä¸­æ–‡\nhi = {1}ï¼Œä½ å¥½ {0}\nrounds = {0} è½®\n");
        auto langs = langList((dir / L"lang").wstring());
        CHECK(langs.size() == 2);
        CHECK(langMatch(langs, L"zh-CN") == L"zh-Hans" && langMatch(langs, L"zh-TW") == L"zh-Hans" && langMatch(langs, L"en-GB") == L"en");
        CHECK(langMatch(langs, L"fr-FR") == L"en");
        wstring log = (dir / L"log.txt").wstring();
        CHECK(langLoad((dir / L"lang").wstring(), L"en", log));
        CHECK(tr(L"hi", { L"Jack", L"Sun" }) == L"Hello Jack, Sun" && trn(L"rounds", 1) == L"1 round" && trn(L"rounds", 3) == L"3 rounds");
        langLoad((dir / L"lang").wstring(), L"zh-Hans", log);
        CHECK(langCode() == L"zh-Hans" && tr(L"hi", { L"Jack", L"Sun" }) == L"Sunï¼Œä½ å¥½ Jack");  // word order from the file
        CHECK(trn(L"rounds", 1) == L"1 è½®" && tr(L"only.en") == L"Only English" && tr(L"nope") == L"nope");
        CHECK(fs::exists(log));
        langLoad((dir / L"lang").wstring(), L"xx", log);
        CHECK(langCode() == L"en");
    }
    storeInit((dir / L"Data").wstring());
    {   // settings, with a voice chosen per language
        Settings s;
        s.lang = L"zh-Hans";
        s.volBeep = 3;
        s.volVoice = 9;
        s.spoken[1] = true;
        s.voice[L"en"] = L"Microsoft Zira Desktop";
        s.voice[L"zh-Hans"] = L"Microsoft Huihui Desktop";
        CHECK(saveSettings(s));
        Settings t = loadSettings();
        CHECK(t.lang == L"zh-Hans" && t.volBeep == 3 && t.volVoice == 9 && !t.spoken[0] && t.spoken[1] && !t.spoken[2] && t.voice.size() == 2 && t.voice[L"en"] == L"Microsoft Zira Desktop" && t.voice[L"zh-Hans"] == L"Microsoft Huihui Desktop");
    }
    {   // presets: built-ins the first time, then round trip with a hand-edit-proof parser
        auto v = loadPresets();
        CHECK(v.size() == builtinPresets().size() && v[3].key == L"preset.ladder" && v[3].custom.size() == 6);
        Plan p = defaultPlan(Mode::Custom);
        p.name = L"Mine | with = signs";
        p.custom = { { Kind::Work, 45, L"Push|ups" }, { Kind::Rest, 15 } };
        v.push_back(p);
        CHECK(savePresets(v));
        auto w = loadPresets();
        CHECK(w.size() == v.size() && w.back().name == p.name && w.back().custom.size() == 2 && w.back().custom[0].name == L"Push|ups");
        CHECK(w.back().custom[1].kind == Kind::Rest && w.back().custom[1].secs == 15 && w.back().rounds == 3);
    }
    {   // the workout in progress survives a restart
        Running r;
        r.kind = Running::WORKOUT;
        r.plan = defaultPlan(Mode::Amrap);
        r.timer.start(expand(r.plan), 1000);
        r.amrapRounds = 4;
        CHECK(saveRunning(r, 1000 + 60000, 5000000));  // 60 s in
        Running q;
        CHECK(loadRunning(q, 42, 5000000 + 30000));     // back 30 s later, on a fresh tick clock
        CHECK(q.kind == Running::WORKOUT && q.plan.mode == Mode::Amrap && q.amrapRounds == 4 && q.timer.idx == 1 && q.timer.inStep(42) == 80000);
        Running s;
        s.kind = Running::STRENGTH;
        s.session.profile = L"Jack";
        s.session.lifts = { { L"Bench press", 4, 60 } };
        s.session.log = { { 0, 8, 62.5 } };
        s.session.resting = true;
        CHECK(saveRunning(s, 0, 0));
        CHECK(loadRunning(q, 0, 0) && q.kind == Running::STRENGTH && q.session.lifts[0].name == L"Bench press" && q.session.log[0].kg == 62.5);
        clearRunning();
        CHECK(!loadRunning(q, 0, 0));
    }
    {   // profiles
        CHECK(validProfile(L"Jack") && validProfile(L"å°æ˜Ž") && !validProfile(L"") && !validProfile(L"a/b") && !validProfile(L"con"));
        CHECK(!validProfile(L"Com1.txt") && !validProfile(L"dot.") && !validProfile(L"1234567890123456789012345"));
        CHECK(listProfiles().size() == 1 && listProfiles()[0] == kGuest && hasProfile(L"guest"));
        CHECK(addProfile(L"Mei") && addProfile(L"jack") && addProfile(L"Jack") && hasProfile(L"JACK"));  // the same one, any case
        CHECK(listProfiles() == std::vector<wstring>({ kGuest, L"jack", L"Mei" }));
        CHECK(renameProfile(L"jack", L"Jack") && !renameProfile(L"Jack", L"mei") && !renameProfile(L"Guest", L"Bob") && !renameProfile(L"Jack", L"Guest"));
        CHECK(!deleteProfile(kGuest) && deleteProfile(L"Mei") && listProfiles() == std::vector<wstring>({ kGuest, L"Jack" }));
        // names per language: saved and read back, and the fallback goes in the languages' order
        CHECK(loadProfileNames().empty());
        std::map<wstring, Names> m = { { L"Jack", { { L"en", L"Jack" }, { L"zh-Hans", L"杰克" } } }, { L"梅", { { L"zh-Hans", L"梅" } } } };
        CHECK(saveProfileNames(m) && loadProfileNames() == m);
        const std::vector<wstring> order = { L"en", L"zh-Hans" };
        CHECK(nameIn(m[L"Jack"], L"zh-Hans", order) == L"杰克" && nameIn(m[L"Jack"], L"fr", order) == L"Jack");
        CHECK(nameIn(m[L"梅"], L"en", order) == L"梅" && nameIn({}, L"en", order).empty());
        CHECK(nameIn({ { L"en", L"" }, { L"zh-Hans", L"Z" } }, L"en", order) == L"Z");  // an empty name doesn't count
        CHECK(nameIn({ { L"en", L"E" }, { L"zh-Hans", L"Z" } }, L"fr", { L"zh-Hans", L"en" }) == L"Z");
    }
    {   // a weight entered in lb or kg, saved as kg to 0.1 (as history does), shows as the same number again
        bool same = true;
        for (int lb = 0; lb <= 1; lb++)
            for (double v = 0; v <= 999; v += lb ? 0.5 : 0.1) {
                double saved = std::round(weightKg(v, lb) * 10) / 10;
                same &= std::abs(shownWeight(saved, lb) - v) < 1e-9;
            }
        CHECK(same);
        CHECK(shownWeight(60, true) == 132.5 && shownWeight(61.25, false) == 61.3);  // 132.28 lb; kg to 0.1
    }
    {   // rounds done when a workout ends part way
        auto t = expand(defaultPlan(Mode::Tabata));  // warm-up, then work/rest per round
        CHECK(roundsDone(t, 0) == 0 && roundsDone(t, 2) == 1 && roundsDone(t, 3) == 1 && roundsDone(t, (int)t.size()) == 8);
        Plan p = defaultPlan(Mode::Custom);  // two work steps a round: a round counts after the second
        p.warmup = 0;
        p.custom = { { Kind::Work, 30 }, { Kind::Work, 30 }, { Kind::Rest, 15 } };
        auto c = expand(p);
        CHECK(roundsDone(c, 1) == 0 && roundsDone(c, 2) == 1 && roundsDone(c, (int)c.size()) == 3);
    }
    {   // history: entries round trip, replace by start time, delete
        Entry a;
        a.when = 13410000000000LL;
        a.secs = 290;
        a.plan = defaultPlan(Mode::Tabata);
        a.plan.key = L"preset.tabata";
        a.rounds = 8;
        Entry b;
        b.when = a.when + 3600000;
        b.strength = true;
        b.lifts = { { L"Bench | flat", 2, 90, L"bench_press" }, { L"Squat", 1, 120, L"squat" } };
        b.log = { { 0, 8, 60 }, { 0, 6, 62.5 } };
        Entry c;
        c.when = a.when + 60000;
        c.finished = false;
        c.plan = defaultPlan(Mode::Stopwatch);
        c.laps = { 62000, 131000 };
        CHECK(saveEntry(L"Jack", b) && saveEntry(L"Jack", a) && saveEntry(L"Jack", c));
        b.log.push_back({ 1, 5, 100 });  // the session went on: same entry, more sets
        CHECK(saveEntry(L"Jack", b));
        auto h = loadHistory(L"Jack");
        CHECK(h.size() == 3 && h[0].when == a.when && h[1].when == c.when && h[2].when == b.when);  // oldest first
        CHECK(h[0].plan.mode == Mode::Tabata && h[0].plan.key == L"preset.tabata" && h[0].rounds == 8 && h[0].secs == 290 && h[0].finished);
        CHECK(!h[1].finished && h[1].laps.size() == 2 && h[1].laps[1] == 131000);
        CHECK(h[2].strength && h[2].lifts.size() == 2 && h[2].lifts[0].name == L"Bench | flat" && h[2].log.size() == 3 && h[2].log[1].kg == 62.5);
        CHECK(h[2].lifts[1].id == L"squat" && h[2].lifts[1].kind == ExKind::Weighted && h[2].log[2].secs == 0);
        CHECK(recentExercises(L"Jack", 8) == std::vector<wstring>({ L"squat", L"bench_press" }));
        Unit u;
        auto pr = progress(h, L"bench_press", &u);
        CHECK(u == U_KG && pr.size() == 1 && pr[0].v == 62.5);
        Entry d = b;  // a day later: pull-ups and a plank
        d.when += 86400000;
        d.lifts = { { L"Pull-up", 2, 90, L"pullup", ExKind::Bodyweight }, { L"Plank", 2, 60, L"plank", ExKind::Hold } };
        d.log = { { 0, 8 }, { 0, 6 }, { 1, 0, 0, 45 }, { 1, 0, 0, 60 } };
        CHECK(saveEntry(L"Jack", d));
        h = loadHistory(L"Jack");
        pr = progress(h, L"pullup", &u);
        CHECK(u == U_REPS && pr.size() == 1 && pr[0].v == 14);  // no weight: total reps
        pr = progress(h, L"plank", &u);
        CHECK(u == U_SECS && pr.size() == 1 && pr[0].v == 60);  // the longest hold
        const Entry& dd = h.back();
        CHECK(dd.lifts[1].kind == ExKind::Hold && dd.log[2].secs == 45 && dd.log[3].secs == 60 && dd.log[0].secs == 0);
        Lift ll;
        SetLog ls;
        CHECK(lastLift(L"Jack", L"plank", &ll, &ls) && ll.sets == 2 && ls.secs == 60 && !lastLift(L"Jack", L"deadlift", &ll, &ls));
        CHECK(lastLift(L"Jack", L"bench_press", &ll, &ls) && ls.kg == 62.5 && ls.reps == 6);
        CHECK(deleteEntry(L"Jack", c.when) && loadHistory(L"Jack").size() == 3);
        CHECK(renameProfile(L"Jack", L"Jacky") && loadHistory(L"Jacky").size() == 3 && loadHistory(L"Jack").empty());
        // weeks: the same day is the same week, 7 days earlier is the week before
        long long now = 13410000000000LL;
        Entry w1, w2, w3;
        w1.when = now; w1.secs = 600;
        w2.when = now - 60000 * (localDay(now) == localDay(now - 60000)); w2.secs = 300;
        w3.when = now - 7 * 86400000LL; w3.secs = 60;
        auto wk = weekTotals({ w1, w2, w3 }, now, 3);
        CHECK(wk.size() == 3 && wk[2].workouts == 2 && wk[2].secs == 900 && wk[1].workouts == 1 && wk[0].workouts == 0 && wk[2].day0 % 7 == 0);
    }
    {   // version 1's strength logs are copied into History once
        auto f = csvFields(L"2026-11-29,07:00,\"Press, \"\"close\"\"\",1,8,60,90");
        CHECK(f.size() == 7 && f[2] == L"Press, \"close\"" && f[3] == L"1");
        fs::path old = dir / L"Data1";
        fs::create_directories(old / L"Strength");
        write(old / L"Strength" / L"Mei.csv", L"date,time,exercise,set,reps,weight_kg,rest_s\n2026-11-29,07:00,\"Bench, flat\",1,8,60,90\n"
                                              L"2026-11-29,07:00,\"Bench, flat\",2,,60,90\n2026-11-29,07:00,Squat,1,5,100,120\n"
                                              L"2026-11-30,18:05,Squat,1,5,102.5,120\n");
        storeInit(old.wstring());
        auto h = loadHistory(L"Mei");
        CHECK(h.size() == 2 && h[0].strength && h[0].lifts.size() == 2 && h[0].lifts[0].name == L"Bench, flat" && h[0].lifts[0].sets == 2);
        CHECK(h[0].log.size() == 3 && h[0].log[1].reps == 0 && h[0].log[2].kg == 100 && h[0].lifts[1].rest == 120 && h[1].log[0].kg == 102.5);
        CHECK(localDay(h[1].when) - localDay(h[0].when) == 1);
        CHECK(!fs::exists(old / L"Strength") && fs::exists(old / L"Strength.imported" / L"Mei.csv"));
        storeInit(old.wstring());
        CHECK(loadHistory(L"Mei").size() == 2);
    }
    {   // exercises: the built-ins, equipment, your own, and ids for history from before exercises had them
        auto b = builtinExercises();
        std::set<wstring> ids;
        bool holdSecs = true;
        for (auto& e : b) { ids.insert(e.id); holdSecs &= (e.kind == ExKind::Hold) == (e.secs > 0); }
        CHECK(ids.size() == b.size() && b.size() == 39 && holdSecs);
        for (auto code : { L"en", L"zh-Hans" }) {  // every built-in, body part and piece of equipment is named in every language
            auto s = langStrings(L"lang", code);
            int missing = 0;
            for (auto& e : b) missing += !s.count(L"ex." + e.id);
            for (auto p : kPartId) missing += !s.count(wstring(L"part.") + p);
            for (auto q : kEquipId) missing += !s.count(wstring(L"equip.") + q);
            CHECK(!s.empty() && missing == 0);
        }
        Exercise goblet;
        for (auto& e : b) if (e.id == L"goblet_squat") goblet = e;
        CHECK(available(goblet, 0) && available(goblet, EQ_KETTLEBELL) && available(goblet, EQ_DUMBBELLS) && !available(goblet, EQ_KETTLEBELL | EQ_DUMBBELLS));
        CHECK(b[3].id == L"pushup" && available(b[3], ~0u) && !available(b[0], EQ_BENCH));  // push-ups need nothing
        auto v = loadExercises();
        CHECK(v.size() == b.size());
        v[0].hidden = true;
        Exercise mine;
        mine.own = true;
        mine.id = newExerciseId(v);
        mine.name = L"Wall sit";
        mine.kind = ExKind::Hold;
        mine.part = P_LEGS;
        mine.secs = 40;
        v.push_back(mine);
        CHECK(mine.id == L"u1" && saveExercises(v));
        auto w = loadExercises();
        CHECK(w.size() == b.size() + 1 && w[0].hidden && !w[1].hidden && w.back().name == L"Wall sit" && w.back().part == P_LEGS && w.back().kind == ExKind::Hold && w.back().secs == 40);
        CHECK(newExerciseId(w) == L"u2");
        // 2.0's history (Guest's, named in Chinese) and version 1's (Mei's, imported above) get ids
        write(dir / L"Data1" / L"History" / L"Guest.txt",
              L"when=13410000000000\nsecs=600\nfinished=1\nkind=strength\nlift=3|90|卧推\nlift=1|60|squat\nset=0|8|600\nset=1|5|0\n\n");
        std::map<wstring, wstring> names;
        for (auto code : { L"en", L"zh-Hans" })
            for (auto& [k, val] : langStrings(L"lang", code)) if (k.compare(0, 3, L"ex.") == 0) names[lower(val)] = k.substr(3);
        CHECK(linkLifts(names));
        auto g = loadHistory(kGuest);
        CHECK(g.size() == 1 && g[0].lifts[0].id == L"bench_press" && g[0].lifts[1].id == L"squat" && g[0].log[0].kg == 60);
        auto m = loadHistory(L"Mei");  // "Bench, flat" isn't a built-in: it becomes one of Mei's own, weighted
        CHECK(m.size() == 2 && m[0].lifts[0].id == L"u2" && m[0].lifts[0].kind == ExKind::Weighted && m[0].lifts[1].id == L"squat" && m[1].lifts[0].id == L"squat");
        auto x = loadExercises();
        CHECK(x.size() == b.size() + 2 && x.back().name == L"Bench, flat" && x.back().own && x.back().sets == 2);
        CHECK(linkLifts(names) && loadExercises().size() == x.size());  // nothing left to link
    }
    {   // auto-update: versions, and GitHub's releases/latest reply (pretty-printed, as the API sends it)
        CHECK(versionNumber("v1.2.3") == 1002003 && versionNumber("1.10.0") > versionNumber("1.9.9"));
        CHECK(versionNumber("v1.2") == -1 && versionNumber("v1.2.3-beta") == -1 && versionNumber("") == -1);
        const char* j = R"({
  "tag_name": "v1.1.0",
  "name": "GymClock 1.1.0",
  "assets": [
    { "name": "notes.txt", "digest": "sha256:aaaa", "browser_download_url": "https://github.com/x/notes.txt" },
    {
      "name": "GymClock-1.1.0.zip",
      "uploader": { "login": "someone" },
      "digest": "sha256:0123abcd",
      "browser_download_url": "https://github.com/jackxuhong/gym_clock/releases/download/v1.1.0/GymClock-1.1.0.zip"
    }
  ],
  "body": "Say \"name\": \"GymClock-1.1.0.zip\" in the notes"
})";
        Release r;
        CHECK(parseRelease(j, &r) && r.version == "1.1.0" && r.sha256 == "0123abcd" &&
              r.url == "https://github.com/jackxuhong/gym_clock/releases/download/v1.1.0/GymClock-1.1.0.zip");
        std::string noDigest = j;
        noDigest.replace(noDigest.find("\"sha256:0123abcd\""), 17, "null");
        CHECK(!parseRelease(noDigest, &r));                                    // no checksum: don't install
        CHECK(!parseRelease(R"({"tag_name": "v1.2.0", "assets": []})", &r));  // a release without the zip
        CHECK(!parseRelease(R"({"message": "Not Found"})", &r));               // no release yet
    }
    fs::remove_all(dir, ec);
    printf(fails ? "%d self-check(s) failed\n" : "self-checks passed\n", fails);
    return fails ? 1 : 0;
}
