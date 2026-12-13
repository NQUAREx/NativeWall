@echo off
rem Puts MSVC x64 on PATH if it is not there yet. Called by build.bat and build-wallpaper.bat.
rem Finds any Visual Studio 2017+ / Build Tools install with C++ via vswhere.
where cl >nul 2>&1 && exit /b 0
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo vswhere.exe not found: install Visual Studio Build Tools with C++ & exit /b 1)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo MSVC not found: install Visual Studio Build Tools with C++ & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
where cl >nul 2>&1 || (echo vcvars64.bat failed & exit /b 1)
exit /b 0
