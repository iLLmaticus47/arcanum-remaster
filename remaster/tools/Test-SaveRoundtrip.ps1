<#
.SYNOPSIS
  Save compatibility regression test (golden master) for the Arcanum remaster.
.DESCRIPTION
  For every save in the module's Save folder, runs
      arcanum-ce.exe -roundtrip:Slot9999:<save>
  which loads the save exactly like the Load menu and writes it straight back.

  -Baseline   stores the unpacked output as the reference. Make the baseline with an
              engine build that has been verified against the original Arcanum.exe
              (load/save in both directions by hand).
  (default)   compares the current build's output against the baseline.

  Comparison rules:
    * every file in the archive must be byte-identical, except thumbnails (.bmp, not archived);
    * data.sav is split into its save modules (using the engine log) and each module must be
      byte-identical, except the Anim module, which is compared by size only: it is a raw dump of
      structs that contain memory pointers, so its bytes change from run to run (the original
      engine does the same; pointers are rebuilt on load);
    * in the TimeEvent module, the 22 bytes after the type of an empty object parameter
      (OID_TYPE_NULL in both saves) may differ: they are uninitialized stack memory that the
      loader never reads (see Get-TimeEventNullIdNoise).

  Why not compare the roundtrip output with the input save? Loading always schedules a clock tick
  and some animation events that would run on the first frame of real play. The roundtrip saves
  before any frame, so its output never equals the input; it does equal itself across builds.
.EXAMPLE
  .\Test-SaveRoundtrip.ps1 -Baseline
  .\Test-SaveRoundtrip.ps1
  .\Test-SaveRoundtrip.ps1 -Slot Slot0006
#>
param(
    [switch] $Baseline,
    [string] $GameDir = "D:\ArcanumRemaster\game\Arcanum",
    [string] $Exe = "arcanum-ce.exe",
    [string] $Module = "Arcanum",
    [string] $Slot = "Slot*",
    [string] $BaselineDir = "D:\ArcanumRemaster\work\roundtrip-baseline",
    [string] $WorkDir = "D:\ArcanumRemaster\work\roundtrip",
    [int] $TimeoutSec = 180
)

$ErrorActionPreference = 'Stop'
$expand = Join-Path $PSScriptRoot "Expand-ArcanumSave.ps1"
$saveDir = Join-Path $GameDir "modules\$Module\Save"
$exePath = Join-Path $GameDir $Exe
$logPath = Join-Path $GameDir "roundtrip.log"
$sizeOnlyModules = @("Anim")
if (-not (Test-Path $exePath)) { throw "Missing $exePath" }

function Remove-TestSlot {
    Get-ChildItem $saveDir -File -Filter "Slot9999*" -ErrorAction SilentlyContinue | Remove-Item -Force
}

# Module layout of a save file from the engine log: name, start offset, end offset (exclusive).
# data.sav is written by gamelib_save, data2.sav by gameuilib_save; both start at offset 4.
$moduleLogPrefix = @{ "data.sav" = "gamelib_save"; "data2.sav" = "gameuilib_save" }
function Get-ModuleMap([string] $log, [string] $prefix) {
    $map = @(); $start = 4
    foreach ($l in Get-Content $log) {
        if ($l -match "^$prefix`: Function \d+ \((.+?)\).*wrote to: (\d+)") {
            $end = [int]$matches[2]
            $map += [pscustomobject]@{ Name = $matches[1]; Start = $start; End = $end }
            $start = $end + 4   # skip the 0xBEEFCAFE sentinel
        }
    }
    return , $map
}

function Test-SameBytes([byte[]] $x, [byte[]] $y, [int] $from, [int] $to) {
    for ($i = $from; $i -lt $to; $i++) { if ($x[$i] -ne $y[$i]) { return $i } }
    return -1
}

# TimeEvent noise. An event parameter that holds no object is written as an ObjectID with type
# OID_TYPE_NULL (0) whose other 22 bytes are uninitialized stack memory
# (object_save_obj_handle_safe; the original engine does the same). The loader never reads them,
# so they change from run to run. Get-TimeEventNullIdNoise parses the module with the parameter
# layout of each event type, taken from src/game/timeevent.c, and returns those byte offsets.
$timeEventTypeFlags = $null
function Get-TimeEventTypeFlags {
    if ($script:timeEventTypeFlags) { return , $script:timeEventTypeFlags }
    $src = Join-Path $PSScriptRoot "..\..\src\game\timeevent.c"
    $flagVal = @{ P0_INT = 0x1; P0_OBJ = 0x2; P0_LOC = 0x4; P1_INT = 0x8; P1_OBJ = 0x10; P1_LOC = 0x20
        P2_INT = 0x40; P2_OBJ = 0x80; P2_LOC = 0x100; P3_INT = 0x200; P3_OBJ = 0x400; P3_LOC = 0x800
        P0_FLOAT = 0x1000; P1_FLOAT = 0x2000; P2_FLOAT = 0x4000; P3_FLOAT = 0x8000 }
    $flags = New-Object System.Collections.Generic.List[int]
    foreach ($l in Get-Content $src) {
        if ($l -match '^\s*/\*\s*TIMEEVENT_TYPE_\w+ \*/ \{ "[^"]*", \w+, ([^,]+),') {
            $f = 0
            foreach ($t in ($matches[1] -split '\|')) {
                $t = $t.Trim()
                if ($t -match '^\d+$') { $f = $f -bor [int]$t } elseif ($flagVal.ContainsKey($t)) { $f = $f -bor $flagVal[$t] }
            }
            $flags.Add($f)
        }
    }
    $script:timeEventTypeFlags = $flags.ToArray()
    return , $script:timeEventTypeFlags
}

function Get-TimeEventNullIdNoise([byte[]] $x, [int] $start, [int] $end) {
    $flags = Get-TimeEventTypeFlags
    $noise = New-Object System.Collections.Generic.HashSet[int]
    $p = $start + 24   # real, game and animation clocks
    for ($list = 0; $list -lt 3; $list++) {
        $count = [BitConverter]::ToInt32($x, $p); $p += 4
        for ($n = 0; $n -lt $count; $n++) {
            $type = [BitConverter]::ToInt32($x, $p + 8); $p += 12
            if ($type -lt 0 -or $type -ge $flags.Length) { return $null }
            $f = $flags[$type]
            for ($k = 0; $k -lt 4; $k++) {
                if ($f -band (1 -shl (3 * $k))) { $p += 4 }
                elseif ($f -band (2 -shl (3 * $k))) {
                    if ([BitConverter]::ToInt16($x, $p) -eq 0) { for ($i = 2; $i -lt 24; $i++) { [void]$noise.Add($p + $i) } }
                    $p += 36   # ObjectID, location, map
                }
                elseif ($f -band (4 -shl (3 * $k))) { $p += 8 }
                elseif ($f -band (0x1000 -shl $k)) { $p += 4 }
            }
            if ($p -gt $end) { return $null }
        }
    }
    if ($p -ne $end) { return $null }
    return , $noise
}

function Test-TimeEventSame([byte[]] $x, [byte[]] $y, [int] $from, [int] $to) {
    $nx = Get-TimeEventNullIdNoise $x $from $to; $ny = Get-TimeEventNullIdNoise $y $from $to
    if ($null -eq $nx -or $null -eq $ny) { return $from }
    for ($i = $from; $i -lt $to; $i++) {
        if ($x[$i] -ne $y[$i] -and -not ($nx.Contains($i) -and $ny.Contains($i))) { return $i }
    }
    return -1
}

function Compare-Output([string] $ref, [string] $cur) {
    $diffs = New-Object System.Collections.Generic.List[string]
    $refFiles = @{}; Get-ChildItem "$ref\save" -Recurse -File | ForEach-Object { $refFiles[$_.FullName.Substring($ref.Length + 6)] = $_.FullName }
    $curFiles = @{}; Get-ChildItem "$cur\save" -Recurse -File | ForEach-Object { $curFiles[$_.FullName.Substring($cur.Length + 6)] = $_.FullName }

    foreach ($k in ($refFiles.Keys | Sort-Object)) {
        if (-not $curFiles.ContainsKey($k)) { $diffs.Add("missing: $k"); continue }
        $x = [IO.File]::ReadAllBytes($refFiles[$k]); $y = [IO.File]::ReadAllBytes($curFiles[$k])

        if ($moduleLogPrefix.ContainsKey($k)) {
            $mr = Get-ModuleMap "$ref\roundtrip.log" $moduleLogPrefix[$k]; $mc = Get-ModuleMap "$cur\roundtrip.log" $moduleLogPrefix[$k]
            if (($mr.Name -join ",") -ne ($mc.Name -join ",")) { $diffs.Add("${k}: module list changed"); continue }
            for ($m = 0; $m -lt $mr.Count; $m++) {
                $a = $mr[$m]; $b = $mc[$m]
                if (($a.End - $a.Start) -ne ($b.End - $b.Start)) {
                    $diffs.Add("$k/$($a.Name): size $($a.End - $a.Start) -> $($b.End - $b.Start)"); continue
                }
                if ($sizeOnlyModules -contains $a.Name) { continue }
                if ($a.Start -ne $b.Start) { $diffs.Add("$k/$($a.Name): moved"); continue }
                $at = Test-SameBytes $x $y $a.Start $a.End
                if ($at -ge 0 -and $a.Name -eq "TimeEvent") { $at = Test-TimeEventSame $x $y $a.Start $a.End }
                if ($at -ge 0) { $diffs.Add(("{0}/{1}: bytes differ @0x{2:X}" -f $k, $a.Name, $at)) }
            }
            continue
        }

        if ($x.Length -ne $y.Length) { $diffs.Add("size: $k ($($x.Length) -> $($y.Length))"); continue }
        $at = Test-SameBytes $x $y 0 $x.Length
        if ($at -ge 0) { $diffs.Add(("bytes: {0} @0x{1:X}" -f $k, $at)) }
    }
    foreach ($k in ($curFiles.Keys | Sort-Object)) { if (-not $refFiles.ContainsKey($k)) { $diffs.Add("added: $k") } }
    return , $diffs
}

$results = @()
Remove-TestSlot
$saves = Get-ChildItem $saveDir -File -Filter "*.gsi" |
    Where-Object { $_.Name -like "$Slot*" -and $_.Name -notlike "Slot9999*" -and $_.Name -notlike "SlotAuto*" } |
    Sort-Object Name

foreach ($gsi in $saves) {
    $base = [IO.Path]::GetFileNameWithoutExtension($gsi.Name)
    $slotName = $base.Substring(0, 8)
    $out = Join-Path $(if ($Baseline) { $BaselineDir } else { $WorkDir }) $slotName
    Remove-Item -Recurse -Force $out -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $out | Out-Null
    Write-Host "== $base"

    Remove-Item $logPath -ErrorAction SilentlyContinue
    $p = Start-Process -FilePath $exePath -WorkingDirectory $GameDir -PassThru `
        -ArgumentList @("-window", "-nosound", "-roundtrip:Slot9999:$base")
    $finished = $p.WaitForExit($TimeoutSec * 1000)
    if (Test-Path $logPath) { Copy-Item $logPath "$out\roundtrip.log" -Force }
    $err = $null
    if (-not $finished) { $p.Kill(); $err = "timeout" }
    elseif ($p.ExitCode -ne 0) { $err = "exit code $($p.ExitCode)" }
    elseif (-not (Test-Path (Join-Path $saveDir "Slot9999.tfai"))) { $err = "no output archive" }
    if ($err) {
        $results += [pscustomobject]@{ Save = $base; Result = "FAIL"; Details = $err }
        Remove-TestSlot; continue
    }

    & $expand -Archive (Join-Path $saveDir "Slot9999") -Destination "$out\save" | Out-Null
    Remove-TestSlot

    if ($Baseline) {
        $results += [pscustomobject]@{ Save = $base; Result = "BASELINE"; Details = "" }
        continue
    }

    $ref = Join-Path $BaselineDir $slotName
    if (-not (Test-Path "$ref\save")) {
        $results += [pscustomobject]@{ Save = $base; Result = "NO-BASELINE"; Details = "run with -Baseline first" }
        continue
    }
    $d = Compare-Output $ref $out
    if ($d.Count -eq 0) {
        $results += [pscustomobject]@{ Save = $base; Result = "PASS"; Details = "" }
        Remove-Item -Recurse -Force $out
    } else {
        $results += [pscustomobject]@{ Save = $base; Result = "DIFF"; Details = ($d -join "; ") }
    }
}

$results | Format-Table -AutoSize -Wrap
if ($results | Where-Object { $_.Result -notin @("PASS", "BASELINE") }) { exit 1 } else { exit 0 }
