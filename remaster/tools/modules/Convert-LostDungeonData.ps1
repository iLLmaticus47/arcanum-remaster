<#
.SYNOPSIS
  Converts the Lost Dungeon of Souls module's scripts, dialogues and message
  files for use inside the Arcanum campaign.
.DESCRIPTION
  Part of the module integration mod (see REMASTER.md). Run it after
  Convert-BuriedSecretsData.ps1, into the same output folder: it adds its
  entries to the files the converters before it wrote. The map (objects and
  sectors) is converted by the game, with the same numbers:
    arcanum-ce.exe -window -nosound -debuglog
        -vtconvert:mainmap:lostdungeon:<this folder>\lostdungeon.remap -mod:LostDungeonofSouls

  Renumbering (Lost Dungeon of Souls -> Arcanum, after Buried Secrets'):
    map           5001        -> 5088 ("Lost Dungeon" in maplist.mes, script
                                         teleports)
    scripts       1-50        -> 351-400 (script and dialogue files, object,
                                         tile and timed script calls, and the
                                         scripts the sarcophagus scripts put
                                         in their own place)
    global flags  1-7         -> 54-60 (scripts, dialogue gf); 61 is new
                                         ("ending shown")
    PC flags      1-3, 10-12  -> 41-43, 50-52 (scripts, dialogue pf:
                                         Samantha, the rescued villagers;
                                         Vormantown has 1-39)
    quests        1000-1001   -> 1951-1952 (gamequest.mes, quest logs,
                                         dialogue qu/qa/qb, script quest
                                         states; in Arcanum, 1000 is one of the
                                         campaign's quests)
    descriptions  30000-30012 -> 31994-32006 (gamedesc.mes)
    keys          10-40       -> 76-106 (gamekey.mes: the module has no names
                                         for them, so they get one)
    books         1010-1033   -> 1770-1793 (gamebook.mes: Fernando's book,
                                         the servant's book, Fernando's journal)
    generators    1-2         -> 207-208
    townmaps      1-10        -> 185-194 (townmap.mes; the images are stored
                                         as "Lost Dungeon <name>")
    slides        1-2         -> 110-111 (the good and the bad ending)

  Left out: quest 1000's template entries, script 997 (the ending script
  does its work), the shop map, the module's random encounters and world map
  area, the stray autosave in its archive.

  Way in: the ship captain at the Tarant docks, second list of ports: the
  village of Mirilor, landing at the module's start (2145,2019). Way out: the carters'
  road to the coast and a boat, 200 coin to the Tarant docks. Samantha (script
  13, now 363) tells of it from the start; the three merchants (scripts 9-11,
  now 359-361) are prisoners in the castle at first, and tell of it once freed.

  The ending (script 24, now 374) is the door the player leaves the castle by
  after Mistress Lavaria. It ended the game with the good slide, or the bad
  one if Samantha died (flag 7, now 60). Now the quest is completed, the slide
  shown once (flag 61), and the door opens as any other.
.EXAMPLE
  .\Convert-LostDungeonData.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -OutDir D:\ArcanumRemaster\work\modules\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $OwnPatch = 'Arcanum.PATCH5'
)

. (Join-Path $PSScriptRoot 'ModuleLib.ps1')
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path (Join-Path $OutDir 'slide\bs_youwin.bmp'))) { throw "Run Convert-BuriedSecretsData.ps1 into $OutDir first" }

$arc = Get-ArchiveIndex (Get-ArcanumArchives $GameDir $OwnPatch)
$ld = Get-ArchiveIndex (Get-ModuleArchives $GameDir 'LostDungeonofSouls')
$ops = Get-OpTypes

$mapNum = 5088
$mapName = 'Lost Dungeon'
$start = @(2145, 2019)
$fare = 200
$docks = @(5000, 62183, 65730)   # the Tarant docks, where the captain's ships land
$endingFlag = 61
$goodSlide = 110
$badSlide = 111
$QUEST_STATE_COMPLETED = 4
$SFO_TRIGGERER = 0
$rules = @{
    gflag  = ,@(1, 7, 53)
    pflag  = @(@(1, 3, 40), @(10, 12, 40))
    quest  = ,@(1000, 1001, 951)
    script = ,@(1, 50, 350)
    map    = ,@(5001, 5001, 87)
    book   = ,@(1010, 1033, 760)
    gen    = ,@(1, 2, 206)
}
$samanthaDead = 7 + $rules.gflag[0][2]
$dlgRules = @{ gf = $rules.gflag; pf = $rules.pflag; qu = $rules.quest; qa = $rules.quest; qb = $rules.quest }
$label = 'Lost Dungeon of Souls integration (remaster).'
$keys = @(10, 15, 16, 20, 25, 30, 40)

# --- Message files -----------------------------------------------------------

Merge-Mes $ld 'mes\gamedesc.mes' @(,@(30000, 30012, 1994)) $label
Merge-Mes $ld 'mes\gamebook.mes' @(,$rules.book[0]) $label
Merge-Mes $ld 'mes\gamekey.mes' @() $label @($keys | ForEach-Object { "{$($_ + 66)}{Key from the Castle of Mirilor}" })
Merge-Mes $ld 'mes\gamequestlog.mes' @(,$rules.quest[0]) $label
Merge-Mes $ld 'mes\gamequestlogdumb.mes' @(,$rules.quest[0]) $label
Merge-Mes $ld 'rules\gamequest.mes' @(,$rules.quest[0]) $label
# Town map names are also their image folders (packed with the prefix).
$townmaps = foreach ($e in Get-MesEntries (Read-Text $ld 'rules\townmap.mes')) {
    if ($e.Num -ge 1 -and $e.Num -le 10) { "{$($e.Num + 184)}{Lost Dungeon $($e.Text)}" }
}
Merge-Mes $ld 'rules\townmap.mes' @() $label $townmaps
Merge-Mes $ld 'rules\maplist.mes' @() $label @("{$mapNum}{$mapName, $($start[0]), $($start[1]), WorldMap: 0}")
Merge-Mes $ld 'rules\slide.mes' @() "REMASTER: Lost Dungeon of Souls endings (script 374)." @(
    "{$goodSlide}{ld_good.bmp 10second.mp3}", "{$badSlide}{ld_bad.bmp 10second.mp3}")
Write-Out 'slide\ld_good.bmp' (Repair-SlidePalette (Read-Bytes $ld 'slide\goodslide.bmp'))
Write-Out 'slide\ld_bad.bmp' (Repair-SlidePalette (Read-Bytes $ld 'slide\badslide.bmp'))

# --- Scripts and dialogues ---------------------------------------------------

function Get-NewName([string] $k) {
    $num = [int]$k.Substring(4, 5)
    return $k.Substring(0, 4) + ('{0:D5}' -f ($num + $rules.script[0][2])) + $k.Substring(9)
}
function Test-ModuleFile([string] $k, [string] $kind) {
    if ($k -notmatch "^$kind\\(\d{5}).*\.$kind$") { return $false }
    $num = [int]$Matches[1]
    return $num -ge $rules.script[0][0] -and $num -le $rules.script[0][1]
}
function Find-NewName([string] $kind, [int] $num) {
    $k = @($ld.Keys | Where-Object { $_ -like ('{0}\{1:D5}*.{0}' -f $kind, $num) })
    if ($k.Count -ne 1) { throw "No single $kind file $num" }
    return Get-NewName $k[0]
}

$changed = 0
$n = 0
foreach ($k in ($ld.Keys | Where-Object { Test-ModuleFile $_ 'scr' } | Sort-Object)) {
    $b = Read-Bytes $ld $k
    $changed += Update-ScriptNumbers $b $rules $ops
    Write-Out (Get-NewName $k) $b
    $n++
}
"scr: $n scripts, $changed values changed"

$changed = 0
$n = 0
foreach ($k in ($ld.Keys | Where-Object { Test-ModuleFile $_ 'dlg' } | Sort-Object)) {
    $text = Update-DialogCodes (Read-Text $ld $k) $dlgRules
    $changed += $script:dlgChanged
    Write-Out (Get-NewName $k) $text
    $n++
}
"dlg: $n dialogues, $changed codes changed"

# --- Ending ------------------------------------------------------------------
# Script 24 (now 374), on the castle's way out: END_GAME_AND_PLAY_SLIDES, and
# script 997 queued the good slide, or the bad one with flag 7.

function New-IfLine([int] $cond, [object[]] $condValues, [byte[]] $then) {
    $line = [byte[]]$then.Clone()
    [BitConverter]::GetBytes($cond).CopyTo($line, 0)
    for ($j = 0; $j -lt $condValues.Count; $j++) {
        $line[4 + $j] = $SVT_NUMBER
        [BitConverter]::GetBytes([int]$condValues[$j]).CopyTo($line, 12 + 4 * $j)
    }
    return ,$line
}
$runDefault = New-ActionLine $ops['SAT_RETURN_AND_RUN_DEFAULT']
$skip = New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT
$endName = Find-NewName 'scr' 24
$endScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $endName))
if ([BitConverter]::ToInt32($endScr, 52) -ne 2 -or [BitConverter]::ToInt32($endScr, 64 + 44) -ne $SAT_END_GAME_AND_PLAY_SLIDES) { throw "Script 24 is not the end-game script" }
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)
$quest = $rules.quest[0][0] + $rules.quest[0][2]
$lines = @(
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($endingFlag) $runDefault),        # 0
    (New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] @($endingFlag)),            # 1
    (New-ActionLine $ops['SAT_SET_PC_QUEST_STATE'] @(@($SFO_TRIGGERER, 0), $quest, $QUEST_STATE_COMPLETED)), # 2
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($samanthaDead) (New-ActionLine $ops['SAT_GOTO'] @(7))), # 3
    (New-ActionLine $SAT_QUEUE_SLIDE @($goodSlide)),                        # 4
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES),                             # 5
    $runDefault,                                                            # 6
    (New-ActionLine $SAT_QUEUE_SLIDE @($badSlide)),                         # 7 Samantha died
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES),                             # 8
    $runDefault)                                                            # 9
Write-Out $endName (Add-ScriptLines $header $lines)
"${endName}: quest completed and the ending slide once, then the game goes on"

# --- Way in: the ship captain at the Tarant docks ----------------------------
# Second list of ports: Worthington 901-902, the temple 903-904 (from the
# converters before), back 905-906, exit 907. Mirilor goes in at 905.

$capScrName = 'scr\01749ship_captain.scr'
$capDlgName = 'dlg\01749ship_captain.dlg'
$capScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $capScrName))
$cap = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $capDlgName), $enc))
if ($cap[903][0] -ne 'The temple. Here is the money.' -or $cap[905][4] -ne '29' -or $cap[907][0] -ne 'E:' -or $cap.ContainsKey(908)) { throw "Captain dialogue is not as Convert-BuriedSecretsData.ps1 writes it" }
$vtVoyageLine = [int]($cap[30][4].TrimStart('-'))
$voyage = Get-ScriptLine $capScr $vtVoyageLine
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT) { throw "Captain script line $vtVoyageLine is not the Vormantown voyage" }
$homeVoyage = [byte[]]$voyage.Clone()
$ldVoyageLine = [BitConverter]::ToInt32($capScr, 52)
Set-ActionValue $voyage 4 $mapNum
Set-ActionValue $voyage 5 $start[0]
Set-ActionValue $voyage 6 $start[1]
Write-Out $capScrName (Add-ScriptLines $capScr @($voyage, $skip))

$cap = Move-DialogLines $cap 905 2
$npc = "Farther up the coast there's Worthington, a new settlement in the hills above a little cove. I hear there's been trouble up there of late; nobody's come down in weeks. Down the river there's an old temple where pilgrims go, with a cemetery the priests keep locked. And past the marshes there's Mirilor, a village under an old castle; ye'll not find a cheerier place, they tell me, though I've never seen anyone come back to say so. I can take ye to any of them for $fare coin."
$cap[900] = @($npc, $npc, '', '', '', '')
Add-DialogLine $cap 905 "Mirilor. Here is the money." "" "5" "`$`$ $fare" "-$ldVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 906 "Me pay! Castle town!" "" "-4" "`$`$ $fare" "-$ldVoyageLine" "`$`$ -$fare"
Write-Out $capDlgName (Format-Dialog $cap)
"${capDlgName}: Mirilor at script line $ldVoyageLine"

# --- Way out: the village merchants ------------------------------------------
# Each has two greetings: line 1 (the player rescued him) and line 20 (not).
# Both get "back to Tarant" (lines 5-6 and 26-27); line 40 is the answer,
# script line 8 the voyage.

Set-ActionValue $homeVoyage 4 $docks[0]
Set-ActionValue $homeVoyage 5 $docks[1]
Set-ActionValue $homeVoyage 6 $docks[2]
$npc = "The carters' road runs from the village down through the marshes to the coast, where the fishing boats put in. The carter still goes down most mornings, dead or no dead; for $fare coin he and the boatmen will see you safe to the Tarant docks."
foreach ($num in 9, 10, 11) {
    $sName = Find-NewName 'scr' $num
    $dName = Find-NewName 'dlg' $num
    $s = [IO.File]::ReadAllBytes((Join-Path $OutDir $sName))
    if ([BitConverter]::ToInt32($s, 52) -ne 8 -or [BitConverter]::ToInt32($s, 64 + 4 * 0x84 + 44) -ne $SAT_DIALOG -or [BitConverter]::ToInt32($s, 64 + 6 * 0x84 + 44) -ne $SAT_DIALOG) { throw "$sName is not a merchant script" }
    $line = [BitConverter]::ToInt32($s, 52)
    Write-Out $sName (Add-ScriptLines $s @($homeVoyage, $skip))
    $d = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $dName), $enc))
    foreach ($i in 5, 6, 26, 27, 40, 41, 42, 43, 44) { if ($d.ContainsKey($i)) { throw "$dName line $i is taken" } }
    foreach ($i in 5, 26) {
        Add-DialogLine $d $i "I need to get back to Tarant. Is there a road from here?" "" "5" "" "40" ""
        Add-DialogLine $d ($i + 1) "Me wan' go Tuh-rant." "" "-4" "" "40" ""
    }
    Add-DialogLine $d 40 $npc $npc "" "" "" ""
    Add-DialogLine $d 41 "Then I'll take the wagon. [Leave for Tarant, $fare coin]" "" "5" "`$`$ $fare" "-$line" "`$`$ -$fare"
    Add-DialogLine $d 42 "Me go wagon! [Go Tuh-rant, $fare coin]" "" "-4" "`$`$ $fare" "-$line" "`$`$ -$fare"
    Add-DialogLine $d 43 "Not yet. There is something else." "" "5" "" "20" ""
    Add-DialogLine $d 44 "Not now." "" "-4" "" "20" ""
    Write-Out $dName (Format-Dialog $d)
    "${dName}: way back to Tarant"
}

# --- Way out: Samantha ---------------------------------------------------------
# The merchants are prisoners in the castle until the player frees them, so
# Samantha, who is in the village from the start, knows the way too. Her
# menus as a follower (110 and 230) already show five options, so the new one
# shows in two copies: before the player has read Fernando's book (gf54 0) and
# after telling her what it says (lf10 1); in between, option 117 or 237 takes
# its place. Lines 120 and up move by 10 to make room. Line 300 is the answer,
# script line 18 the voyage.

$sName = Find-NewName 'scr' 13
$dName = Find-NewName 'dlg' 13
$s = [IO.File]::ReadAllBytes((Join-Path $OutDir $sName))
$dialogAt = @{ 1 = 110; 7 = 90; 9 = 1; 14 = 210; 16 = 140 }
if ([BitConverter]::ToInt32($s, 52) -ne 18) { throw "$sName is not Samantha's script" }
foreach ($i in $dialogAt.Keys) {
    $a = 64 + $i * 0x84 + 44
    if ([BitConverter]::ToInt32($s, $a) -ne $SAT_DIALOG -or [BitConverter]::ToInt32($s, $a + 12) -ne $dialogAt[$i]) { throw "$sName line $i is not dialogue line $($dialogAt[$i])" }
}
if ((Move-ScriptDialogLines $s 120 10) -ne 2) { throw "$sName dialogue lines did not move" }
# Line 11 floats dialogue line 219 over her head.
$a = 64 + 11 * 0x84 + 44
if ([BitConverter]::ToInt32($s, $a) -ne $ops['SAT_FLOAT_LINE'] -or [BitConverter]::ToInt32($s, $a + 12) -ne 219) { throw "$sName line 11 is not float line 219" }
[BitConverter]::GetBytes([int]229).CopyTo($s, $a + 12)
$line = [BitConverter]::ToInt32($s, 52)
Write-Out $sName (Add-ScriptLines $s @($homeVoyage, $skip))

$d = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $dName), $enc))
if ($d[110][0] -ne 'Yes?' -or $d[230][0] -ne 'Anything else?' -or $d[117][3] -ne 'gf54 1, lf10 0') { throw "$dName is not Samantha's dialogue" }
$d = Move-DialogLines $d 120 10
$smart = "I need to get back to Tarant. Is there a way out of here?"
$dumb = "Me wan' go Tuh-rant."
foreach ($i in 4, 95, 153, 223) {
    Add-DialogLine $d $i $smart "" "5" "" "300" ""
    Add-DialogLine $d ($i + 1) $dumb "" "-4" "" "300" ""
}
foreach ($i in 120, 250) {
    Add-DialogLine $d $i $smart "" "5" "gf54 0" "300" ""
    Add-DialogLine $d ($i + 1) $smart "" "5" "lf10 1" "300" ""
    Add-DialogLine $d ($i + 2) $dumb "" "-4" "gf54 0" "300" ""
    Add-DialogLine $d ($i + 3) $dumb "" "-4" "lf10 1" "300" ""
}
$npc = "There is the old carters' road, down through the marshes to the coast, where the fishing boats put in. No one from the village has dared it since the dead came, but you might. The boatmen will take you to the Tarant docks for $fare coin."
Add-DialogLine $d 300 $npc $npc "" "" "" ""
Add-DialogLine $d 301 "Then I'll take the road. [Leave for Tarant, $fare coin]" "" "5" "`$`$ $fare" "-$line" "`$`$ -$fare"
Add-DialogLine $d 302 "Me go! [Go Tuh-rant, $fare coin]" "" "-4" "`$`$ $fare" "-$line" "`$`$ -$fare"
Add-DialogLine $d 303 "Not yet." "" "5" "" "0" ""
Add-DialogLine $d 304 "Not now." "" "-4" "" "0" ""
Write-Out $dName (Format-Dialog $d)
"${dName}: way back to Tarant"
