<#
.SYNOPSIS
  Converts the Time module's scripts, dialogues and message files for use
  inside the Arcanum campaign.
.DESCRIPTION
  Part of the module integration mod (see REMASTER.md). Run it after
  Convert-DustyDunesData.ps1, into the same output folder: it adds its entries
  to the files the converters before it wrote. The three maps (objects and
  sectors) are converted by the game, with the same numbers:
    arcanum-ce.exe -window -nosound -debuglog
        -vtconvert:present:timepresent:<this folder>\time.remap -mod:Time
  (and past, future).

  Renumbering (Time -> Arcanum, after Dusty Dunes'):
    maps          5001-5003   -> 5083-5085 (Present, Past, Future; maplist.mes
                                         "Time Present" ..., script teleports)
    scripts       1-50        -> 151-200 (script and dialogue files, object,
                                         tile and timed script calls)
    global flags  1-11        -> 33-43 (scripts, dialogue gf); 44 is new
                                         ("ending shown")
    quests        1001-1004   -> 1921-1924 (gamequest.mes, quest logs,
                                         dialogue qu/qa/qb, script quest checks)
    descriptions  30000-30035 -> 31887-31922 (gamedesc.mes)
    note          1010        -> 1920  (gamenote.mes, Darren's tattered note)
    book          1000-1001   -> 1730-1731 (gamebook.mes, the mine poster)
    townmaps      1-17        -> 159-175 (townmap.mes; the images are stored
                                         as "Time <name>", e.g. "Time town")
    object names  4201 -> 20001, 6401 -> 20002, 6721-6722 -> 20003-20004
                  (the mysterious scroll, the demons' guards, Darren, the
                  mayor; scripts and dialogue "pa" test them, and Arcanum
                  has its own objects with low numbers)
    generators    1-2         -> 201-202 (Arcanum's generators use 1-21)
    AI packet     101         -> 102 (Dusty Dunes added its own 101)
    light schemes 3-4         -> 11-12 ("Time Outside Dungeon", "Time Ruins":
                                         Arcanum's 3 and 4 are other schemes)
    slides        2-5         -> 104-107 (The End, the three endings)

  Left out: quest 1000 and the other entries of the module template, scripts
  997-999 (end slides, death, credits; the ending script does their work),
  the shop map, the module's world map areas and random encounters, and its
  sound scheme files (Arcanum's numbering is the same).

  Way in: the ship captain at the Tarant docks also sails to the module's
  town (its start, 486,54). Way out: the module's own ship captain (script 5,
  now 155), who stood idle "waiting for repairs", now sails back to the
  Tarant docks for the same fare.

  The ending (script 35, now 185, called by the scripts that end the module)
  becomes:
    * the good ending (flag 7): its slide once (flag 44), then the player is
      back at the Tarant docks and the game goes on;
    * the bad endings (flag 6: Darren killed, the demons destroy the town;
      flag 8: Darren dead, the player is trapped in the past): their slide and
      "The End", then the game ends (SAT_REMASTER_END_GAME_SLIDES), as in the
      module. Script 997 is Arcanum's and is not called.
.EXAMPLE
  .\Convert-TimeData.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -OutDir D:\ArcanumRemaster\work\modules\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $OwnPatch = 'Arcanum.PATCH5'
)

. (Join-Path $PSScriptRoot 'ModuleLib.ps1')
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path (Join-Path $OutDir 'slide\dd_credits.bmp'))) { throw "Run Convert-DustyDunesData.ps1 into $OutDir first" }

$arc = Get-ArchiveIndex (Get-ArcanumArchives $GameDir $OwnPatch)
$tm = Get-ArchiveIndex (Get-ModuleArchives $GameDir 'Time')
$ops = Get-OpTypes

$maps = @{ 5083 = 'Time Present'; 5084 = 'Time Past'; 5085 = 'Time Future' }
$start = @(486, 54)
$fare = 200
$docks = @(5000, 62183, 65730)   # the Tarant docks, where the captain's ships land
$endingFlag = 44
$SFO_TRIGGERER = 0
$SFO_ATTACHEE = 1
$SFO_PLAYER = 21
$rules = @{
    gflag  = ,@(1, 11, 32)
    quest  = ,@(1001, 1004, 920)
    script = ,@(1, 50, 150)
    map    = ,@(5001, 5003, 82)
    slide  = ,@(2, 5, 102)
    book   = ,@(1000, 1001, 730)
    name   = @(@(4201, 4201, 15800), @(6401, 6401, 13601), @(6721, 6722, 13282))
    gen    = ,@(1, 2, 200)
}
$slideOf = @{ 'theend' = 104; 'end1' = 105; 'end2' = 106; 'end3' = 107 }
$dlgRules = @{ gf = $rules.gflag; qu = $rules.quest; qa = $rules.quest; qb = $rules.quest; pa = $rules.name }
$label = 'Time integration (remaster).'

# --- Message files -----------------------------------------------------------

Merge-Mes $tm 'mes\gamedesc.mes' @(,@(30000, 30035, 1887)) $label
Merge-Mes $tm 'mes\gamenote.mes' @(,@(1010, 1010, 910)) $label
Merge-Mes $tm 'mes\gamebook.mes' @(,$rules.book[0]) $label
Merge-Mes $tm 'mes\gamequestlog.mes' @(,$rules.quest[0]) $label
Merge-Mes $tm 'mes\gamequestlogdumb.mes' @(,$rules.quest[0]) $label
Merge-Mes $tm 'rules\gamequest.mes' @(,$rules.quest[0]) $label
Merge-Mes $tm 'rules\gameai.mes' @(,@(101, 101, 1)) $label
# Town map names are also their image folders (packed with the "Time " prefix).
$townmaps = foreach ($e in Get-MesEntries (Read-Text $tm 'rules\townmap.mes')) {
    if ($e.Num -ge 1 -and $e.Num -le 17) { "{$($e.Num + 158)}{Time $($e.Text)}" }
}
Merge-Mes $tm 'rules\townmap.mes' @() $label $townmaps
Merge-Mes $tm 'rules\lighting schemes.mes' @() $label @('{11}{Time Outside Dungeon}', '{12}{Time Ruins}')
Write-Out 'rules\Time Outside Dungeon.mes' (Read-Bytes $tm 'rules\outside dungeon.mes')
Write-Out 'rules\Time Ruins.mes' (Read-Bytes $tm 'rules\ruins.mes')
Merge-Mes $tm 'rules\maplist.mes' @() $label @($maps.Keys | Sort-Object | ForEach-Object { "{$_}{$($maps[$_]), $($start[0]), $($start[1]), WorldMap: 0}" })
Merge-Mes $tm 'rules\slide.mes' @() "REMASTER: Time endings (script 185)." @($slideOf.Keys | Sort-Object { $slideOf[$_] } | ForEach-Object { "{$($slideOf[$_])}{tm_$_.bmp 10second.mp3}" })
foreach ($s in $slideOf.Keys) { Write-Out "slide\tm_$s.bmp" (Repair-SlidePalette (Read-Bytes $tm "slide\$s.bmp")) }

# --- Scripts and dialogues ---------------------------------------------------

function Get-NewName([string] $k) {
    $num = [int]$k.Substring(4, 5)
    return $k.Substring(0, 4) + ('{0:D5}' -f ($num + $rules.script[0][2])) + $k.Substring(9)
}

$changed = 0
$n = 0
foreach ($k in ($tm.Keys | Where-Object { $_ -match '^scr\\000([0-4]\d|50).*\.scr$' } | Sort-Object)) {
    if ([int]$k.Substring(4, 5) -eq 0) { continue }
    $b = Read-Bytes $tm $k
    $changed += Update-ScriptNumbers $b $rules $ops
    Write-Out (Get-NewName $k) $b
    $n++
}
"scr: $n scripts, $changed values changed"

$changed = 0
$n = 0
foreach ($k in ($tm.Keys | Where-Object { $_ -match '^dlg\\000([0-4]\d|50).*\.dlg$' } | Sort-Object)) {
    $text = Update-DialogCodes (Read-Text $tm $k) $dlgRules
    $changed += $script:dlgChanged
    Write-Out (Get-NewName $k) $text
    $n++
}
"dlg: $n dialogues, $changed codes changed"

# --- Ending ------------------------------------------------------------------
# Script 35 (now 185) ended the game, and script 997 queued the slides by the
# flags set before: 6 -> end1, 7 -> end2, 8 -> end3, then always "The End".
# Its callers enter at line 0 (end now) and line 2 (end if the attachee, Darren,
# is dead). Both lines keep their numbers.

$f = @{}
foreach ($i in 6, 7, 8) { $f[$i] = $i + $rules.gflag[0][2] }
$endName = Get-NewName 'scr\00035_endgame.scr'
$endScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $endName))
if ([BitConverter]::ToInt32($endScr, 64 + 44) -ne $ops['SAT_END_GAME_AND_PLAY_SLIDES'] -or
    [BitConverter]::ToInt32($endScr, 64 + 2 * 0x84) -ne $ops['SCT_OBJ_IS_DEAD']) { throw "Script 35 is not the end-game script" }
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)

function New-IfLine([int] $cond, [object[]] $condValues, [byte[]] $then, [byte[]] $else = $null) {
    $line = [byte[]]$then.Clone()
    [BitConverter]::GetBytes($cond).CopyTo($line, 0)
    for ($j = 0; $j -lt $condValues.Count; $j++) {
        $line[4 + $j] = $SVT_NUMBER
        [BitConverter]::GetBytes([int]$condValues[$j]).CopyTo($line, 12 + 4 * $j)
    }
    if ($else) { [Array]::Copy($else, 44, $line, 88, 44) }
    return ,$line
}
$goto = { param($n) New-ActionLine $ops['SAT_GOTO'] @($n) }
$skip = New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT
$runDefault = New-ActionLine $ops['SAT_RETURN_AND_RUN_DEFAULT']
# Line 2: the module's own condition (attachee is dead), then go on at 4.
$dead = Get-ScriptLine $endScr 2
[Array]::Copy((& $goto 4), 44, $dead, 44, 44)
[Array]::Copy($runDefault, 44, $dead, 88, 44)
$lines = @(
    (& $goto 4),                                                            # 0
    $runDefault,                                                            # 1
    $dead,                                                                  # 2
    $runDefault,                                                            # 3
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($endingFlag) $skip),              # 4
    (New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] @($endingFlag)),            # 5
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($f[6]) (& $goto 12)),             # 6
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($f[8]) (& $goto 16)),             # 7
    (New-ActionLine $SAT_QUEUE_SLIDE @($slideOf['end2'])),                  # 8  good ending
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES),                             # 9
    # The slideshow is a real-time event, dropped when the map changes: the
    # teleport (line 20) waits a second of game time, which stands still
    # while the slides are shown.
    (New-ActionLine $ops['SAT_CALL_SCRIPT_IN'] @(($rules.script[0][2] + 35), 20, @($SFO_TRIGGERER, 0), @($SFO_ATTACHEE, 0), 1)), # 10
    $skip,                                                                  # 11
    (New-ActionLine $SAT_QUEUE_SLIDE @($slideOf['end1'])),                  # 12 Darren killed
    (New-ActionLine $SAT_QUEUE_SLIDE @($slideOf['theend'])),                # 13
    (New-ActionLine $SAT_REMASTER_END_GAME_SLIDES),                         # 14
    $skip,                                                                  # 15
    (New-ActionLine $SAT_QUEUE_SLIDE @($slideOf['end3'])),                  # 16 trapped in the past
    (New-ActionLine $SAT_QUEUE_SLIDE @($slideOf['theend'])),                # 17
    (New-ActionLine $SAT_REMASTER_END_GAME_SLIDES),                         # 18
    $skip,                                                                  # 19
    (New-ActionLine $SAT_TELEPORT @(@($SFO_PLAYER, 0), $docks[0], $docks[1], $docks[2])), # 20
    $skip)                                                                  # 21
Write-Out $endName (Add-ScriptLines $header $lines)
"${endName}: good ending once then back to Tarant, bad endings end the game"

# --- Way in: the ship captain at the Tarant docks ----------------------------
# After Dusty Dunes' converter: line 29 is the fare, options 30-33 the two
# towns, 34 "somewhere else" (to 47) and 35 the exit; lines 36-43 are free.

$capScrName = 'scr\01749ship_captain.scr'
$capDlgName = 'dlg\01749ship_captain.dlg'
$capScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $capScrName))
$cap = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $capDlgName), $enc))
if ($cap[32][0] -ne 'Dusty Dunes. Here is the money.' -or $cap[34][4] -ne '47' -or $cap[35][0] -ne 'E:' -or $cap.ContainsKey(36)) { throw "Captain dialogue is not as Convert-DustyDunesData.ps1 writes it" }
$vtVoyageLine = [int]($cap[30][4].TrimStart('-'))
$voyage = Get-ScriptLine $capScr $vtVoyageLine
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT) { throw "Captain script line $vtVoyageLine is not the Vormantown voyage" }
$homeVoyage = [byte[]]$voyage.Clone()
$tmVoyageLine = [BitConverter]::ToInt32($capScr, 52)
Set-ActionValue $voyage 4 ($maps.Keys | Sort-Object | Select-Object -First 1)
Set-ActionValue $voyage 5 $start[0]
Set-ActionValue $voyage 6 $start[1]
$capScr = Add-ScriptLines $capScr @($voyage, $skip)
Write-Out $capScrName $capScr

$cap[27][0] = "I have heard there are towns past the edge of the charts. Can you take me to one of them?"
$npc = "Aye, I put in at a few now and again. Vormantown is a rough little port on the far shore, full of dwarves, elves and folk who'd rather not be found. Dusty Dunes is a dry little town on the edge of the wilderness; I can set ye ashore on the coast below it. And there's a quiet fishing town by the sea, with old ruins to the south of it that the folk there don't like to talk about. Any of them'll cost ye $fare coin for the lot of ye."
$cap[29] = @($npc, $npc, '', '', '', '')
foreach ($i in 34, 35) { $cap.Remove($i) }
Add-DialogLine $cap 34 "The town by the ruins. Here is the money." "" "5" "`$`$ $fare" "-$tmVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 35 "Me pay! Ruin town!" "" "-4" "`$`$ $fare" "-$tmVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 36 "I would like to go somewhere else." "" "5" "" "47" ""
Add-DialogLine $cap 37 "E:" "" "1" "" "0" ""
Write-Out $capDlgName (Format-Dialog $cap)
"${capDlgName}: voyage to the town by the ruins at script line $tmVoyageLine"

# --- Way out: the module's ship captain ----------------------------------------
# Script 5 (now 155) floated "me ship needs repairs" lines; now he talks
# (dialogue 155) and sails back to the Tarant docks (script line 2).

$tcName = Get-NewName 'scr\00005_captain.scr'
$tcScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $tcName))
$tcHeader = New-Object byte[] 64
[Array]::Copy($tcScr, $tcHeader, 64)
[BitConverter]::GetBytes([int]0).CopyTo($tcHeader, 52)
Set-ActionValue $homeVoyage 4 $docks[0]
Set-ActionValue $homeVoyage 5 $docks[1]
Set-ActionValue $homeVoyage 6 $docks[2]
Write-Out $tcName (Add-ScriptLines $tcHeader @((New-ActionLine $SAT_DIALOG @(1)), $skip, $homeVoyage, $skip))

$tcDlgName = Get-NewName 'dlg\00005_captain.dlg'
$tc = @{}
$npc = "Ahoy! Me ship's patched up at last. I'm sailin' back to Tarant; I can take ye and yer friends along for $fare coin."
Add-DialogLine $tc 1 $npc $npc "" "" "" ""
Add-DialogLine $tc 2 "Take me to Tarant. Here is the money." "" "5" "`$`$ $fare" "-2" "`$`$ -$fare"
Add-DialogLine $tc 3 "Me pay! Go Tuh-rant!" "" "-4" "`$`$ $fare" "-2" "`$`$ -$fare"
Add-DialogLine $tc 4 "E:" "" "1" "" "0" ""
Write-Out $tcDlgName (Format-Dialog $tc)
"${tcDlgName}: way back to Tarant"
