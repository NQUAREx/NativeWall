@echo off
rem Builds a NativeWall DLL wallpaper: build-wallpaper.bat <wallpaper folder>
rem Compiles every *.cpp in the folder into <folder name>.dll next to them.
rem NativeWall notices the new DLL and reloads the wallpaper by itself.
setlocal
if "%~1"=="" (echo Usage: build-wallpaper.bat ^<wallpaper folder^> & exit /b 1)
set "WP=%~f1"
for %%I in ("%WP%") do set "NAME=%%~nxI"
call "%~dp0find-msvc.bat" || exit /b 1
set "OBJ=%TEMP%\NativeWall-build\%NAME%"
if not exist "%OBJ%" mkdir "%OBJ%"
cl /nologo /O2 /MT /EHsc /utf-8 /std:c++17 /W3 /LD /DUNICODE /D_UNICODE /I "%~dp0sdk" "%WP%\*.cpp" /Fo:"%OBJ%\\" /Fe:"%OBJ%\%NAME%.dll" /link /OPT:REF /OPT:ICF || exit /b 1
copy /y "%OBJ%\%NAME%.dll" "%WP%\%NAME%.dll" >nul || exit /b 1
echo Built %WP%\%NAME%.dll
