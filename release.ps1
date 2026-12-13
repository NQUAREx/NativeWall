# Publishes a new NativeWall version: bumps the version in res\app.rc, commits, tags v<version>
# and pushes both. CI then builds and creates the GitHub Release with NativeWall.zip.
#   .\release.ps1            -> patch bump (1.0.0 -> 1.0.1)
#   .\release.ps1 -Minor     -> 1.0.1 -> 1.1.0
#   .\release.ps1 -Major     -> 1.1.0 -> 2.0.0
#   .\release.ps1 -Version 1.4.2
# Commit your actual change first; the working tree must be clean.
param([string]$Version, [switch]$Minor, [switch]$Major)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

if (git status --porcelain) { throw 'Working tree is not clean: commit or stash your changes first.' }
git fetch -q origin --tags
if ($LASTEXITCODE) { throw 'git fetch failed' }

$rc = 'res\app.rc'
$text = [IO.File]::ReadAllText($rc)
if ($text -notmatch '"FileVersion", "(\d+)\.(\d+)\.(\d+)"') { throw "Version not found in $rc" }
$cur = [int[]]($Matches[1], $Matches[2], $Matches[3])

if (-not $Version) {
    if ($Major)     { $new = @(($cur[0] + 1), 0, 0) }
    elseif ($Minor) { $new = @($cur[0], ($cur[1] + 1), 0) }
    else            { $new = @($cur[0], $cur[1], ($cur[2] + 1)) }
    $Version = $new -join '.'
}
if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)$') { throw "Bad version: $Version" }
$tag = "v$Version"
if (git tag -l $tag) { throw "Tag $tag already exists" }

$comma = ($Version -replace '\.', ',') + ',0'
$text = [regex]::Replace($text, '(?<=(?:FILEVERSION|PRODUCTVERSION) )\d+,\d+,\d+,\d+', $comma)
$text = [regex]::Replace($text, '(?<="(?:FileVersion|ProductVersion)", ")\d+\.\d+\.\d+', $Version)
[IO.File]::WriteAllText($rc, $text, (New-Object Text.UTF8Encoding $false))

git add $rc
git commit -q -m "Release $tag"
if ($LASTEXITCODE) { throw 'git commit failed' }
git tag -a $tag -m "NativeWall $Version"
git push -q origin HEAD
if ($LASTEXITCODE) { throw 'git push failed' }
git push -q origin $tag
if ($LASTEXITCODE) { throw 'git push of the tag failed' }
Write-Host "Released $tag. CI builds it: https://github.com/NQUAREx/NativeWall/actions"
