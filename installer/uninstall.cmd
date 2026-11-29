@echo off
rem Removes GymClock's program, shortcuts and console mode. Settings, presets and strength logs (Data) are kept.
setlocal
set "DEST=%~dp0"

tasklist /fi "imagename eq gymclock.exe" | find /i "gymclock.exe" >nul
if errorlevel 1 goto notRunning
echo GymClock is running. Tap Exit in it, then run uninstall again.
pause
exit /b 1
:notRunning

call "%DEST%console-setup.cmd" remove >nul
rmdir /s /q "%APPDATA%\Microsoft\Windows\Start Menu\Programs\GymClock" 2>nul
del "%USERPROFILE%\Desktop\GymClock.lnk" 2>nul
rmdir /s /q "%DEST%lang" "%DEST%fonts" 2>nul
del "%DEST%gymclock.exe" "%DEST%console-setup.cmd" "%DEST%VERSION" 2>nul
echo GymClock is removed. Your settings, presets and strength logs are still in:
echo   %DEST%Data
echo Delete that folder to remove them too.
pause
rem Delete this script last; (goto) ends the script first so cmd doesn't look for the next line.
(goto) 2>nul & del "%~f0"
