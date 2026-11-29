@echo off
rem Installs or upgrades GymClock for this Windows user; no admin needed.
rem Settings, presets and strength logs (Data) in the install folder are kept on upgrade. lang\ is replaced, so keep a
rem copy of any translation you've edited there.
rem install.cmd /update is how the app updates itself: wait for it to quit, no questions, then start the new version.
setlocal
set "SRC=%~dp0"
set "DEST=%LOCALAPPDATA%\Programs\GymClock"
set "MENU=%APPDATA%\Microsoft\Windows\Start Menu\Programs\GymClock"
set "DESK=%USERPROFILE%\Desktop"
set "V="
for /f %%v in ('type "%SRC%VERSION"') do set "V=%%v"
set "UPDATE="
if /i "%~1"=="/update" set "UPDATE=1"

set /a TRIES=0
:checkRunning
tasklist /fi "imagename eq gymclock.exe" | find /i "gymclock.exe" >nul
if errorlevel 1 goto notRunning
set /a TRIES+=1
rem ping waits about a second; timeout.exe needs a console that accepts input.
if defined UPDATE if %TRIES% lss 30 (ping -n 2 127.0.0.1 >nul & goto checkRunning)
echo GymClock is running. Tap Exit in it, then run install.cmd again.
goto end
:notRunning

if not exist "%DEST%" mkdir "%DEST%"
for %%f in (gymclock.exe console-setup.cmd uninstall.cmd VERSION) do (
    copy /y "%SRC%%%f" "%DEST%\" >nul || goto failed
)
xcopy /y /q /i "%SRC%lang" "%DEST%\lang" >nul || goto failed
xcopy /y /q /i "%SRC%fonts" "%DEST%\fonts" >nul || goto failed
if not exist "%MENU%" mkdir "%MENU%"
powershell -NoProfile -Command "$w = New-Object -ComObject WScript.Shell; function L($p, $t) { $s = $w.CreateShortcut($p); $s.TargetPath = $t; $s.WorkingDirectory = $env:DEST; $s.Save() }; $exe = $env:DEST + '\gymclock.exe'; L ($env:MENU + '\GymClock.lnk') $exe; L ($env:DESK + '\GymClock.lnk') $exe; L ($env:MENU + '\Uninstall GymClock.lnk') ($env:DEST + '\uninstall.cmd')"
if errorlevel 1 goto failed
if defined UPDATE goto started

echo Installed GymClock %V% in:
echo   %DEST%
echo with shortcuts on the desktop and in the Start menu.
echo.
echo If you used GymClock before from another folder, move its Data folder into the folder above.
echo.
choice /c yn /m "Start GymClock by itself when you sign in (console mode)"
if errorlevel 2 goto end
call "%DEST%\console-setup.cmd"
goto end

:started
echo Updated GymClock to %V%. Starting it...
start "" /d "%DEST%" "%DEST%\gymclock.exe"
exit /b 0

:failed
echo Install failed: couldn't copy files or make shortcuts in %DEST%.
:end
pause
