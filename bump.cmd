@echo off
rem Raises the version in VERSION, commits it and tags it (v1.2.3).
rem   bump.cmd patch    1.2.3 -> 1.2.4   fixes
rem   bump.cmd minor    1.2.3 -> 1.3.0   new features
rem   bump.cmd major    1.2.3 -> 2.0.0   big changes
rem Run it on main after merging, then: git push --follow-tags
setlocal
cd /d "%~dp0"
set "PART=%~1"
if /i not "%PART%"=="patch" if /i not "%PART%"=="minor" if /i not "%PART%"=="major" (
    echo Usage: bump.cmd patch^|minor^|major
    exit /b 1
)
git diff --quiet && git diff --cached --quiet
if errorlevel 1 (
    echo Commit or stash your changes first, so the version commit holds only the version.
    exit /b 1
)
for /f "tokens=1-3 delims=. " %%a in (VERSION) do (set /a "MA=%%a, MI=%%b, PA=%%c")
if /i "%PART%"=="major" set /a "MA+=1, MI=0, PA=0"
if /i "%PART%"=="minor" set /a "MI+=1, PA=0"
if /i "%PART%"=="patch" set /a "PA+=1"
set "V=%MA%.%MI%.%PA%"
git rev-parse -q --verify "refs/tags/v%V%" >nul
if not errorlevel 1 (
    echo Tag v%V% already exists.
    exit /b 1
)
> VERSION echo %V%
git add VERSION || exit /b 1
git commit -q -m "Version %V%" || exit /b 1
git tag -a "v%V%" -m "Version %V%" || exit /b 1
echo Version %V%: committed and tagged v%V%. Push with: git push --follow-tags
