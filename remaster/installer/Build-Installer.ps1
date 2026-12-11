<#
.SYNOPSIS
  Builds the Arcanum Remaster setup (ArcanumRemaster-<version>-Setup.exe)
  and a zip with the bare game for players who install by hand.
.DESCRIPTION
  Needs Inno Setup 6 (ISCC.exe) and a 32-bit release build of arcanum-ce.exe
  made from a clean tree. Nothing from the game data goes in: the restored
  content is built by the setup on the player's machine.
.EXAMPLE
  .\Build-Installer.ps1 -Version 1.0.0 -Exe ..\..\out\build\local-vs2026-x86\Release\arcanum-ce.exe
#>
param(
    [Parameter(Mandatory)] [string] $Version,
    [Parameter(Mandatory)] [string] $Exe,
    [string] $OutDir = (Join-Path $PSScriptRoot '..\..\out\installer'),
    [string] $Iscc
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Exe = (Resolve-Path $Exe).Path
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

if (-not $Iscc) {
    $Iscc = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
        (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'),
        (Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe')
    ) | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $Iscc) { throw "Inno Setup 6 not found (winget install JRSoftware.InnoSetup)" }
}

# The game must be the 32-bit build (saves hold raw 32-bit structs).
$fs = [IO.File]::OpenRead($Exe)
try {
    $br = New-Object IO.BinaryReader $fs
    $fs.Position = 0x3C; $pe = $br.ReadInt32()
    $fs.Position = $pe + 4; $machine = $br.ReadUInt16()
} finally { $fs.Dispose() }
if ($machine -ne 0x14C) { throw "$Exe is not a 32-bit (x86) build" }

& $Iscc /Q "/DAppVersion=$Version" "/DExePath=$Exe" "/DRepoRoot=$root" "/DOutDir=$OutDir" (Join-Path $PSScriptRoot 'ArcanumRemaster.iss')
if ($LASTEXITCODE -ne 0) { throw "ISCC failed ($LASTEXITCODE)" }

# Bare game for a manual install: the exe, the data lists and the documents.
$stage = Join-Path $OutDir "ArcanumRemaster-$Version"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory $stage | Out-Null
Copy-Item $Exe, (Join-Path $root 'remaster\data\rarity.ini'), (Join-Path $root 'remaster\data\questitems.ini'), `
    (Join-Path $root 'README.md'), (Join-Path $root 'REMASTER.md'), (Join-Path $root 'LICENSE.md') $stage
$zip = Join-Path $OutDir "ArcanumRemaster-$Version-win32.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip
Remove-Item $stage -Recurse -Force

Get-ChildItem $OutDir -File | Where-Object Name -like "ArcanumRemaster-$Version*" | ForEach-Object {
    '{0}  {1:N0} bytes  SHA256 {2}' -f $_.Name, $_.Length, (Get-FileHash $_.FullName).Hash
}
