<#
.SYNOPSIS
  Builds the module integration mod (Arcanum.PATCH5) from the user's own
  module archives: Vormantown, Dusty Dunes, Time, Hellgate, Buried Secrets
  and Lost Dungeon of Souls.
.DESCRIPTION
  Runs every step from scratch, in order (each data converter adds to the
  files the one before it wrote):
    1. remaster\tools\vormantown\Convert-VormantownData.ps1
    2. Convert-DustyDunesData.ps1
    3. Convert-TimeData.ps1
    4. Convert-HellgateData.ps1
    5. Convert-BuriedSecretsData.ps1
    6. Convert-LostDungeonData.ps1
    7. the game's map converter for each map (-vtconvert), unless -SkipMaps
    8. Pack-VormantownMod.ps1 into <WorkDir>\Arcanum.PATCH5
  With -Install the archive is copied to <GameDir>\modules (close the game
  first). Nothing else in the game folder is changed, except the map
  converter's output in <GameDir>\vtconvert.
.EXAMPLE
  .\Build-ModulesMod.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -WorkDir D:\ArcanumRemaster\work\modules -Exe arcanum-ce-dev.exe -Install
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $WorkDir,
    [string] $Exe = 'arcanum-ce.exe',
    [switch] $SkipMaps,
    [switch] $Install
)

$ErrorActionPreference = 'Stop'
$tools = Split-Path $PSScriptRoot -Parent
$out = Join-Path $WorkDir 'out'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }

"== Vormantown data"
& (Join-Path $tools 'vormantown\Convert-VormantownData.ps1') -GameDir $GameDir -OutDir $out
"== Dusty Dunes data"
& (Join-Path $PSScriptRoot 'Convert-DustyDunesData.ps1') -GameDir $GameDir -OutDir $out
"== Time data"
& (Join-Path $PSScriptRoot 'Convert-TimeData.ps1') -GameDir $GameDir -OutDir $out
"== Hellgate data"
& (Join-Path $PSScriptRoot 'Convert-HellgateData.ps1') -GameDir $GameDir -OutDir $out
"== Buried Secrets data"
& (Join-Path $PSScriptRoot 'Convert-BuriedSecretsData.ps1') -GameDir $GameDir -OutDir $out
"== Lost Dungeon of Souls data"
& (Join-Path $PSScriptRoot 'Convert-LostDungeonData.ps1') -GameDir $GameDir -OutDir $out

# Map converter runs: source map dir, output dir, remap file (none: the
# Vormantown rules built into the game), module; and the name the map is
# stored under in the archive (the map's maplist.mes name, which the game
# uses as its folder).
$maps = @(
    @{ Src = 'multiplayer-map'; Dst = 'vormantown'; Remap = $null; Module = 'vormantown'; Name = 'vormantown' },
    @{ Src = 'dusty dunes'; Dst = 'dustydunes'; Remap = (Join-Path $PSScriptRoot 'dustydunes.remap'); Module = 'Dusty Dunes'; Name = 'dusty dunes' },
    @{ Src = 'present'; Dst = 'timepresent'; Remap = (Join-Path $PSScriptRoot 'time.remap'); Module = 'Time'; Name = 'time present' },
    @{ Src = 'past'; Dst = 'timepast'; Remap = (Join-Path $PSScriptRoot 'time.remap'); Module = 'Time'; Name = 'time past' },
    @{ Src = 'future'; Dst = 'timefuture'; Remap = (Join-Path $PSScriptRoot 'time.remap'); Module = 'Time'; Name = 'time future' },
    @{ Src = 'main'; Dst = 'hellgate'; Remap = (Join-Path $PSScriptRoot 'hellgate.remap'); Module = 'Hellgate'; Name = 'hellgate' },
    @{ Src = 'mainmap'; Dst = 'buriedsecrets'; Remap = (Join-Path $PSScriptRoot 'buriedsecrets.remap'); Module = 'BuriedSecrets'; Name = 'buried secrets' },
    @{ Src = 'mainmap'; Dst = 'lostdungeon'; Remap = (Join-Path $PSScriptRoot 'lostdungeon.remap'); Module = 'LostDungeonofSouls'; Name = 'lost dungeon' }
)

if (-not $SkipMaps) {
    foreach ($m in $maps) {
        "== Map $($m.Src) -> $($m.Dst)"
        $dst = Join-Path $GameDir "vtconvert\maps\$($m.Dst)"
        if (Test-Path $dst) { Remove-Item $dst -Recurse -Force }
        $arg = "-window -nosound -debuglog -vtconvert:$($m.Src):$($m.Dst)"
        if ($m.Remap) { $arg += ":$($m.Remap)" }
        $arg += " -mod:$($m.Module)"
        $p = Start-Process (Join-Path $GameDir $Exe) -ArgumentList $arg -WorkingDirectory $GameDir -PassThru -Wait
        Select-String (Join-Path $GameDir 'debug.log') -Pattern '^vtconvert: \d+ objects' | ForEach-Object Line
        if ($p.ExitCode -ne 0) { throw "Map converter failed for $($m.Src) (see debug.log)" }
    }
}

"== Pack"
$patch = Join-Path $WorkDir 'Arcanum.PATCH5'
& (Join-Path $tools 'vormantown\Pack-VormantownMod.ps1') -GameDir $GameDir -ConvertedDir $out `
    -MapDir ($maps | ForEach-Object { Join-Path $GameDir "vtconvert\maps\$($_.Dst)" }) `
    -MapName ($maps | ForEach-Object { $_.Name }) `
    -TownmapModule @('Vormantown', 'Dusty Dunes', 'Time', 'Hellgate', 'BuriedSecrets', 'LostDungeonofSouls') -TownmapPrefix @('', '', 'Time ', 'Hellgate ', 'Buried Secrets ', 'Lost Dungeon ') -Out $patch

if ($Install) {
    # Only programs run from the game folder count (the remaster's setup is
    # named Arcanum* too).
    $gameRoot = [IO.Path]::GetFullPath($GameDir).TrimEnd('\') + '\'
    if (Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($gameRoot, [StringComparison]::OrdinalIgnoreCase) }) {
        throw "Close the game before installing"
    }
    Copy-Item $patch (Join-Path $GameDir 'modules\Arcanum.PATCH5') -Force
    "installed: modules\Arcanum.PATCH5"
}
