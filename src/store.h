// Everything kept on disk, as UTF-8 text in the Data folder:
//   settings.txt   key=value
//   presets.txt    one block per preset, blank line between; written with the built-ins the first time
//   running.txt    the workout or strength session in progress, so a restart picks it up
//   History\<profile>.txt    the profile's workouts, one block each, oldest first
//   Strength.imported\       version 1's strength logs (<profile>.csv), kept after they're copied into History
#pragma once
#include <map>
#include <string>
#include <vector>
#include "engine.h"

void storeInit(const std::wstring& dataDir);
const std::wstring& dataDir();

struct Settings {
    std::wstring lang;   // empty: follow the system language
    int digit = 0;       // index into the digit colours
    bool h24 = true;
    int volBeep = 7, volRound = 7, volBuzz = 8;  // 0-10
    int volVoice = 7;    // 1-10, see voiceGain()
    bool spoken[3] = {};  // countdown, round, finish: the voice says it instead of the tone
    bool speech = true;
    std::map<std::wstring, std::wstring> voice;  // language code -> chosen voice's name; none: the first one
    std::wstring profile = L"Guest";              // who's training
};
Settings loadSettings();
bool saveSettings(const Settings& s);

std::vector<Plan> builtinPresets();
std::vector<Plan> loadPresets();
bool savePresets(const std::vector<Plan>& v);

struct Running {
    enum { NONE, WORKOUT, STRENGTH } kind = NONE;
    Plan plan;        // for STRENGTH, the rest timer's plan
    Timer timer;
    int amrapRounds = 0;
    std::vector<long long> laps;  // stopwatch lap times, active ms
    Session session;  // for WORKOUT, only who it's for and when it started
};
bool saveRunning(const Running& r, long long now, long long wallNow);
bool loadRunning(Running& r, long long now, long long wallNow);  // false if there's nothing to resume
void clearRunning();

// ---- profiles. Names become file names, so: 1-24 characters, no \ / : * ? " < > |, not a Windows device name.
// Guest is built in: always there, never renamed or deleted, and shown in the UI language.
extern const wchar_t* const kGuest;
bool validProfile(const std::wstring& name);
bool isGuest(const std::wstring& name);
std::vector<std::wstring> listProfiles();  // Guest first, then A-Z
bool hasProfile(const std::wstring& name);  // ignoring case, as Windows file names do
bool addProfile(const std::wstring& name);
bool renameProfile(const std::wstring& from, const std::wstring& to);  // keeps the history
bool deleteProfile(const std::wstring& name);  // and its history

// ---- history: one Entry per workout
struct Entry {
    long long when = 0;   // wall-clock ms it started, which is also its id
    int secs = 0;         // how long it took; 0 if not known (version 1's strength logs)
    bool finished = true; // false: ended early
    bool strength = false;
    Plan plan;            // timers: what was run
    int rounds = 0;       // timers: rounds done (AMRAP: as counted)
    std::vector<long long> laps;  // stopwatch lap times, active ms
    std::vector<Lift> lifts;      // strength: exercises in the order done, and their sets
    std::vector<SetLog> log;
};
std::vector<Entry> loadHistory(const std::wstring& profile);  // oldest first
bool saveEntry(const std::wstring& profile, const Entry& e);   // replaces the entry with the same `when`, or adds it
bool deleteEntry(const std::wstring& profile, long long when);
std::vector<std::wstring> recentLifts(const std::wstring& profile, size_t max);  // newest first, no repeats
std::vector<std::wstring> csvFields(const std::wstring& line);

long long localDay(long long wall);  // local days since 1 Jan 1601, a Monday, so day / 7 counts Monday-to-Sunday weeks
struct Week { long long day0 = 0; int workouts = 0, secs = 0; };
std::vector<Week> weekTotals(const std::vector<Entry>& v, long long now, int n);  // the last n weeks, this one last
struct Point { long long when; double v; };
// One point per session with `exercise`: its heaviest set in kg, or, for one never done with weight (*kg false), its
// total reps.
std::vector<Point> progress(const std::vector<Entry>& v, const std::wstring& exercise, bool* kg);
