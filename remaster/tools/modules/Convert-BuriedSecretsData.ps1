<#
.SYNOPSIS
  Converts the Buried Secrets module's scripts, dialogues and message files
  for use inside the Arcanum campaign.
.DESCRIPTION
  Part of the module integration mod (see REMASTER.md). Run it after
  Convert-HellgateData.ps1, into the same output folder: it adds its entries
  to the files the converters before it wrote. The map (objects and sectors)
  is converted by the game, with the same numbers:
    arcanum-ce.exe -window -nosound -debuglog
        -vtconvert:mainmap:buriedsecrets:<this folder>\buriedsecrets.remap -mod:BuriedSecrets

  Renumbering (Buried Secrets -> Arcanum, after Hellgate's):
    map           5001        -> 5087 ("Buried Secrets" in maplist.mes,
                                         script teleports)
    scripts       1-50        -> 301-350 (script and dialogue files, object,
                                         tile and timed script calls)
    global flags  1-3         -> 50-52 (scripts, dialogue gf); 53 is new
                                         ("ending shown")
    quest         1000        -> 1941 (gamequest.mes, quest logs, the tile
                                         script that gives it; in Arcanum,
                                         1000 is one of the campaign's quests)
    descriptions  30000-30020 -> 31973-31993 (gamedesc.mes)
    keys          2-3         -> 74-75 (gamekey.mes: the library safe, the
                                         cemetery)
    books         1000, 1020  -> 1740, 1760 (gamebook.mes: Habor's will, read
                                         at his desk, and the manuscript)
    note          1000        -> 1930 (gamenote.mes)
    object names  2201 -> 20005, 5401 -> 20006 (the Blade of the Cuisinart,
                  which alone hurts the Old One, and the Pnakotic Manuscript,
                  which turns Shulgar hostile; scripts test both by name)
    item effect   30000       -> 31900 (gameitemeffect.mes: the Ronco
                                         Monster Pop-O-Matic)
    generators    1-3         -> 204-206 (the cemetery's undead)
    townmaps      1-3         -> 182-184 (townmap.mes; the images are stored
                                         as "Buried Secrets <name>")
    slide         2           -> 109 ("You Win!", with its own voice file)

  Left out: scripts 997-999, the shop map, the module's random encounters.

  Way in: the ship captain at the Tarant docks, second list of ports (added by
  Convert-HellgateData.ps1): the temple, landing at the module's start
  (2106,2075). Way out: High Priest Chun (script 15, now 315), when met again,
  tells of the ferry at the landing: 200 coin to the Tarant docks.

  The ending (script 25, now 325) runs when the player takes the manuscript.
  It ended the game; now the quest is completed and the slide shown once
  (flag 53), and the game goes on.
.EXAMPLE
  .\Convert-BuriedSecretsData.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -OutDir D:\ArcanumRemaster\work\modules\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $OwnPatch = 'Arcanum.PATCH5'
)

. (Join-Path $PSScriptRoot 'ModuleLib.ps1')
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path (Join-Path $OutDir 'slide\hg_end.bmp'))) { throw "Run Convert-HellgateData.ps1 into $OutDir first" }

$arc = Get-ArchiveIndex (Get-ArcanumArchives $GameDir $OwnPatch)
$bs = Get-ArchiveIndex (Get-ModuleArchives $GameDir 'BuriedSecrets')
$ops = Get-OpTypes

$mapNum = 5087
$mapName = 'Buried Secrets'
$start = @(2106, 2075)
$fare = 200
$docks = @(5000, 62183, 65730)   # the Tarant docks, where the captain's ships land
$endingFlag = 53
$endSlide = 109
$QUEST_STATE_COMPLETED = 4
$OBJ_TYPE_PC = 15
$SFO_TRIGGERER = 0
$rules = @{
    gflag  = ,@(1, 3, 49)
    quest  = ,@(1000, 1000, 941)
    script = ,@(1, 50, 300)
    map    = ,@(5001, 5001, 86)
    book   = ,@(1000, 1020, 740)
    name   = @(@(2201, 2201, 17804), @(5401, 5401, 14605))
    gen    = ,@(1, 3, 203)
}
$dlgRules = @{ gf = $rules.gflag; qu = $rules.quest; qa = $rules.quest; qb = $rules.quest; pa = $rules.name }
$label = 'Buried Secrets integration (remaster).'

# --- Message files -----------------------------------------------------------

Merge-Mes $bs 'mes\gamedesc.mes' @(,@(30000, 30020, 1973)) $label
Merge-Mes $bs 'mes\gamebook.mes' @(,$rules.book[0]) $label
Merge-Mes $bs 'mes\gamenote.mes' @(,@(1000, 1000, 930)) $label
Merge-Mes $bs 'mes\gamekey.mes' @(,@(2, 3, 72)) $label
Merge-Mes $bs 'mes\gameitemeffect.mes' @(,@(30000, 30000, 1900)) $label
Merge-Mes $bs 'mes\gamequestlog.mes' @(,$rules.quest[0]) $label
Merge-Mes $bs 'mes\gamequestlogdumb.mes' @(,$rules.quest[0]) $label
Merge-Mes $bs 'rules\gamequest.mes' @(,$rules.quest[0]) $label
# Town map names are also their image folders (packed with the prefix).
$townmaps = foreach ($e in Get-MesEntries (Read-Text $bs 'rules\townmap.mes')) {
    if ($e.Num -ge 1 -and $e.Num -le 3) { "{$($e.Num + 181)}{Buried Secrets $($e.Text)}" }
}
Merge-Mes $bs 'rules\townmap.mes' @() $label $townmaps
Merge-Mes $bs 'rules\maplist.mes' @() $label @("{$mapNum}{$mapName, $($start[0]), $($start[1]), WorldMap: 0}")
Merge-Mes $bs 'rules\slide.mes' @() "REMASTER: Buried Secrets ending (script 325)." @("{$endSlide}{bs_youwin.bmp bs_youwin.mp3}")
Write-Out 'slide\bs_youwin.bmp' (Repair-SlidePalette (Read-Bytes $bs 'slide\theend.bmp'))
Write-Out 'sound\speech\slide\bs_youwin.mp3' (Read-Bytes $bs 'sound\speech\slide\youwin.mp3')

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
    $k = @($bs.Keys | Where-Object { $_ -like ('{0}\{1:D5}*.{0}' -f $kind, $num) })
    if ($k.Count -ne 1) { throw "No single $kind file $num" }
    return Get-NewName $k[0]
}

$changed = 0
$n = 0
foreach ($k in ($bs.Keys | Where-Object { Test-ModuleFile $_ 'scr' } | Sort-Object)) {
    $b = Read-Bytes $bs $k
    $changed += Update-ScriptNumbers $b $rules $ops
    Write-Out (Get-NewName $k) $b
    $n++
}
"scr: $n scripts, $changed values changed"

$changed = 0
$n = 0
foreach ($k in ($bs.Keys | Where-Object { Test-ModuleFile $_ 'dlg' } | Sort-Object)) {
    $text = Update-DialogCodes (Read-Text $bs $k) $dlgRules
    $changed += $script:dlgChanged
    Write-Out (Get-NewName $k) $text
    $n++
}
"dlg: $n dialogues, $changed codes changed"

# --- Ending ------------------------------------------------------------------
# Script 25 (now 325), on the manuscript, runs when an item enters someone's
# inventory: line 0 gets the triggerer's type, line 1 ended the game for a PC.
# Now line 1 goes on at 3 for a PC; the item is taken in every case.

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
$endName = Find-NewName 'scr' 25
$endScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $endName))
$isPc = Get-ScriptLine $endScr 1
if ([BitConverter]::ToInt32($endScr, 52) -ne 2 -or [BitConverter]::ToInt32($isPc, 0) -ne $ops['SCT_EQ'] -or
    [BitConverter]::ToInt32($isPc, 16) -ne $OBJ_TYPE_PC -or [BitConverter]::ToInt32($isPc, 44) -ne $SAT_END_GAME_AND_PLAY_SLIDES) { throw "Script 25 is not the manuscript's end-game script" }
[Array]::Copy((New-ActionLine $ops['SAT_GOTO'] @(3)), 44, $isPc, 44, 44)
[Array]::Copy($runDefault, 44, $isPc, 88, 44)
$lines = @(
    (Get-ScriptLine $endScr 0),                                             # 0 type of the triggerer
    $isPc,                                                                  # 1 a PC: go on at 3
    $runDefault,                                                            # 2
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($endingFlag) $runDefault),        # 3
    (New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] @($endingFlag)),            # 4
    (New-ActionLine $ops['SAT_SET_PC_QUEST_STATE'] @(@($SFO_TRIGGERER, 0), ($rules.quest[0][0] + $rules.quest[0][2]), $QUEST_STATE_COMPLETED)), # 5
    (New-ActionLine $SAT_QUEUE_SLIDE @($endSlide)),                         # 6
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES),                             # 7
    $runDefault)                                                            # 8
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)
Write-Out $endName (Add-ScriptLines $header $lines)
"${endName}: quest completed and the slide once, then the game goes on"

# --- Way in: the ship captain at the Tarant docks ----------------------------
# Second list of ports (line 900, from Convert-HellgateData.ps1): Worthington
# 901-902, back 903-904, exit 905. The temple goes in at 903.

$capScrName = 'scr\01749ship_captain.scr'
$capDlgName = 'dlg\01749ship_captain.dlg'
$capScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $capScrName))
$cap = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $capDlgName), $enc))
if ($cap[901][0] -ne 'Worthington. Here is the money.' -or $cap[903][4] -ne '29' -or $cap[905][0] -ne 'E:' -or $cap.ContainsKey(906)) { throw "Captain dialogue is not as Convert-HellgateData.ps1 writes it" }
$vtVoyageLine = [int]($cap[30][4].TrimStart('-'))
$voyage = Get-ScriptLine $capScr $vtVoyageLine
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT) { throw "Captain script line $vtVoyageLine is not the Vormantown voyage" }
$homeVoyage = [byte[]]$voyage.Clone()
$bsVoyageLine = [BitConverter]::ToInt32($capScr, 52)
Set-ActionValue $voyage 4 $mapNum
Set-ActionValue $voyage 5 $start[0]
Set-ActionValue $voyage 6 $start[1]
Write-Out $capScrName (Add-ScriptLines $capScr @($voyage, $skip))

$cap = Move-DialogLines $cap 903 2
$npc = "Farther up the coast there's Worthington, a new settlement in the hills above a little cove. I hear there's been trouble up there of late; nobody's come down in weeks. And down the river there's an old temple where pilgrims go, with a cemetery the priests keep locked. I can take ye to either for $fare coin."
$cap[900] = @($npc, $npc, '', '', '', '')
Add-DialogLine $cap 903 "The temple. Here is the money." "" "5" "`$`$ $fare" "-$bsVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 904 "Me pay! Temple!" "" "-4" "`$`$ $fare" "-$bsVoyageLine" "`$`$ -$fare"
Write-Out $capDlgName (Format-Dialog $cap)
"${capDlgName}: the temple at script line $bsVoyageLine"

# --- Way out: High Priest Chun -----------------------------------------------
# His greeting when met again (line 100: talk, exit) gets "back to Tarant"
# before the exit; line 300 is the answer, script line 2 the voyage.

Set-ActionValue $homeVoyage 4 $docks[0]
Set-ActionValue $homeVoyage 5 $docks[1]
Set-ActionValue $homeVoyage 6 $docks[2]
$sName = Find-NewName 'scr' 15
$dName = Find-NewName 'dlg' 15
$s = [IO.File]::ReadAllBytes((Join-Path $OutDir $sName))
if ([BitConverter]::ToInt32($s, 52) -ne 2 -or [BitConverter]::ToInt32($s, 64 + 44) -ne $SAT_DIALOG) { throw "$sName is not Chun's dialogue script" }
Write-Out $sName (Add-ScriptLines $s @($homeVoyage, $skip))
$d = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $dName), $enc))
if ($d[102][0] -ne 'E:' -or $d.ContainsKey(103) -or $d.ContainsKey(300)) { throw "$dName greeting is not as expected" }
$d.Remove(102)
Add-DialogLine $d 102 "I must get back to Tarant. How do pilgrims travel from here?" "" "5" "" "300" ""
Add-DialogLine $d 103 "Me wan' go Tuh-rant." "" "-4" "" "300" ""
Add-DialogLine $d 104 "E:" "" "1" "" "0" ""
$npc = "The ferry at the landing below the temple takes pilgrims down the river to Tarant. The ferryman asks $fare coin; he says the river is not what it was."
Add-DialogLine $d 300 $npc $npc "" "" "" ""
Add-DialogLine $d 301 "Then I'll take the ferry. [Leave for Tarant, $fare coin]" "" "5" "`$`$ $fare" "-2" "`$`$ -$fare"
Add-DialogLine $d 302 "Me go boat! [Go Tuh-rant, $fare coin]" "" "-4" "`$`$ $fare" "-2" "`$`$ -$fare"
Add-DialogLine $d 303 "Not yet. There is something else." "" "5" "" "110" ""
Add-DialogLine $d 304 "Not now." "" "-4" "" "110" ""
Write-Out $dName (Format-Dialog $d)
"${dName}: way back to Tarant"
