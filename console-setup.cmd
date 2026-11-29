@echo off
rem Sets this tablet up as a gym clock: the app starts at sign-in, Windows goes straight to the desktop (not the
rem Start screen, which would hide the app), and there's no startup delay. Then it opens the automatic sign-in setting.
rem Put this file next to gymclock.exe and run it there.
rem   console-setup.cmd          set up
rem   console-setup.cmd remove   undo (automatic sign-in stays as you left it in netplwiz)
setlocal
set "EXE=%~dp0gymclock.exe"
set "LNK=%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\GymClock.lnk"
set "SP=HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\StartPage"
set "SER=HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Serialize"

if /i "%~1"=="remove" (
    del "%LNK%" 2>nul
    reg delete "%SP%" /v OpenAtLogon /f >nul 2>nul
    reg delete "%SER%" /v StartupDelayInMSec /f >nul 2>nul
    echo Removed. The app no longer starts at sign-in, and Windows opens the Start screen again.
    exit /b 0
)
if exist "%EXE%" goto found
echo gymclock.exe isn't in "%~dp0". Put this file next to it and run it again.
exit /b 1
:found

powershell -NoProfile -Command "$s = (New-Object -ComObject WScript.Shell).CreateShortcut($env:LNK); $s.TargetPath = $env:EXE; $s.WorkingDirectory = Split-Path $env:EXE; $s.Save()"
if errorlevel 1 (
    echo Couldn't create the startup shortcut.
    exit /b 1
)
reg add "%SP%" /v OpenAtLogon /t REG_DWORD /d 0 /f >nul
reg add "%SER%" /v StartupDelayInMSec /t REG_DWORD /d 0 /f >nul

echo Done:
echo   - GymClock starts when you sign in
echo   - Windows goes straight to the desktop
echo.
echo Two settings are left for you, because they're about passwords:
echo   1. In the window that opens now, untick "Users must enter a user name and password to use this computer",
echo      click OK and type your password twice. Windows then signs in by itself.
echo   2. PC settings ^> Accounts ^> Sign-in options ^> "Require a password" ^> Never,
echo      so the tablet doesn't ask for it after it wakes up.
echo.
start netplwiz
