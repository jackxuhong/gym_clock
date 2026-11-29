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
- `src/update.cpp`: auto-update from this repo's GitHub Releases, with a SHA-256 check on the download
- `src/selftest.cpp`: checks, including a 60-minute countdown that must end exactly on time
- `lang/en.txt`, `lang/zh-Hans.txt`: every visible string. Edit them without rebuilding. To add a language, copy
  `en.txt` to `lang\<code>.txt` and translate it. It then shows up in Settings, with no code change.
- `build.cmd`: builds `build\gymclock.exe` with VS 2022 Build Tools, runs the self-checks, and copies `lang\` there.
  The first time, it also downloads Noto Sans SC (SIL OFL) into `build\fonts\`.
- `console-setup.cmd`: makes the app start at sign-in and open straight to the desktop. The installer offers it.
  `console-setup.cmd remove` undoes it.
- `VERSION`, `bump.cmd`, `package.cmd`, `installer\`, `.github/workflows/`: versioning, the release zip, the
  installer, CI on every push and pull request, and one-click releases from the Actions tab

## Installing and releasing

See [docs/RELEASING.md](docs/RELEASING.md). In short, download `GymClock-<version>.zip` from Releases, unzip it on the
tablet and run `install.cmd`. After that, the app offers each new release on its home screen and installs it by
itself. To publish a release, go to the **Actions** tab, pick **release**, then **Run workflow**.

Data goes in `Data\` in the install folder: `settings.txt`, `presets.txt`, `running.txt` (the workout in progress), and
`Strength\<profile>.csv` (one row per set).

## Voices

Spoken cues use the Windows desktop voices installed for the current language. Choose one in Settings → Spoken cues,
where tapping a voice plays a sample. **Voice volume** (1-10) sets how loud it is next to the tones: 5 is the voice as
Windows speaks it, and each step is 3 dB, so 10 is about 5.6 times louder, with a limiter so it doesn't distort into
clipping. Countdown, Next step and Finish can each be a **Tone** or the **Voice**. With Voice, the voice counts the last 3
seconds instead of beeping, and the step name ("Start set 2" in strength) or "Workout complete" is spoken without a tone
before it. Windows 8.1 has David and Zira for US English. More voices come with language
packs: Control Panel → Language → Add a language, then Options → Download and install language pack.

- Chinese: add 中文(简体) → Chinese (Simplified, PRC) for Microsoft Huihui.
- UK English: add English (United Kingdom) for Microsoft Hazel.

Restart the app after installing one. Without a voice for the language, the app uses beeps and says so on the home and
settings screens.

## Development

- `build\gymclock.exe --window` runs in a 1366x768 window.
- `--data DIR` keeps data elsewhere, and `--lang zh-Hans` forces a language.
- `--shot NAME FILE.png` draws one screen to a PNG without the tablet, for checking layouts in each language. The names
  are listed in `shot()` in `main.cpp`.

## Not in Phase 1

These belong to later phases: workout history, a phone remote, a Bluetooth clicker for Set done, bike and heart-rate
data, battery monitoring and warnings, idle dimming of the backlight, and voice commands.
