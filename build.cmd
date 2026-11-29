@echo off
rem Builds the 32-bit x86 exe with the static CRT (nothing to install on the tablet) into build\, runs the self-checks,
rem and puts lang\ and the bundled Chinese font next to it.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set VS=%%i
rem vcvarsall prints "'vswhere.exe' is not recognized" on Build Tools installs; it's harmless.
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
rem The version comes from the VERSION file (bump.cmd changes it); the exe gets it in its file properties and settings screen.
set "MA=" & set "MI=" & set "PA="
for /f "tokens=1-3 delims=. " %%a in (VERSION) do (set "MA=%%a" & set "MI=%%b" & set "PA=%%c")
if "%PA%"=="" (echo VERSION must look like 1.2.3& exit /b 1)
> build\version.h (
    echo #define APP_VERSION "%MA%.%MI%.%PA%"
    echo #define APP_MAJOR %MA%
    echo #define APP_MINOR %MI%
    echo #define APP_PATCH %PA%
)
rc /nologo /I build /fo build\version.res src\version.rc || exit /b 1
set CL=/nologo /utf-8 /std:c++17 /EHsc /O2 /MT /W4 /D_WIN32_WINNT=0x0603 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /Fobuild\
cl src\selftest.cpp src\i18n.cpp src\store.cpp /Fe:build\selftest.exe || exit /b 1
build\selftest.exe || exit /b 1
cl /I build src\main.cpp src\i18n.cpp src\store.cpp src\update.cpp build\version.res /Fe:build\gymclock.exe /link /SUBSYSTEM:WINDOWS,6.03 || exit /b 1
xcopy /y /q /i lang build\lang >nul || exit /b 1
copy /y console-setup.cmd build >nul
rem Noto Sans SC (SIL Open Font License), because the tablet may not have a complete Chinese font. Downloaded once.
if not exist build\fonts mkdir build\fonts
set "NOTO=https://github.com/notofonts/noto-cjk/raw/main/Sans"
for %%f in (Regular Bold) do if not exist build\fonts\NotoSansSC-%%f.otf (
    curl -fsSL -o build\fonts\NotoSansSC-%%f.otf "%NOTO%/SubsetOTF/SC/NotoSansSC-%%f.otf" || (del build\fonts\NotoSansSC-%%f.otf 2>nul & echo Couldn't download the Chinese font& exit /b 1)
)
if not exist build\fonts\OFL.txt curl -fsSL -o build\fonts\OFL.txt "%NOTO%/LICENSE" || exit /b 1
echo Built build\gymclock.exe
