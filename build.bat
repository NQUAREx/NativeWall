@echo off
rem Builds NativeWall into bin\: the engine NativeWall.exe (C++), the settings window
rem bin\settings\NativeWall.Settings.exe (C# WinUI 3) and the bundled DLL wallpapers.
setlocal
cd /d "%~dp0"
call "%~dp0find-msvc.bat" || exit /b 1
call "%~dp0find-dotnet.bat" || exit /b 1
if not exist bin mkdir bin
if not exist obj mkdir obj
if not exist res\app.ico powershell -NoProfile -ExecutionPolicy Bypass -File res\make-icon.ps1 || exit /b 1
rc /nologo /fo obj\app.res res\app.rc || exit /b 1
cl /nologo /O2 /MT /EHsc /utf-8 /std:c++17 /W3 /DUNICODE /D_UNICODE /Fo:obj\ src\main.cpp obj\app.res /Fe:bin\NativeWall.exe /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /OPT:REF /OPT:ICF || exit /b 1
if exist bin\settings rmdir /s /q bin\settings
"%DOTNET%" publish settings\NativeWall.Settings.csproj -c Release -r win-x64 --self-contained false -o bin\settings -nologo -v:q || exit /b 1
call "%~dp0build-wallpaper.bat" wallpapers\matrix || exit /b 1
echo OK
