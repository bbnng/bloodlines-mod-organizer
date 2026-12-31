@echo off
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
rem the stand-in for the game, 32-bit: %BMO_ROOT%\build\fakegame\Vampire.exe
rem (no console: on a hidden desktop Windows closes it at once)
if "%BMO_ROOT%"=="" set BMO_ROOT=C:\bmo
for /f "usebackq delims=" %%i in (`vswhere -latest -products * -property installationPath`) do set VS=%%i
call "%VS%\VC\Auxiliary\Build\vcvarsamd64_x86.bat" >nul
if not exist "%BMO_ROOT%\build\fakegame" mkdir "%BMO_ROOT%\build\fakegame"
cd /d "%BMO_ROOT%\build\fakegame" && cl /nologo /EHsc /std:c++20 /MT /D_CRT_SECURE_NO_WARNINGS "%~dp0game.cpp" /Fe:Vampire.exe gdi32.lib user32.lib /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup || exit /b 1
rem the stand-in for an installer: installer.exe
cl /nologo /EHsc /std:c++20 /MT /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE "%~dp0installer.cpp" /Fe:installer.exe user32.lib /link /SUBSYSTEM:WINDOWS
