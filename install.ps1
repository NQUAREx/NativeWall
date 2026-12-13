# Устанавливает NativeWall для текущего пользователя:
# %LOCALAPPDATA%\Programs\NativeWall, ярлык в меню «Пуск», запись в «Установленных приложениях», автозапуск.
param([switch]$NoAutostart, [switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
$src  = $PSScriptRoot
$dest = Join-Path $env:LOCALAPPDATA 'Programs\NativeWall'
$exe  = Join-Path $dest 'NativeWall.exe'

if (-not (Test-Path "$src\bin\NativeWall.exe")) { throw 'Сначала соберите программу: build.bat' }

# Остановить запущенную копию
if (Test-Path $exe) {
    Start-Process $exe -ArgumentList '/exit'
    $deadline = (Get-Date).AddSeconds(5)
    while ((Get-Process NativeWall -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200 }
}

New-Item -ItemType Directory -Force "$dest\wallpapers", "$dest\sdk" | Out-Null
Copy-Item "$src\bin\NativeWall.exe" $dest -Force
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
$props = @{
    DisplayName = 'NativeWall'; DisplayVersion = '1.0.0'; Publisher = 'NativeWall'
    DisplayIcon = "$exe,0"; InstallLocation = $dest
    UninstallString = "`"$exe`" /uninstall"
}
foreach ($p in $props.GetEnumerator()) { Set-ItemProperty $k $p.Key $p.Value }
Set-ItemProperty $k NoModify 1 -Type DWord; Set-ItemProperty $k NoRepair 1 -Type DWord
Set-ItemProperty $k EstimatedSize $size -Type DWord

if (-not $NoAutostart) {
    Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' NativeWall "`"$exe`" /background"
}
if (-not $NoLaunch) { Start-Process $exe }
"Установлено в $dest"
