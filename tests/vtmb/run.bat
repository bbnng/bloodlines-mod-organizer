@echo off
rem Builds and runs the checks of src/vtmb/vtmbfiles.cpp. QT_DIR: Qt's msvc2022_64 folder.
if "%QT_DIR%"=="" set QT_DIR=O:\tools\qt\6.11.1\msvc2022_64
where cl >nul 2>nul || call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
set OUT=%TEMP%\vtmb_test
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++latest /Zc:__cplusplus /permissive- /EHsc /MD /W4 /external:W0 /external:I"%QT_DIR%\include" /external:I"%QT_DIR%\include\QtCore" /Fo"%OUT%\\" /Fe"%OUT%\vtmb_test.exe" "%~dp0vtmbfiles_test.cpp" "%~dp0..\..\src\vtmb\vtmbfiles.cpp" "%~dp0..\..\src\vtmb\vtmbsaves.cpp" /link /LIBPATH:"%QT_DIR%\lib" Qt6Core.lib || exit /b 1
set PATH=%QT_DIR%\bin;%PATH%
"%OUT%\vtmb_test.exe" %*
