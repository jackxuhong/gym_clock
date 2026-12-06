# Versioning, releasing and installing

## Version numbers

The version is `MAJOR.MINOR.PATCH`, kept in the `VERSION` file at the root of the repo. That file is the only place
it lives. The build reads it and puts it in:

- the exe's file properties (right-click `gymclock.exe` → Properties → Details)
- the bottom of the Settings screen ("GymClock 1.0.0")
- the zip's name, `GymClock-1.0.0.zip`
- the git tag, `v1.0.0`

Which part to raise:

| Change | Raise | Example |
|---|---|---|
| Fixes and small tweaks: wording, layout, a bug | `patch` | 1.0.0 → 1.0.1 |
| New features: a new mode, a new screen, a new setting, a new language | `minor` | 1.0.1 → 1.1.0 |
| Changes that need care when upgrading: a new saved-data format, a different Windows version | `major` | 1.1.0 → 2.0.0 |

Don't edit `VERSION` by hand. `bump.cmd` (which the release workflow runs) changes it, commits it and tags the
commit, so every released version has a matching tag.

## Making a release

From GitHub, no build PC needed:

1. Merge the pull requests that go into the release.
2. On the repo's **Actions** tab, pick **release** on the left, then **Run workflow**. Leave the branch on `main`,
   choose **patch**, **minor** or **major**, and click **Run workflow**.
3. In a few minutes, the release appears on the **Releases** page with its zip, and with notes listing the merged pull
   requests. Tablets offer it the next time the app starts.

The workflow (`.github/workflows/release.yml`) runs `bump.cmd` on `main`, pushes the version commit and tag, runs the
self-checks, builds the zip and publishes the release. If the self-checks fail, nothing is published, but the
version commit and tag are already pushed. Fix the problem and run it again with **patch**.

The zip contains `gymclock.exe`, `lang\`, `fonts\` (Noto Sans SC and its licence), `install.cmd`, `uninstall.cmd`,
`console-setup.cmd` and `VERSION`.

### From the build PC instead

You need the VS 2022 Build Tools (C++ x86/x64 tools and a Windows SDK):

```
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

1. Merge the pull request, then get the latest `main`:
   ```
   git checkout main
   git pull
   ```
2. Raise the version. This refuses to run if you have uncommitted changes, or if the tag already exists.
   ```
   bump.cmd patch          (or minor, or major)
   ```
3. Push the version commit and its tag:
   ```
   git push --follow-tags
   ```
4. GitHub Actions (`.github/workflows/build.yml`) sees the tag, runs the self-checks, builds `GymClock-<version>.zip`
   and publishes it on the repo's **Releases** page. Watch it on the **Actions** tab. It takes a few minutes.

### Continuous integration

The same workflow builds and runs the self-checks on every pull request and every push to `main`. A red cross on the
pull request means the build or a check failed. It can't test sound, speech or the touch screen, so test on the
tablet before merging as usual.

### Building the zip by hand

Without GitHub (or if Actions is down), on the build PC after step 3:

```
package.cmd
gh release create v1.0.1 dist\GymClock-1.0.1.zip --title "GymClock 1.0.1" --generate-notes
```

`package.cmd` runs the self-checks first and stops if any fail. It then makes `dist\GymClock-<version>.zip`. `dist\`
isn't committed. The `gh` line is optional. Skip it if you'll copy the zip to the tablet on a USB stick.

## Installing on the tablet

### First install

1. Copy the zip to the tablet (USB stick, or download it from Releases), unzip it anywhere, and double-click
   `install.cmd`.
2. It installs for the signed-in Windows user, with no admin needed, into:
   ```
   %LOCALAPPDATA%\Programs\GymClock
   ```
   It adds a desktop shortcut, and a Start menu folder with **GymClock** and **Uninstall GymClock**.
3. It asks **"Start GymClock by itself when you sign in (console mode)"**. If you answer **Y**:
   - the app starts at sign-in
   - Windows opens the desktop instead of the Start screen, which would otherwise hide the app
   - Windows' 10-second delay for startup apps is removed
   - the automatic sign-in window opens. Untick **"Users must enter a user name and password to use this
     computer"**, click OK, and type your password.
   - Then, in **PC settings → Accounts → Sign-in options**, set **"Require a password"** to **Never**, so the tablet
     doesn't ask after it wakes up.
4. Restart. Windows should sign in by itself and open GymClock full screen.

If the bike console is also set up in console mode on the same tablet, both start at sign-in. Run
`console-setup.cmd remove` in the one you don't want to start by itself.

### Moving data from an earlier copy

A copy run from `build\` or another folder keeps its data in `Data` next to the exe. After installing, move that
`Data` folder into `%LOCALAPPDATA%\Programs\GymClock`.

### Upgrading

**Automatically:** each time the app starts, it asks GitHub for the latest release. If that's newer, the home screen
shows **"Update available"**:

- **Update** downloads the zip and checks it against the SHA-256 checksum GitHub publishes for it. The app then
  closes, a small window installs the new version (keeping `Data`, with no questions), and the new version starts.
- **Ignore** hides it until the app next starts, or until you check again.

To check without restarting the app, tap **Check for updates** at the bottom of Settings. It says "You have the latest
version" or "Couldn't check", or shows the same **"Update available"** offer.

The offer only appears on the home and settings screens, never during a workout. The checks need Wi-Fi. When the app
starts without it, or GitHub can't be reached, nothing is shown. Only an installed copy checks, and has the button;
one run from `build\` doesn't.

**By hand:** unzip the newer zip and run its `install.cmd`. If the app is open, the installer asks you to tap **Exit**
first. It replaces the program and keeps `Data` (settings, presets, profiles and history). Answer **N** to the console-mode
question if console mode is already set up. **Y** sets it up again and is harmless.

An upgrade replaces `lang\`. If you've edited a translation on the tablet, copy it somewhere first, or better, commit it
to the repo.

### Uninstalling

Use Start menu → GymClock → **Uninstall GymClock**. This removes the program, its shortcuts and console mode. Settings,
presets, profiles and history stay in `Data` in the install folder. Delete that folder to remove them too. Automatic sign-in
stays as you set it in `netplwiz`.

## Where things are on the tablet

| What | Where |
|---|---|
| Program, strings and font | `%LOCALAPPDATA%\Programs\GymClock` (`gymclock.exe`, `lang\`, `fonts\`) |
| Settings, presets, workout in progress | `Data\settings.txt`, `Data\presets.txt`, `Data\running.txt` in that folder |
| Profiles and their history | `Data\History\<profile>.txt` in that folder, one per person; Guest's is `Guest.txt`. Their names in each language: `Data\profiles.txt` |
| Your own exercises, and built-in ones hidden | `Data\exercises.txt` in that folder |
| Version 1's strength logs | `Data\Strength.imported\<profile>.csv`, kept after version 2 copied them into History |
| Shortcuts | Desktop, and Start menu → GymClock |
| Console mode | Startup folder shortcut `GymClock.lnk`; `HKCU\...\Explorer\StartPage\OpenAtLogon = 0`; `HKCU\...\Explorer\Serialize\StartupDelayInMSec = 0` |

## Troubleshooting

- **"GymClock is running"** when installing or uninstalling: tap **Exit** on the app's home screen first.
- **No "Update available" although there's a newer release**: check the tablet's Wi-Fi, that the release has finished
  publishing on the Actions tab, then tap **Check for updates** in Settings. If the download fails, the app says so and
  offers **Try again**.
- **Console mode opens the Start screen**: run `console-setup.cmd` from the install folder again.
- **The app doesn't start at sign-in**: check that `GymClock.lnk` is in the Startup folder (type `shell:startup` in the
  Run box).
