@echo off
rem Builds the 32-bit x86 exe with the static CRT (nothing to install on the tablet) into build\, runs the self-checks,
rem and puts lang\ and the bundled Chinese font next to it. build\ is then the whole app: copy it to the tablet.
setlocal
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
set CL=/nologo /utf-8 /std:c++17 /EHsc /O2 /MT /W4 /D_WIN32_WINNT=0x0603 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /Fobuild\
cl src\selftest.cpp src\i18n.cpp src\store.cpp /Fe:build\selftest.exe || exit /b 1
build\selftest.exe || exit /b 1
cl src\main.cpp src\i18n.cpp src\store.cpp /Fe:build\gymclock.exe /link /SUBSYSTEM:WINDOWS,6.03 || exit /b 1
xcopy /y /q /i lang build\lang >nul || exit /b 1
copy /y console-setup.cmd build >nul
rem Noto Sans SC (SIL Open Font License), because the tablet may not have a complete Chinese font. Downloaded once.
if not exist build\fonts mkdir build\fonts
set "NOTO=https://github.com/notofonts/noto-cjk/raw/main/Sans"
for %%f in (Regular Bold) do if not exist build\fonts\NotoSansSC-%%f.otf (
    curl -fsSL -o build\fonts\NotoSansSC-%%f.otf "%NOTO%/SubsetOTF/SC/NotoSansSC-%%f.otf" || (del build\fonts\NotoSansSC-%%f.otf 2>nul & echo Couldn't download the Chinese font& exit /b 1)
)
if not exist build\fonts\OFL.txt curl -fsSL -o build\fonts\OFL.txt "%NOTO%/LICENSE"
echo Built build\gymclock.exe
