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
      engine does the same; pointers are rebuilt on load).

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
