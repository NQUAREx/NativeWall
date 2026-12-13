@echo off
rem Sets DOTNET to a dotnet.exe that has a .NET SDK (10 or newer). Called by build.bat.
rem Order: %NW_DOTNET%, dotnet on PATH, standard install folders, the owner's portable SDK.
set "DOTNET="
if defined NW_DOTNET if exist "%NW_DOTNET%" set "DOTNET=%NW_DOTNET%"
if not defined DOTNET for /f "delims=" %%i in ('where dotnet 2^>nul') do if not defined DOTNET call :try "%%i"
if not defined DOTNET call :try "%ProgramFiles%\dotnet\dotnet.exe"
if not defined DOTNET call :try "%LOCALAPPDATA%\Microsoft\dotnet\dotnet.exe"
if not defined DOTNET call :try "%PUBLIC%\QuietFix\dotnet\dotnet.exe"
if not defined DOTNET (echo .NET SDK 10 not found: install it or set NW_DOTNET to dotnet.exe & exit /b 1)
set DOTNET_CLI_TELEMETRY_OPTOUT=1
set DOTNET_NOLOGO=1
exit /b 0

:try
if not exist "%~1" exit /b 0
for /f "tokens=1 delims=." %%v in ('"%~1" --list-sdks 2^>nul') do if %%v GEQ 10 set "DOTNET=%~1"
exit /b 0
