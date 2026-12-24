@echo off
rem the stand-in for the game, 32-bit: O:\build\fakegame\Vampire.exe (no console: on a hidden desktop Windows closes it at once)
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsamd64_x86.bat" >nul
if not exist O:\build\fakegame mkdir O:\build\fakegame
cd /d O:\build\fakegame && cl /nologo /EHsc /std:c++20 /MT /D_CRT_SECURE_NO_WARNINGS "%~dp0game.cpp" /Fe:Vampire.exe gdi32.lib user32.lib /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
