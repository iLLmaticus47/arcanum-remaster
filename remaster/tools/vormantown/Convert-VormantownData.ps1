<#
.SYNOPSIS
  Converts the Vormantown module's scripts, dialogues and message files for use
  inside the Arcanum campaign.
.DESCRIPTION
  Part of the Vormantown integration mod (see REMASTER.md). The map itself
  (objects and sectors) is converted by the game: arcanum-ce.exe
  -vtconvert:multiplayer-map:vormantown -mod:vormantown. This script does the
  plain data files and must use the same renumbering:

    map           5001        -> 5081   (maplist.mes, script teleports)
    quests        1000-1005   -> 1900-1905 (gamequest.mes, quest logs,
                                         dialogue qu/qa/qb, script quest checks)
    descriptions  30000-30039 -> 31800-31839 (gamedesc.mes)
    keys          2-3         -> 69-70  (gamekey.mes)
    book text     1000-1021   -> 1700-1721 (gamebook.mes)
    townmaps      1-11        -> 145-155 (townmap.mes)

  Script and dialogue numbers (1-46), global flags (1-12) and PC flags (10-39)
  do not collide with Arcanum's and are kept. Scripts 997-999 (multiplayer end
  slides, death, credits) are left out.

  Message files are written as Arcanum's own file with the Vormantown entries
  appended, so the output replaces the game's copy. Reads only the archives
  (never loose files), so it can be run again over its own output.

  Output: <OutDir>\scr, dlg, mes, rules, townmap, laid out like the game data.
.EXAMPLE
  .\Convert-VormantownData.ps1 -GameDir "D:\Games\Arcanum" -OutDir .\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    # Town map images unpack to about 7 GB of bitmaps (16 MB compressed), so
    # they are only written when asked; the packed mod keeps them compressed.
    [switch] $IncludeTownmaps
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$src = Get-Content (Join-Path $PSScriptRoot "..\Build-HdInterface.ps1") -Raw
$cs = [regex]::Match($src, "(?s)-TypeDefinition @'\r?\n(.*?)\r?\n'@").Groups[1].Value
if (-not ("ArcanumHd" -as [type])) { Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition $cs }

$enc = [Text.Encoding]::GetEncoding(1252)
$OutDir = [IO.Path]::GetFullPath($OutDir)

# Archive sets; a later archive's copy of a file replaces an earlier one.
function Get-ArchiveIndex([string[]] $archives) {
    $index = @{}
    foreach ($a in $archives) {
        foreach ($e in [ArcanumHd]::ListDat($a)) {
            if ($e.Size -gt 0) { $index[$e.Name.ToLowerInvariant()] = $e }
        }
    }
    return $index
}

$moduleDir = Join-Path $GameDir "modules"
$arcArchives = @(Get-ChildItem $GameDir -Filter *.dat | Sort-Object Name | ForEach-Object FullName)
$arcArchives += @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match '^Arcanum\.(dat|PATCH\d+)$' } | Sort-Object Name | ForEach-Object FullName)
$vtArchives = @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match '^Vormantown\.(dat|PATCH\d+)$' } | Sort-Object Name | ForEach-Object FullName)
if ($vtArchives.Count -eq 0) { throw "Vormantown.dat not found in $moduleDir" }

$arc = Get-ArchiveIndex $arcArchives
$vt = Get-ArchiveIndex $vtArchives

function Read-Bytes($index, [string] $name) {
    $e = $index[$name.ToLowerInvariant()]
    if ($null -eq $e) { throw "Missing $name" }
    # The comma keeps PowerShell from unrolling the array into a copy.
    return ,([ArcanumHd]::Extract($e))
}
function Read-Text($index, [string] $name) { $enc.GetString((Read-Bytes $index $name)) }
function Write-Out([string] $name, $data) {
    $p = Join-Path $OutDir $name
    New-Item -ItemType Directory -Force (Split-Path $p -Parent) | Out-Null
    if ($data -is [string]) { $data = $enc.GetBytes($data) }
    [IO.File]::WriteAllBytes($p, $data)
}

# Message entries: {number}{text}, text may span lines.
$mesEntry = [regex]'(?s)\{(\d+)\}\{(.*?)\}'
function Get-MesEntries([string] $text) {
    $list = @()
    $clean = [regex]::Replace($text, '(?m)^\s*//.*$', '')
    foreach ($m in $mesEntry.Matches($clean)) {
        $list += [pscustomobject]@{ Num = [int]$m.Groups[1].Value; Text = $m.Groups[2].Value }
    }
    return $list
}

# Appends the Vormantown entries [first..last] to Arcanum's file, moved by delta.
function Merge-Mes([string] $name, [int] $first, [int] $last, [int] $delta) {
    $arcText = Read-Text $arc $name
    $taken = @{}
    foreach ($e in Get-MesEntries $arcText) { $taken[$e.Num] = $true }
    $lines = New-Object System.Collections.Generic.List[string]
    foreach ($e in Get-MesEntries (Read-Text $vt $name)) {
        if ($e.Num -lt $first -or $e.Num -gt $last) { continue }
        $n = $e.Num + $delta
        if ($taken.ContainsKey($n)) { throw "$name already has entry $n" }
        $lines.Add("{$n}{$($e.Text)}")
    }
    $out = $arcText.TrimEnd() + "`r`n`r`n// Vormantown integration (remaster): entries $first-$last of the Vormantown module, moved by $delta.`r`n" + ($lines -join "`r`n") + "`r`n"
    Write-Out $name $out
    "{0}: {1} entries" -f $name, $lines.Count
}

# --- Message files -----------------------------------------------------------

Merge-Mes 'mes\gamedesc.mes' 30000 30039 1800
Merge-Mes 'mes\gamekey.mes' 2 3 67
Merge-Mes 'mes\gamebook.mes' 1000 1021 700
Merge-Mes 'mes\gamequestlog.mes' 1000 1005 900
Merge-Mes 'mes\gamequestlogdumb.mes' 1000 1005 900
Merge-Mes 'rules\gamequest.mes' 1000 1005 900
Merge-Mes 'rules\townmap.mes' 1 11 144

# Map list: the new map, entered by teleport only (no world map area).
$mapList = Read-Text $arc 'rules\maplist.mes'
if ($mapList -match '\{5081\}') { throw "maplist.mes already has 5081" }
Write-Out 'rules\maplist.mes' ($mapList.TrimEnd() + "`r`n`r`n// Vormantown integration (remaster).`r`n{5081}{Vormantown, 1916, 134, WorldMap: 0}`r`n")
"rules\maplist.mes: 1 entry"

# --- Town maps ---------------------------------------------------------------

$arcTownmaps = @{}
foreach ($k in $arc.Keys) { if ($k -match '^townmap\\([^\\]+)\\') { $arcTownmaps[$Matches[1]] = $true } }
$n = 0
foreach ($k in $vt.Keys) {
    if ($k -notmatch '^townmap\\([^\\]+)\\') { continue }
    if ($arcTownmaps.ContainsKey($Matches[1])) { throw "Town map folder '$($Matches[1])' exists in Arcanum" }
    Write-Out $k (Read-Bytes $vt $k)
    $n++
}
if ($IncludeTownmaps) { "townmap: $n files" } else { "townmap: $n files checked (not written, see -IncludeTownmaps)" }

# --- Scripts -----------------------------------------------------------------
# 64-byte header, then 0x84-byte lines: condition, action, else action, each
# = type (int) + 8 operand types (bytes) + 8 operand values (ints).

$SCT_PC_QUEST_STATE = 6
$SAT_TELEPORT = 44
$SVT_NUMBER = 3
$teleports = 0
$questChecks = 0

function Set-Operand([byte[]] $b, [int] $at, [int] $op, [int] $from, [int] $to, [int] $delta) {
    if ($b[$at + 4 + $op] -ne $SVT_NUMBER) { return $false }
    $p = $at + 12 + 4 * $op
    $v = [BitConverter]::ToInt32($b, $p)
    if ($v -lt $from -or $v -gt $to) { return $false }
    [BitConverter]::GetBytes([int]($v + $delta)).CopyTo($b, $p)
    return $true
}

foreach ($k in ($vt.Keys | Where-Object { $_ -match '^scr\\(\d{5}).*\.scr$' } | Sort-Object)) {
    $num = [int]([regex]::Match($k, '^scr\\(\d{5})').Groups[1].Value)
    if ($num -ge 997) { continue }
    $b = Read-Bytes $vt $k
    $count = [BitConverter]::ToInt32($b, 52)
    for ($i = 0; $i -lt $count; $i++) {
        $o = 64 + $i * 0x84
        if ([BitConverter]::ToInt32($b, $o) -eq $SCT_PC_QUEST_STATE) {
            if (Set-Operand $b $o 1 1000 1005 900) { $questChecks++ }
        }
        foreach ($a in @(($o + 44), ($o + 88))) {
            if ([BitConverter]::ToInt32($b, $a) -eq $SAT_TELEPORT) {
                if (Set-Operand $b $a 1 5001 5001 80) { $teleports++ }
            }
        }
    }
    Write-Out $k $b
}
"scr: $teleports teleports, $questChecks quest checks"

# --- Dialogues ---------------------------------------------------------------
# {line}{text}{female text}{intelligence}{conditions}{response}{actions}

$dlgLine = [regex]'\{(\d+)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}'
$questCode = [regex]'(?<![a-z])(qu|qa|qb)(\s*)(100[0-5])(?!\d)'
$dlgQuests = 0
foreach ($k in ($vt.Keys | Where-Object { $_ -match '^dlg\\.*\.dlg$' } | Sort-Object)) {
    $text = Read-Text $vt $k
    $text = $dlgLine.Replace($text, {
        param($m)
        $g = $m.Groups
        $fix = {
            param($s)
            $questCode.Replace($s, { param($q) $script:dlgQuests++; $q.Groups[1].Value + $q.Groups[2].Value + ([int]$q.Groups[3].Value + 900) })
        }
        '{' + $g[1].Value + '}{' + $g[2].Value + '}{' + $g[3].Value + '}{' + $g[4].Value + '}{' + (& $fix $g[5].Value) + '}{' + $g[6].Value + '}{' + (& $fix $g[7].Value) + '}'
    })
    Write-Out $k $text
}
"dlg: $dlgQuests quest codes"
