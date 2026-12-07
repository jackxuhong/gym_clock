# GymClock (健身计时器)

<img src="docs/icon/icon.png" alt="GymClock's icon: a dial, two-thirds work red and one-third rest green, with one hand" width="96" align="right">

A workout clock and interval timer, readable from across a home gym. It was built for an old Windows 8.1 tablet
(Samsung ATIV Smart PC 500T, Atom Z2760, 32-bit), but it runs on any Windows 8.1, 10 or 11 PC, 32-bit or 64-bit.
It's one small full-screen exe that only uses what comes with Windows: Direct2D for drawing, SAPI for the voice,
WinHTTP for updates. It needs no runtime, framework, app store or account, and works fully offline. The screen
scales to any resolution and is designed for touch, a mouse or both. English and Simplified Chinese.

It has been used on the 8.1 tablet and on Windows 11, and CI builds it and runs its self-checks on Windows Server 2022.
Same stack as the bike console, [echelon_win](https://github.com/jackxuhong/echelon_win).

## Screenshots

| | |
|---|---|
| ![Home: the clock and the timer modes](docs/screenshots/home.png) | ![Setting up an interval workout](docs/screenshots/intervals-setup.png) |
| **Home:** a wall clock, and a tap to start any timer | **Intervals:** named work and rest steps, rounds and sets |
| ![Tabata, work](docs/screenshots/tabata-work.png) | ![Tabata, rest](docs/screenshots/tabata-rest.png) |
| **Work:** huge digits, the round, and how far through the step | **Rest:** a different colour, and what's next |
| ![Strength: set 2 of 4](docs/screenshots/strength.png) | ![Tabata in Chinese](docs/screenshots/tabata-zh.png) |
| **Strength:** a big Set done button, reps and weight logged | **中文:** every screen in English or Simplified Chinese |
| ![History: past workouts and minutes per week](docs/screenshots/history.png) | ![Progress: the heaviest squat per session](docs/screenshots/progress.png) |
| **History:** each person's workouts, and minutes per week | **Progress:** the heaviest set of an exercise, session by session |
| ![Picking an exercise: Legs](docs/screenshots/exercise-picker.png) | ![Settings, Exercises: Legs](docs/screenshots/exercises.png) |
| **Exercises:** picked in two taps, with last time's sets and rest | **Settings → Exercises:** add your own, hide the ones you never do |

(Drawn by the app itself with `--shot`.)

## Why

Old tablets and laptops usually end up in a drawer or in landfill. They still work, but they can't keep up with
today's apps. A gym clock doesn't need much: big digits, a beep and a screen that stays on. This project gives a 2012
tablet a second life as a dedicated, always-ready gym clock, so nobody has to buy a new one. Every device reused is
one less piece of e-waste and one less new gadget to make, ship and eventually throw away. 🌍♻️

If you have an old Windows tablet or laptop collecting dust, try it before you recycle it.

## What it does

Phase 1 is done: Stopwatch (with laps), Countdown, AMRAP (round counter), EMOM, Tabata, custom Intervals (named work
and rest steps, rounds, sets, rest between sets), quick Rest (30/60/90/120 s), a wall clock on the home screen, and
Strength sessions (exercise, sets, rest, big **Set done** button, reps and weight per set, several exercises per
session). Each timer's setup screen says in a sentence what it's good for. Presets are saved locally with no limit,
and six built-in ones can be edited. There are countdown beeps, a next-step tone and a final buzzer, each with its own
volume, and each can be spoken instead (see [Voices](#voices)). The screen stays on, and a workout in progress resumes
with the right time left after a crash or restart.

**Exercises:** Strength picks from 39 built-in exercises (`src/exercises.h`): your recent ones first, else a body part,
then the exercise. Each logs what suits it: reps × kg, bodyweight reps (with optional added kg), or seconds held. Sets,
reps, weight and rest start at what that person did last time, or at the exercise's defaults. Weights are in kg or lb
(Settings → Weight). They're always saved in kg, so switching changes nothing that was logged.
Settings → Exercises adds your own, edits or deletes them, and hides built-in ones; Settings → My equipment hides
exercises that need something your gym doesn't have.

**Profiles and history:** pick who's training on the home screen (Guest is built in; add, rename and delete people in
Settings → Profiles). A person can have a name in each language; the app shows the one in its language, or else the
first one there is, in the order the languages are listed. Every workout is saved to that person's history, finished or ended early: the time, the rounds
or laps, and for strength each set. History lists them, with this week's workouts and minutes and a chart of the last
8 weeks. Tap one for its details, or to delete it. Progress charts an exercise session by session: its heaviest set,
or for one without weight its total reps or longest hold. A quick Rest isn't saved, nor is a workout
ended in its first 30 seconds.

## Files

- `src/engine.h`: the interval engine every mode runs on (monotonic timestamps, so no drift), and strength sessions
- `src/exercises.h`: the built-in exercises, their defaults and the equipment each needs; their names are `ex.<id>` in
  `lang\*.txt`
- `src/i18n.cpp`: strings from `lang\*.txt`, with English fallback, `{0}` placeholders and `.one`/`.other` plurals
- `src/store.cpp`: settings, presets, the workout in progress, profiles and their history
- `src/main.cpp`: screens, touch, sound, speech, the bundled font
- `src/update.cpp`: auto-update from this repo's GitHub Releases, with a SHA-256 check on the download
- `src/selftest.cpp`: checks, including a 60-minute countdown that must end exactly on time
- `lang/en.txt`, `lang/zh-Hans.txt`: every visible string. Edit them without rebuilding. To add a language, copy
  `en.txt` to `lang\<code>.txt` and translate it. It then shows up in Settings, with no code change.
- `src/gymclock.ico`: the app's icon, the work/rest dial, drawn by `docs\icon\make-icon.ps1` at each size from 16 to
  256 px. Change the drawing there and run it again; it also writes `docs\icon\icon.png` for this page.
- `build.cmd`: builds `build\gymclock.exe` with VS 2022 Build Tools, runs the self-checks, and copies `lang\` there.
  The first time, it also downloads Noto Sans SC (SIL OFL) into `build\fonts\`.
- `console-setup.cmd`: makes the app start at sign-in and open straight to the desktop. The installer offers it.
  `console-setup.cmd remove` undoes it.
- `VERSION`, `bump.cmd`, `package.cmd`, `installer\`, `.github/workflows/`: versioning, the release zip, the
  installer, CI on every push and pull request, and one-click releases from the Actions tab

## Installing and releasing

See [docs/RELEASING.md](docs/RELEASING.md). In short, download `GymClock-<version>.zip` from Releases, unzip it on the
tablet and run `install.cmd`. After that, the app offers each new release when it starts, or when you tap **Check for
updates** in Settings, and installs it by itself. To publish a release, go to the **Actions** tab, pick **release**, then **Run workflow**.

Data goes in `Data\` in the install folder: `settings.txt`, `presets.txt`, `running.txt` (the workout in progress), and
`History\<profile>.txt` (a block of `key=value` lines per workout), `profiles.txt` (each person's name in each
language; the history file is named after the first of them), and `exercises.txt` (your own exercises, and the
built-in ones hidden). History stores each exercise's id; history from before exercises had ids is matched to them by
name, in any language, when the app starts, and names it doesn't know become exercises of your own. Version 1's strength logs,
`Strength\<profile>.csv`, are copied into History the first time version 2 starts, and the folder is kept as
`Strength.imported`.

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

These belong to later phases: a phone remote, a Bluetooth clicker for Set done, bike and heart-rate
data, battery monitoring and warnings, idle dimming of the backlight, and voice commands.
