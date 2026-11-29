@echo off
rem Builds, then makes dist\GymClock-<version>.zip. On the tablet: unzip it anywhere and run install.cmd.
setlocal
cd /d "%~dp0"
call "%~dp0build.cmd" || exit /b 1
for /f %%v in (VERSION) do set "V=%%v"
set "OUT=dist\GymClock-%V%"
if exist "%OUT%" rmdir /s /q "%OUT%"
mkdir "%OUT%" || exit /b 1
for %%f in (build\gymclock.exe installer\install.cmd installer\uninstall.cmd console-setup.cmd VERSION) do (
    copy /y "%%f" "%OUT%\" >nul || exit /b 1
)
xcopy /y /q /i build\lang "%OUT%\lang" >nul || exit /b 1
xcopy /y /q /i build\fonts "%OUT%\fonts" >nul || exit /b 1
if exist "%OUT%.zip" del "%OUT%.zip"
powershell -NoProfile -Command "Compress-Archive -Path '%OUT%\*' -DestinationPath '%OUT%.zip'" || exit /b 1
echo Made %OUT%.zip
