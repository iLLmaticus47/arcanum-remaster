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
    [switch] $IncludeTownmaps,
    # The mod's own archive, when installed, is not read: it holds this
    # script's earlier output.
    [string] $OwnPatch = 'Arcanum.PATCH5'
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
$arcArchives += @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match '^Arcanum\.(dat|PATCH\d+)$' -and $_.Name -ne $OwnPatch } | Sort-Object Name | ForEach-Object FullName)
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
    if ($IncludeTownmaps) { Write-Out $k (Read-Bytes $vt $k) }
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

# --- Way in and way out ------------------------------------------------------
# In: the generic ship captain (script and dialogue 1749) gets a Vormantown
# option. Its greeting options run up to the exit at line 26 with the next
# line (27) taken, and a line's options are the following entries up to the
# next NPC line, so every line from 27 on moves up by 10, with everything that
# points to them: responses, "fl" actions and the script's dialog lines. The
# new options come after the exit: the game shows at most 5 options, so in a
# crowded greeting they drop out rather than the exit.
# Only the Tarant captain sails there. His local flags can't tell (flag 21 is
# "in Tarant"), because SAT_DIALOG writes the script's counters over its local
# flags (original engine behaviour; the Tarant captain in real saves reads as
# the Caladon one). So the option runs a new script line that checks where the
# captain stands: near the Tarant docks it opens the fare (29), anywhere else
# the captain sends the player to Tarant (34). The voyage itself is a copy of
# the existing Tarant voyage (line 20) with the destination changed.
# Out: the elven ship captain on the Vormantown pier (script and dialogue 20)
# signals the Tarant packet: a copy of the same voyage line, unchanged.

$SAT_DIALOG = 4
$SAT_FADE_AND_TELEPORT = 102
$SCT_OBJ_WITHIN_RANGE = 34
$SFO_ATTACHEE = 1
$tarantDocks = @(62183, 65730)   # where the Tarant voyage lands, next to his ship
$tarantRange = 50
$lineShiftFrom = 27
$lineShift = 10
$fare = 200

function Add-ScriptLines([byte[]] $b, [byte[][]] $lines) {
    $count = [BitConverter]::ToInt32($b, 52)
    $out = New-Object byte[] (64 + ($count + $lines.Count) * 0x84)
    [Array]::Copy($b, $out, 64 + $count * 0x84)
    for ($i = 0; $i -lt $lines.Count; $i++) { $lines[$i].CopyTo($out, 64 + ($count + $i) * 0x84) }
    [BitConverter]::GetBytes([int]($count + $lines.Count)).CopyTo($out, 52)
    $max = [BitConverter]::ToInt32($b, 56)
    if ($max -lt $count + $lines.Count) { [BitConverter]::GetBytes([int]($count + $lines.Count)).CopyTo($out, 56) }
    return ,$out
}
function Get-ScriptLine([byte[]] $b, [int] $i) {
    $line = New-Object byte[] 0x84
    [Array]::Copy($b, 64 + $i * 0x84, $line, 0, 0x84)
    return ,$line
}
function Set-ActionValue([byte[]] $line, [int] $op, [int] $value) {
    if ($line[44 + 4 + $op] -ne $SVT_NUMBER) { throw "Operand $op is not a number" }
    [BitConverter]::GetBytes($value).CopyTo($line, 44 + 12 + 4 * $op)
}

$captainScr = Read-Bytes $arc 'scr\01749ship_captain.scr'
$voyage = Get-ScriptLine $captainScr 20     # Tarant: FADE_AND_TELEPORT(time, sound, movie, pc, 5000, 62183, 65730)
$voyageEnd = Get-ScriptLine $captainScr 21  # RETURN_AND_SKIP_DEFAULT
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT -or [BitConverter]::ToInt32($voyage, 44 + 12 + 16) -ne 5000) { throw "Captain script line 20 is not the Tarant voyage" }
$newLine = [int]([BitConverter]::ToInt32($captainScr, 52))

# Captain's own dialog lines from line 27 on move with the dialogue.
$count = [BitConverter]::ToInt32($captainScr, 52)
$dialogRefs = 0
for ($i = 0; $i -lt $count; $i++) {
    foreach ($a in @((64 + $i * 0x84 + 44), (64 + $i * 0x84 + 88))) {
        if ([BitConverter]::ToInt32($captainScr, $a) -eq $SAT_DIALOG) {
            if (Set-Operand $captainScr $a 0 $lineShiftFrom 100000 $lineShift) { $dialogRefs++ }
        }
    }
}
$toVormantown = [byte[]]$voyage.Clone()
Set-ActionValue $toVormantown 4 5081
Set-ActionValue $toVormantown 5 1916
Set-ActionValue $toVormantown 6 134
# IF (attachee) is within 50 tiles of the Tarant docks THEN dialog 29 ELSE dialog 34
$atTarant = New-Object byte[] 0x84
[BitConverter]::GetBytes([int]$SCT_OBJ_WITHIN_RANGE).CopyTo($atTarant, 0)
$atTarant[4] = $SFO_ATTACHEE; $atTarant[5] = $SVT_NUMBER; $atTarant[6] = $SVT_NUMBER; $atTarant[7] = $SVT_NUMBER
[BitConverter]::GetBytes([int]$tarantRange).CopyTo($atTarant, 12 + 4)
[BitConverter]::GetBytes([int]$tarantDocks[0]).CopyTo($atTarant, 12 + 8)
[BitConverter]::GetBytes([int]$tarantDocks[1]).CopyTo($atTarant, 12 + 12)
foreach ($at in @(@(44, 29), @(88, 34))) {
    [BitConverter]::GetBytes([int]$SAT_DIALOG).CopyTo($atTarant, $at[0])
    $atTarant[$at[0] + 4] = $SVT_NUMBER
    [BitConverter]::GetBytes([int]$at[1]).CopyTo($atTarant, $at[0] + 12)
}
$checkLine = $newLine + 2
$captainScr = Add-ScriptLines $captainScr @($toVormantown, $voyageEnd, $atTarant)
Write-Out 'scr\01749ship_captain.scr' $captainScr
"scr\01749ship_captain.scr: $dialogRefs dialog lines moved, voyage to Vormantown at line $newLine, Tarant check at line $checkLine"

# Dialogue entries by number; written back sorted, as the game reads them.
function Read-Dialog([string] $text) {
    # A plain hashtable: an [ordered] one would read $entries[26] as a position.
    $entries = @{}
    foreach ($m in $dlgLine.Matches($text)) {
        $entries[[int]$m.Groups[1].Value] = @($m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value, $m.Groups[6].Value, $m.Groups[7].Value)
    }
    return $entries
}
function Write-Dialog([string] $name, $entries) {
    $lines = foreach ($n in ($entries.Keys | Sort-Object)) { $f = $entries[$n]; "{$n}{$($f[0])}{$($f[1])}{$($f[2])}{$($f[3])}{$($f[4])}{$($f[5])}" }
    Write-Out $name (($lines -join "`r`n") + "`r`n")
}
function Add-DialogLine($entries, [int] $n, [string] $text, [string] $female, [string] $iq, [string] $cond, [string] $response, [string] $action) {
    if ($entries.Contains($n)) { throw "Dialogue line $n is taken" }
    $entries[$n] = @($text, $female, $iq, $cond, $response, $action)
}

$captainText = Read-Text $arc 'dlg\01749ship_captain.dlg'
$old = Read-Dialog $captainText
if ($old.Count -ne ($dlgLine.Matches($captainText)).Count) { throw "Duplicate dialogue lines" }
$captain = @{}
$moved = 0
foreach ($n in $old.Keys) {
    $f = [string[]]$old[$n].Clone()
    if ($f[4] -match '^\s*(\d+)\s*$' -and [int]$Matches[1] -ge $lineShiftFrom) { $f[4] = [string]([int]$Matches[1] + $lineShift); $moved++ }
    $f[5] = [regex]::Replace($f[5], '(?<![a-z])fl(\s*)(\d+)', { param($m) if ([int]$m.Groups[2].Value -ge $lineShiftFrom) { $script:moved++; 'fl' + $m.Groups[1].Value + ([int]$m.Groups[2].Value + $lineShift) } else { $m.Value } })
    $captain[$(if ($n -ge $lineShiftFrom) { $n + $lineShift } else { $n })] = $f
}
if ($old[26][0] -ne 'E:') { throw "Captain dialogue line 26 is not the greeting's exit" }
Add-DialogLine $captain 27 "I have heard tell of a town called Vormantown, across the sea. Can you take me there?" "" "5" "" "-$checkLine" ""
Add-DialogLine $captain 28 "Me hear of Vor-man town. You take me dere?" "" "-4" "" "-$checkLine" ""
$npc = "Vormantown... Aye, I know the place. A rough little port on the far shore, full of dwarves, elves and folk who'd rather not be found. I put in there now and again. It'll cost ye $fare coin for the lot of ye."
Add-DialogLine $captain 29 $npc $npc "" "" "" ""
Add-DialogLine $captain 30 "Here is the money. Let us sail." "" "5" "`$`$ $fare" "-$newLine" "`$`$ -$fare"
Add-DialogLine $captain 31 "Me pay! We go!" "" "-4" "`$`$ $fare" "-$newLine" "`$`$ -$fare"
Add-DialogLine $captain 32 "I would like to go somewhere else." "" "5" "" "$($lineShiftFrom + $lineShift)" ""
Add-DialogLine $captain 33 "E:" "" "1" "" "0" ""
$npc = "Vormantown? Aye, I know of it, but I don't sail there from this port. Ships for Vormantown leave from the Tarant docks."
Add-DialogLine $captain 34 $npc $npc "" "" "" ""
Add-DialogLine $captain 35 "Then let us speak of something else." "" "5" "" "1" ""
Add-DialogLine $captain 36 "Okay." "" "-4" "" "1" ""
Write-Dialog 'dlg\01749ship_captain.dlg' $captain
"dlg\01749ship_captain.dlg: $moved references moved, Vormantown option added"

# The way back, on the elven ship captain in Vormantown.
$elfScr = [IO.File]::ReadAllBytes((Join-Path $OutDir 'scr\00020elven_ship_captain.scr'))
$backLine = [BitConverter]::ToInt32($elfScr, 52)
$elfScr = Add-ScriptLines $elfScr @($voyage, $voyageEnd)
Write-Out 'scr\00020elven_ship_captain.scr' $elfScr

$elf = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir 'dlg\00020elven_ship_captain.dlg'), $enc))
if ($elf[6][0] -ne 'E:') { throw "Elven captain dialogue line 6 is not the greeting's exit" }
$elf.Remove(6)
Add-DialogLine $elf 6 "I need passage back to Tarant." "" "5" "" "22" ""
Add-DialogLine $elf 7 "Me go back Tarant?" "" "-4" "" "22" ""
Add-DialogLine $elf 8 "E:" "" "1" "" "0" ""
$npc = "Not on this ship. But the Tarant packet calls at this pier, and I can signal her for ye. Her captain takes $fare coin for the crossing."
Add-DialogLine $elf 22 $npc $npc "" "" "" ""
Add-DialogLine $elf 23 "Signal her, please. Here is the fare." "" "5" "`$`$ $fare" "-$backLine" "`$`$ -$fare"
Add-DialogLine $elf 24 "Me pay! Me go home!" "" "-4" "`$`$ $fare" "-$backLine" "`$`$ -$fare"
Add-DialogLine $elf 25 "Not yet." "" "5" "" "1" ""
Add-DialogLine $elf 26 "E:" "" "1" "" "0" ""
Write-Dialog 'dlg\00020elven_ship_captain.dlg' $elf
"dlg\00020elven_ship_captain.dlg: way back to Tarant at script line $backLine"

# --- Fixes to Vormantown's own dialogues -------------------------------------
# Responses that lead to lines the files do not have (the game's -dialogcheck
# reports them). Each is pointed where the matching line beside it goes.

function Repair-DialogLine([string] $name, [int] $n, [string] $oldResponse, [string] $newResponse, [string] $oldAction, [string] $newAction) {
    $path = Join-Path $OutDir $name
    $d = Read-Dialog ([IO.File]::ReadAllText($path, $enc))
    $f = $d[$n]
    if ($null -eq $f -or $f[4] -ne $oldResponse -or $f[5] -ne $oldAction) { throw "$name line $n is not as expected" }
    $f[4] = $newResponse
    $f[5] = $newAction
    Write-Dialog $name $d
}
# Qin'ar: "Perhaps I could be of assistance?" when someone else already took the job: 120 -> 122, as line 101.
Repair-DialogLine 'dlg\00012qinar.dlg' 99 '120' '122' '' ''
# Veryk: "Done." / "Okay!" in the same case went to an exit line: -> 125, his directions, as in the main branch.
Repair-DialogLine 'dlg\00013veryk.dlg' 131 '127' '125' '' ''
Repair-DialogLine 'dlg\00013veryk.dlg' 132 '127' '125' '' ''
# Priscilla: "So you'll join me again?" went to missing lines 278/281: as line 259, "Will you join me?".
Repair-DialogLine 'dlg\00027priscilla_penn.dlg' 225 '278' '263' 'jo 0 281' 'jo 0 266'
Repair-DialogLine 'dlg\00027priscilla_penn.dlg' 226 '278' '263' 'jo 0 281' 'jo 0 266'
"dlg: 5 Vormantown dialogue lines repaired"

# --- Ending ------------------------------------------------------------------
# Oren Vorman's death (script 45) calls script 46 ten seconds later, which in
# multiplayer ends the game with Vormantown's three slides (queued by its
# script 997, which is left out). In the campaign that would end Arcanum, so
# script 46 queues the same slides itself and shows them with the remaster's
# SAT_REMASTER_PLAY_SLIDES, after which the game goes on. The slides join
# Arcanum's slide list as 100-102 (Arcanum's run to 55) under new file names,
# since Arcanum has a slide\batescastle.bmp of its own; 10second.mp3 is
# Arcanum's.

$SAT_RETURN_AND_SKIP_DEFAULT = 1
$SAT_QUEUE_SLIDE = 131
$SAT_END_GAME_AND_PLAY_SLIDES = 132
$SAT_REMASTER_PLAY_SLIDES = 1000
$slides = @(@(100, 'oren.bmp'), @(101, 'batescastle.bmp'), @(102, 'bodiesneverfound.bmp'))

$endScr = Read-Bytes $vt 'scr\00046end_game.scr'
if ([BitConverter]::ToInt32($endScr, 52) -ne 2 -or [BitConverter]::ToInt32($endScr, 44 + 64) -ne $SAT_END_GAME_AND_PLAY_SLIDES) { throw "Script 46 is not the end-game script" }
function New-ActionLine([int] $action, [int] $value) {
    $line = New-Object byte[] 0x84
    [BitConverter]::GetBytes($action).CopyTo($line, 44)
    $line[44 + 4] = $SVT_NUMBER
    [BitConverter]::GetBytes($value).CopyTo($line, 44 + 12)
    return ,$line
}
# Opcode numbers by name, from the engine's enums.
function Get-OpTypes() {
    $h = @{}
    $src = Get-Content (Join-Path $PSScriptRoot "..\..\..\src\game\script.h") -Raw
    foreach ($enum in 'ScriptConditionType', 'ScriptActionType') {
        $body = [regex]::Match($src, "(?s)typedef enum $enum \{(.*?)\}").Groups[1].Value
        $body = [regex]::Replace($body, '//[^\n]*', '')
        $i = 0
        foreach ($m in [regex]::Matches($body, '(S[AC]T_[A-Z0-9_]+)(\s*=\s*(\d+))?')) {
            if ($m.Groups[3].Success) { $i = [int]$m.Groups[3].Value }
            $h[$m.Groups[1].Value] = $i
            $i++
        }
    }
    return $h
}
$ops = Get-OpTypes
# Global flags 62 (Oren is dead) and 63 (Shackleford paid the reward): the
# modules after Vormantown took 21-61.
$orenDeadFlag = 62
$rewardFlag = 63

$lines = @()
foreach ($s in $slides) { $lines += ,(New-ActionLine $SAT_QUEUE_SLIDE $s[0]) }
$lines += ,(New-ActionLine $SAT_REMASTER_PLAY_SLIDES 0)
$lines += ,(New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] $orenDeadFlag)   # line 4: ARCANUM_DEV_SCRIPT=46:4 sets it alone
$lines += ,(New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT 0)
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)
Write-Out 'scr\00046end_game.scr' (Add-ScriptLines $header $lines)

$slideMes = (Read-Text $arc 'rules\slide.mes').TrimEnd("`r", "`n")
if ($slideMes -match '(?m)^\{10[0-2]\}') { throw "Arcanum's slide.mes already has slides 100-102" }
$slideMes += "`r`n`r`n// REMASTER: Vormantown ending (script 46).`r`n"
foreach ($s in $slides) {
    $slideMes += "{$($s[0])}{vt_$($s[1]) 10second.mp3}`r`n"
    Write-Out "slide\vt_$($s[1])" (Read-Bytes $vt "slide\$($s[1])")
}
Write-Out 'rules\slide.mes' $slideMes
"scr\00046end_game.scr: slides 100-102 shown in game, flag $orenDeadFlag set, the game goes on"

# --- Aftermath: Shackleford's reward -----------------------------------------
# In multiplayer the game ended with Oren, so nobody in Vormantown has a word
# for afterwards: Shackleford keeps floating his line from before the
# basement (424) to a player who has the key (PC flag 19). Now, once Oren is
# dead (flag 62), he opens a new talk instead: what happened, then 2000 gold
# as the executor of Vorman's estate (flag 63, paid once), and later a short
# greeting. Script 1 line 4 (the float) becomes IF flag 62 THEN GOTO 10 ELSE
# the float; new lines 10-11 pick the talk. Lines 0-9 keep their numbers, as
# the dialogue runs line 8 (the key).

$reward = 2000
$shScr = [IO.File]::ReadAllBytes((Join-Path $OutDir 'scr\00001shackleford.scr'))
$float = Get-ScriptLine $shScr 4
if ([BitConverter]::ToInt32($shScr, 52) -ne 10 -or [BitConverter]::ToInt32($float, 44) -ne $ops['SAT_FLOAT_LINE'] -or [BitConverter]::ToInt32($float, 56) -ne 424) { throw "Shackleford script line 4 is not the float line 424" }
$afterLine = 10
$line4 = New-Object byte[] 0x84
[BitConverter]::GetBytes([int]$ops['SCT_GLOBAL_FLAG']).CopyTo($line4, 0)
$line4[4] = $SVT_NUMBER
[BitConverter]::GetBytes([int]$orenDeadFlag).CopyTo($line4, 12)
[Array]::Copy((New-ActionLine $ops['SAT_GOTO'] $afterLine), 44, $line4, 44, 44)
[Array]::Copy($float, 44, $line4, 88, 44)
$line4.CopyTo($shScr, 64 + 4 * 0x84)
# 10: IF flag 63 THEN dialog 530 (later) ELSE dialog 500 (the reward talk); 11: return
$pick = New-Object byte[] 0x84
[BitConverter]::GetBytes([int]$ops['SCT_GLOBAL_FLAG']).CopyTo($pick, 0)
$pick[4] = $SVT_NUMBER
[BitConverter]::GetBytes([int]$rewardFlag).CopyTo($pick, 12)
[Array]::Copy((New-ActionLine $SAT_DIALOG 530), 44, $pick, 44, 44)
[Array]::Copy((New-ActionLine $SAT_DIALOG 500), 44, $pick, 88, 44)
$shScr = Add-ScriptLines $shScr @($pick, (New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT 0))
Write-Out 'scr\00001shackleford.scr' $shScr

$sh = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir 'dlg\00001shackleford.dlg'), $enc))
$npc = "[Shackleford rushes to meet you.] You're alive! I heard the most dreadful noises from beneath the house...and then nothing at all. Please, tell me...what happened down there?"
Add-DialogLine $sh 500 $npc $npc "" "" "" ""
Add-DialogLine $sh 501 "Oren is dead. I'm sorry, but Mr. Vorman did not survive either." "" "5" "" "510" ""
Add-DialogLine $sh 502 "Oren monster dead. Vermin dead too. Sorry." "" "-4" "" "510" ""
$npc = "[He lowers his head for a long moment.] Then it's over. Mr. Vorman meant well, I think...but his experiments brought nothing but grief to this town. You have done Vormantown, the elves of Ter'elon and the Stone Heart Clan a very great service."
Add-DialogLine $sh 510 $npc $npc "" "" "" ""
Add-DialogLine $sh 511 "What will become of Vormantown now?" "" "5" "" "520" ""
Add-DialogLine $sh 512 "What happen to town now?" "" "-4" "" "520" ""
$npc = "That remains to be seen. As Mr. Vorman's lawyer I am the executor of his estate, and I know what is owed to the one who stopped this madness. Please, take this...$reward gold pieces. [He hands you a heavy purse.] The elves and the dwarves will hear of what you did here, I'll see to that."
Add-DialogLine $sh 520 $npc $npc "" "" "" ""
Add-DialogLine $sh 521 "Thank you, Shackleford. Farewell." "" "5" "" "0" "gf$rewardFlag 1, `$`$$reward"
Add-DialogLine $sh 522 "Tanks! Bye!" "" "-4" "" "0" "gf$rewardFlag 1, `$`$$reward"
$npc = "Ah, the hero of Vormantown! Things are quieter here now, thanks to you. Safe travels, and do come back to visit."
$fem = "Ah, the heroine of Vormantown! Things are quieter here now, thanks to you. Safe travels, and do come back to visit."
Add-DialogLine $sh 530 $npc $fem "" "" "" ""
Add-DialogLine $sh 531 "Farewell, Shackleford." "" "5" "" "0" ""
Add-DialogLine $sh 532 "Bye!" "" "-4" "" "0" ""
Write-Dialog 'dlg\00001shackleford.dlg' $sh
"Shackleford: after Oren, a $reward gold reward (flags $orenDeadFlag/$rewardFlag, script lines $afterLine-$($afterLine + 1), dialogue 500-532)"
