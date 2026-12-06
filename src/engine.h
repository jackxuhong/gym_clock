// The interval engine every timer mode runs on, the plans that feed it, and a strength session. No Windows calls,
// so selftest can drive it with a fake clock.
#pragma once
#include <string>
#include <vector>

enum class Kind { Warmup, Work, Rest };
// Home tile order. Strength isn't a timer plan; it has its own screens.
enum class Mode { Stopwatch, Countdown, Amrap, Emom, Tabata, Custom, Rest };
static const int kModes = 7;

struct Step {
    Kind kind = Kind::Work;
    int secs = 0;        // 0: counts up until Skip
    std::wstring name;   // custom name, or empty for the kind's own name
    int round = 0, rounds = 0, set = 0, sets = 0;  // 1-based; 0 when the step isn't part of rounds or sets
};

struct Plan {
    std::wstring name, key;  // key: a built-in preset's string key, so its name follows the language
    Mode mode = Mode::Tabata;
    int warmup = 10, work = 20, rest = 10, rounds = 8, sets = 1, setRest = 60;
    std::vector<Step> custom;  // Custom: one round of steps
};
static const int kMaxCustomSteps = 8;

inline Plan defaultPlan(Mode m) {
    Plan p;
    p.mode = m;
    switch (m) {
    case Mode::Countdown: p.work = 600; break;
    case Mode::Amrap: p.work = 1200; break;
    case Mode::Emom: p.work = 60; p.rounds = 10; break;
    case Mode::Custom: p.rounds = 3; p.custom = { { Kind::Work, 40 }, { Kind::Rest, 20 } }; break;
    case Mode::Rest: p.warmup = 0; p.work = 60; break;
    default: break;
    }
    return p;
}

// The plan as the flat list of steps the timer runs.
inline std::vector<Step> expand(const Plan& p) {
    std::vector<Step> v;
    if (p.warmup > 0) v.push_back({ Kind::Warmup, p.warmup });
    switch (p.mode) {
    case Mode::Stopwatch: v.push_back({ Kind::Work, 0 }); break;
    case Mode::Countdown: case Mode::Amrap: v.push_back({ Kind::Work, p.work }); break;
    case Mode::Rest: v.push_back({ Kind::Rest, p.work }); break;
    case Mode::Emom:
        for (int r = 1; r <= p.rounds; r++) v.push_back({ Kind::Work, p.work, L"", r, p.rounds });
        break;
    case Mode::Tabata:
        for (int r = 1; r <= p.rounds; r++) {
            v.push_back({ Kind::Work, p.work, L"", r, p.rounds });
            if (p.rest > 0) v.push_back({ Kind::Rest, p.rest, L"", r, p.rounds });
        }
        break;
    case Mode::Custom:
        if (p.custom.empty()) break;
        for (int s = 1; s <= p.sets; s++) {
            for (int r = 1; r <= p.rounds; r++)
                for (Step st : p.custom) {
                    st.round = r; st.rounds = p.rounds; st.set = s; st.sets = p.sets;
                    v.push_back(st);
                }
            if (s == p.sets || p.setRest <= 0) continue;
            while (!v.empty() && v.back().kind == Kind::Rest) v.pop_back();  // the set rest replaces the round rest
            v.push_back({ Kind::Rest, p.setRest, L"", 0, 0, s, p.sets });
        }
        break;
    }
    while (p.mode != Mode::Rest && !v.empty() && v.back().kind == Kind::Rest) v.pop_back();  // no rest after the last round
    if (p.sets <= 1)
        for (auto& s : v) s.set = s.sets = 0;  // one set: don't show "Set 1/1"
    return v;
}
// Rounds finished in the first `idx` steps: a round counts once its last work step is done.
inline int roundsDone(const std::vector<Step>& v, int idx) {
    int n = 0;
    for (int i = 0; i < idx && i < (int)v.size(); i++) {
        if (v[i].kind != Kind::Work || !v[i].rounds) continue;
        bool last = true;
        for (int j = i + 1; j < (int)v.size() && v[j].round == v[i].round && v[j].set == v[i].set; j++) last &= v[j].kind != Kind::Work;
        n += last;
    }
    return n;
}
inline int totalSecs(const std::vector<Step>& v) {  // 0 if any step counts up
    int t = 0;
    for (auto& s : v) { if (!s.secs) return 0; t += s.secs; }
    return t;
}

// Times a list of steps against a monotonic millisecond clock. Positions are computed from timestamps, never by
// adding up tick lengths, so nothing drifts however late the ticks come.
struct Timer {
    std::vector<Step> steps;
    int idx = 0;               // current step; steps.size() once done
    long long base = 0;        // clock ms when active time was 0 (moves forward by each pause)
    long long pausedAt = -1;   // clock ms when paused, -1 while running
    long long stepStart = 0;   // active ms when the current step began; once done, the workout's total

    void start(std::vector<Step> s, long long now) { steps = std::move(s); idx = 0; base = now; pausedAt = -1; stepStart = 0; }
    bool done() const { return idx >= (int)steps.size(); }
    bool paused() const { return pausedAt >= 0; }
    const Step* cur() const { return done() ? nullptr : &steps[idx]; }
    const Step* next() const { return idx + 1 < (int)steps.size() ? &steps[idx + 1] : nullptr; }
    long long active(long long now) const { return (paused() ? pausedAt : now) - base; }
    long long inStep(long long now) const { return active(now) - stepStart; }
    long long left(long long now) const { return cur() ? cur()->secs * 1000LL - inStep(now) : 0; }  // timed steps
    void pause(long long now) { if (!paused() && !done()) pausedAt = now; }
    void resume(long long now) { if (paused()) { base += now - pausedAt; pausedAt = -1; } }
    void skip(long long now) { if (!done()) { stepStart = active(now); idx++; } }
    // Moves past finished steps; returns how many (more than one if the app was held up).
    int update(long long now) {
        int n = 0;
        while (!done() && steps[idx].secs && inStep(now) >= steps[idx].secs * 1000LL) {
            stepStart += steps[idx].secs * 1000LL;
            idx++;
            n++;
        }
        return n;
    }
    // Rebuilds the timer after a restart from what was saved, `away` ms later on the wall clock.
    void restore(std::vector<Step> s, int i, long long savedStepStart, long long savedActive, bool wasPaused, long long away, long long now) {
        steps = std::move(s);
        idx = i < 0 ? 0 : i > (int)steps.size() ? (int)steps.size() : i;
        stepStart = savedStepStart;
        long long act = savedActive + (wasPaused || away < 0 ? 0 : away);  // clock set back: don't count it
        base = now - act;
        pausedAt = wasPaused ? now : -1;
        update(now);
    }
};

// ---- strength sessions
// What an exercise logs per set: reps x kg; reps, with optional added kg; seconds held; or a cardio block's time,
// distance and calories (one "set").
enum class ExKind { Weighted, Bodyweight, Hold, Cardio };
struct Lift {
    std::wstring name;   // as it was called then, in case the exercise is deleted later
    int sets = 4, rest = 60;
    std::wstring id;     // the exercise's id; empty in history from before exercises had ids
    ExKind kind = ExKind::Weighted;
    int secs = 0;        // cardio: the countdown it was set to; 0 counts up
};
struct SetLog { int lift = 0, reps = 0; double kg = 0; int secs = 0; double km = 0; int kcal = 0; };  // 0: not entered
struct Session {
    std::wstring profile;
    std::vector<Lift> lifts;   // in the order done; the last is the current one
    std::vector<SetLog> log;
    int reps = 0;              // what the next set's fields show; they carry over from the last set
    double kg = 0;
    int secs = 0;              // a hold's seconds, likewise
    long long startWall = 0;   // wall-clock ms the session began
    bool resting = false;
    int setsDone(int lift) const { int n = 0; for (auto& s : log) n += s.lift == lift; return n; }
    int curLift() const { return (int)lifts.size() - 1; }
    bool liftDone() const { return !lifts.empty() && setsDone(curLift()) >= lifts.back().sets; }
    bool cardio() const { return !lifts.empty() && lifts.back().kind == ExKind::Cardio && !liftDone(); }  // its timer is on
};
