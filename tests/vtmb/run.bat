@echo off
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
rem Builds and runs the checks of src/vtmb/vtmbfiles.cpp. QT_DIR: Qt's msvc2022_64 folder.
if "%QT_DIR%"=="" (echo QT_DIR is not set & exit /b 1)
if "%VCToolsInstallDir%"=="" for /f "usebackq delims=" %%i in (`vswhere -latest -products * -property installationPath`) do call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul
set OUT=%TEMP%\vtmb_test
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++latest /Zc:__cplusplus /permissive- /EHsc /MD /W4 /external:W0 /external:I"%QT_DIR%\include" /external:I"%QT_DIR%\include\QtCore" /Fo"%OUT%\\" /Fe"%OUT%\vtmb_test.exe" "%~dp0vtmbfiles_test.cpp" "%~dp0..\..\src\vtmb\vtmbfiles.cpp" "%~dp0..\..\src\vtmb\vtmbsaves.cpp" /link /LIBPATH:"%QT_DIR%\lib" Qt6Core.lib || exit /b 1
set PATH=%QT_DIR%\bin;%PATH%
"%OUT%\vtmb_test.exe" %*
