// The built-in exercises: what each logs, its body part, its defaults, and the equipment it needs. Their names are in
// lang\*.txt as "ex.<id>", so they follow the language; history stores the id. No Windows calls, for selftest.
#pragma once
#include <string>
#include <vector>
#include "engine.h"

enum Equip : unsigned {
    EQ_BARBELL = 1, EQ_DUMBBELLS = 2, EQ_KETTLEBELL = 4, EQ_PULLUP = 8, EQ_DIP = 16, EQ_CABLE = 32, EQ_BENCH = 64
};
static const int kEquip = 7;  // "equip.<id>" names them; settings keep the bits of the ones not there
static const wchar_t* const kEquipId[kEquip] = { L"barbell", L"dumbbells", L"kettlebell", L"pullup", L"dip", L"cable", L"bench" };

enum Part { P_CHEST, P_BACK, P_LEGS, P_SHOULDERS, P_ARMS, P_CORE, P_OTHER };
static const int kParts = 7;  // "part.<id>" names them
static const wchar_t* const kPartId[kParts] = { L"chest", L"back", L"legs", L"shoulders", L"arms", L"core", L"other" };
static const wchar_t* const kExKindId[3] = { L"weighted", L"bodyweight", L"hold" };

struct Exercise {
    std::wstring id, name;  // name: your own exercises only; built-ins are named by "ex.<id>"
    ExKind kind = ExKind::Weighted;
    int part = P_OTHER;
    int sets = 3, reps = 10, secs = 0, rest = 60;  // defaults; secs: a hold's, per set
    unsigned need = 0, alt = 0;  // equipment it needs, or else `alt` (a goblet squat: a kettlebell, or dumbbells)
    bool own = false, hidden = false;
};
// Can it be done without the equipment in `missing`?
inline bool available(const Exercise& e, unsigned missing) { return !(e.need & missing) || (e.alt && !(e.alt & missing)); }

inline std::vector<Exercise> builtinExercises() {
    using K = ExKind;
    auto x = [](const wchar_t* id, K k, int part, int sets, int reps, int secs, int rest, unsigned need, unsigned alt = 0) {
        Exercise e;
        e.id = id; e.kind = k; e.part = part; e.sets = sets; e.reps = reps; e.secs = secs; e.rest = rest; e.need = need; e.alt = alt;
        return e;
    };
    return {
        x(L"bench_press", K::Weighted, P_CHEST, 3, 5, 0, 180, EQ_BARBELL | EQ_BENCH),
        x(L"incline_bench", K::Weighted, P_CHEST, 3, 8, 0, 120, EQ_BARBELL | EQ_BENCH),
        x(L"db_bench", K::Weighted, P_CHEST, 3, 10, 0, 90, EQ_DUMBBELLS | EQ_BENCH),
        x(L"pushup", K::Bodyweight, P_CHEST, 3, 15, 0, 60, 0),
        x(L"dips", K::Bodyweight, P_CHEST, 3, 10, 0, 90, EQ_DIP),
        x(L"chest_fly", K::Weighted, P_CHEST, 3, 12, 0, 60, EQ_DUMBBELLS | EQ_BENCH),
        x(L"deadlift", K::Weighted, P_BACK, 3, 5, 0, 180, EQ_BARBELL),
        x(L"barbell_row", K::Weighted, P_BACK, 3, 8, 0, 120, EQ_BARBELL),
        x(L"db_row", K::Weighted, P_BACK, 3, 10, 0, 90, EQ_DUMBBELLS | EQ_BENCH),
        x(L"pullup", K::Bodyweight, P_BACK, 3, 8, 0, 120, EQ_PULLUP),
        x(L"chinup", K::Bodyweight, P_BACK, 3, 8, 0, 120, EQ_PULLUP),
        x(L"lat_pulldown", K::Weighted, P_BACK, 3, 10, 0, 90, EQ_CABLE),
        x(L"cable_row", K::Weighted, P_BACK, 3, 10, 0, 90, EQ_CABLE),
        x(L"squat", K::Weighted, P_LEGS, 3, 5, 0, 180, EQ_BARBELL),
        x(L"front_squat", K::Weighted, P_LEGS, 3, 5, 0, 180, EQ_BARBELL),
        x(L"rdl", K::Weighted, P_LEGS, 3, 8, 0, 120, EQ_BARBELL),
        x(L"goblet_squat", K::Weighted, P_LEGS, 3, 10, 0, 90, EQ_KETTLEBELL, EQ_DUMBBELLS),
        x(L"lunge", K::Weighted, P_LEGS, 3, 10, 0, 90, EQ_DUMBBELLS),
        x(L"split_squat", K::Weighted, P_LEGS, 3, 8, 0, 90, EQ_DUMBBELLS | EQ_BENCH),
        x(L"hip_thrust", K::Weighted, P_LEGS, 3, 10, 0, 90, EQ_BARBELL | EQ_BENCH),
        x(L"calf_raise", K::Weighted, P_LEGS, 3, 15, 0, 60, EQ_DUMBBELLS),
        x(L"kb_swing", K::Weighted, P_LEGS, 3, 15, 0, 90, EQ_KETTLEBELL),
        x(L"ohp", K::Weighted, P_SHOULDERS, 3, 5, 0, 180, EQ_BARBELL),
        x(L"db_press", K::Weighted, P_SHOULDERS, 3, 10, 0, 90, EQ_DUMBBELLS),
        x(L"lateral_raise", K::Weighted, P_SHOULDERS, 3, 12, 0, 60, EQ_DUMBBELLS),
        x(L"rear_fly", K::Weighted, P_SHOULDERS, 3, 12, 0, 60, EQ_DUMBBELLS),
        x(L"face_pull", K::Weighted, P_SHOULDERS, 3, 15, 0, 60, EQ_CABLE),
        x(L"curl", K::Weighted, P_ARMS, 3, 12, 0, 60, EQ_DUMBBELLS),
        x(L"hammer_curl", K::Weighted, P_ARMS, 3, 12, 0, 60, EQ_DUMBBELLS),
        x(L"barbell_curl", K::Weighted, P_ARMS, 3, 10, 0, 60, EQ_BARBELL),
        x(L"pushdown", K::Weighted, P_ARMS, 3, 12, 0, 60, EQ_CABLE),
        x(L"skull_crusher", K::Weighted, P_ARMS, 3, 10, 0, 60, EQ_BARBELL | EQ_BENCH),
        x(L"oh_extension", K::Weighted, P_ARMS, 3, 12, 0, 60, EQ_DUMBBELLS),
        x(L"plank", K::Hold, P_CORE, 3, 0, 45, 60, 0),
        x(L"side_plank", K::Hold, P_CORE, 3, 0, 30, 60, 0),
        x(L"hanging_leg_raise", K::Bodyweight, P_CORE, 3, 10, 0, 60, EQ_PULLUP),
        x(L"ab_wheel", K::Bodyweight, P_CORE, 3, 10, 0, 60, 0),
        x(L"russian_twist", K::Bodyweight, P_CORE, 3, 20, 0, 60, 0),
        x(L"dead_bug", K::Bodyweight, P_CORE, 3, 10, 0, 60, 0),
    };
}
