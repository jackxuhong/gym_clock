// Everything kept on disk, as UTF-8 text in the Data folder:
//   settings.txt   key=value
//   presets.txt    one block per preset, blank line between; written with the built-ins the first time
//   running.txt    the workout or strength session in progress, so a restart picks it up
//   Strength\<profile>.csv   one row per set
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
    Session session;
};
bool saveRunning(const Running& r, long long now, long long wallNow);
bool loadRunning(Running& r, long long now, long long wallNow);  // false if there's nothing to resume
void clearRunning();

// Profile names become file names, so: 1-24 characters, no \ / : * ? " < > |, not a Windows device name.
bool validProfile(const std::wstring& name);
std::vector<std::wstring> listProfiles();
bool addProfile(const std::wstring& name);
// Appends a lift's sets; `when` is the session start (wall ms).
bool saveLift(const std::wstring& profile, long long when, const Lift& lift, const std::vector<SetLog>& sets);
std::vector<std::wstring> recentLifts(const std::wstring& profile, size_t max);  // newest first, no repeats
std::vector<std::wstring> csvFields(const std::wstring& line);
std::wstring csvField(const std::wstring& s);
