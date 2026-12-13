# Устанавливает NativeWall для текущего пользователя:
# %LOCALAPPDATA%\Programs\NativeWall, ярлык в меню «Пуск», запись в «Установленных приложениях», автозапуск.
# Окно настроек (settings\NativeWall.Settings.exe, WinUI 3) требует .NET 10 Runtime.
param([switch]$NoAutostart, [switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
$src  = $PSScriptRoot
$dest = Join-Path $env:LOCALAPPDATA 'Programs\NativeWall'
$exe  = Join-Path $dest 'NativeWall.exe'

if (-not (Test-Path "$src\bin\NativeWall.exe") -or -not (Test-Path "$src\bin\settings\NativeWall.Settings.exe")) {
    throw 'Сначала соберите программу: build.bat'
}

# Остановить запущенную копию (вместе с ней закрывается и окно настроек)
if (Test-Path $exe) {
    Start-Process $exe -ArgumentList '/exit'
    $deadline = (Get-Date).AddSeconds(5)
    while ((Get-Process NativeWall, NativeWall.Settings -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200 }
}

New-Item -ItemType Directory -Force "$dest\wallpapers", "$dest\sdk" | Out-Null
Copy-Item "$src\bin\NativeWall.exe" $dest -Force
if (Test-Path "$dest\settings") { Remove-Item "$dest\settings" -Recurse -Force }
Copy-Item "$src\bin\settings" "$dest\settings" -Recurse -Force
Copy-Item "$src\sdk\*" "$dest\sdk" -Force
Copy-Item "$src\build-wallpaper.bat", "$src\find-msvc.bat", "$src\README.md" $dest -Force
# Обои: обновляем поставляемые, пользовательские папки не трогаем
Get-ChildItem "$src\wallpapers" -Directory | ForEach-Object {
    $d = Join-Path "$dest\wallpapers" $_.Name
    New-Item -ItemType Directory -Force $d | Out-Null
    Copy-Item "$($_.FullName)\*" $d -Recurse -Force
}

# Ярлык в меню «Пуск» (по нему программа находится в поиске Windows)
$lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'NativeWall.lnk'
$sh = New-Object -ComObject WScript.Shell
$s = $sh.CreateShortcut($lnk)
$s.TargetPath = $exe; $s.WorkingDirectory = $dest; $s.IconLocation = "$exe,0"
$s.Description = 'Живые обои рабочего стола'
$s.Save()

# «Параметры → Приложения → Установленные приложения»
$k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\NativeWall'
New-Item $k -Force | Out-Null
$size = [int]((Get-ChildItem $dest -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
$version = (Get-Item $exe).VersionInfo.ProductVersion
$props = @{
    DisplayName = 'NativeWall'; DisplayVersion = $version; Publisher = 'NativeWall'
    DisplayIcon = "$exe,0"; InstallLocation = $dest
    UninstallString = "`"$exe`" /uninstall"
}
foreach ($p in $props.GetEnumerator()) { Set-ItemProperty $k $p.Key $p.Value }
Set-ItemProperty $k NoModify 1 -Type DWord; Set-ItemProperty $k NoRepair 1 -Type DWord
Set-ItemProperty $k EstimatedSize $size -Type DWord

if (-not $NoAutostart) {
    Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' NativeWall "`"$exe`" /background"
}

$runtimes = Get-ChildItem "$env:ProgramFiles\dotnet\shared\Microsoft.NETCore.App" -Directory -ErrorAction SilentlyContinue |
    Where-Object { [int]($_.Name.Split('.')[0]) -ge 10 }
if (-not $runtimes) {
    Write-Warning 'Для окна настроек нужен .NET 10 Runtime: https://dotnet.microsoft.com/download/dotnet/10.0 (обои работают и без него).'
}

if (-not $NoLaunch) { Start-Process $exe }
"Установлено в $dest (версия $version)"
