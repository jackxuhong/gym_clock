# GymClock (健身计时器)

A workout clock and interval timer for a spare Samsung ATIV Smart PC 500T (Windows 8.1, Atom, 32-bit), readable from
across a home gym. Same stack as the bike console (`echelon_win`): one full-screen C++ Direct2D exe, fully offline,
no account. English and Simplified Chinese.

Phase 1 is done: Stopwatch (with laps), Countdown, AMRAP (round counter), EMOM, Tabata, custom Intervals (named work
and rest steps, rounds, sets, rest between sets), quick Rest (30/60/90/120 s), a wall clock on the home screen, and
Strength sessions (profile, exercise, sets, rest, big **Set done** button, reps and weight per set, several exercises
per session, logged to CSV). Presets are saved locally with no limit, and six built-in ones can be edited. There are
countdown beeps, a round tone and a final buzzer, each with its own volume, plus optional spoken cues. The screen stays
on, and a workout in progress resumes with the right time left after a crash or restart.

- `src/engine.h`: the interval engine every mode runs on (monotonic timestamps, so no drift), and strength sessions
- `src/i18n.cpp`: strings from `lang\*.txt`, with English fallback, `{0}` placeholders and `.one`/`.other` plurals
- `src/store.cpp`: settings, presets, the workout in progress, and per-profile strength CSVs
- `src/main.cpp`: screens, touch, sound, speech, the bundled font
- `src/selftest.cpp`: checks, including a 60-minute countdown that must end exactly on time
- `lang/en.txt`, `lang/zh-Hans.txt`: every visible string. Edit them without rebuilding. To add a language, copy
  `en.txt` to `lang\<code>.txt` and translate it. It then shows up in Settings, with no code change.
- `build.cmd`: builds `build\gymclock.exe` with VS 2022 Build Tools, runs the self-checks, and copies `lang\` there.
  The first time, it also downloads Noto Sans SC (SIL OFL) into `build\fonts\`.
- `console-setup.cmd`: run it once on the tablet, next to the exe, so the app starts at sign-in and opens straight to
  the desktop. `console-setup.cmd remove` undoes it.

## Installing

Run `build.cmd`, then copy the whole `build\` folder (exe, `lang\`, `fonts\`, `console-setup.cmd`) to a writable place on
the tablet, such as `C:\GymClock`. Don't use Program Files. Data goes in `Data\` next to the exe:
`settings.txt`, `presets.txt`, `running.txt` (the workout in progress), and `Strength\<profile>.csv` (one row per set).

For spoken cues in Chinese, the tablet needs a Chinese desktop voice (Microsoft Huihui, which comes with the Chinese
language pack). Without one, the app uses beeps and says so on the home and settings screens.

## Development

- `build\gymclock.exe --window` runs in a 1366x768 window.
- `--data DIR` keeps data elsewhere, and `--lang zh-Hans` forces a language.
- `--shot NAME FILE.png` draws one screen to a PNG without the tablet, for checking layouts in each language. The names
  are listed in `shot()` in `main.cpp`.

## Not in Phase 1

These belong to later phases: workout history, a phone remote, a Bluetooth clicker for Set done, bike and heart-rate
data, battery monitoring and warnings, idle dimming of the backlight, and voice commands.
