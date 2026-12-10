<#
.SYNOPSIS
  Converts the Hellgate module's scripts, dialogues and message files for use
  inside the Arcanum campaign.
.DESCRIPTION
  Part of the module integration mod (see REMASTER.md). Run it after
  Convert-TimeData.ps1, into the same output folder: it adds its entries to
  the files the converters before it wrote. The map (objects and sectors) is
  converted by the game, with the same numbers:
    arcanum-ce.exe -window -nosound -debuglog
        -vtconvert:main:hellgate:<this folder>\hellgate.remap -mod:Hellgate

  Renumbering (Hellgate -> Arcanum, after Time's):
    map           5001        -> 5086 ("Hellgate" in maplist.mes, script
                                         teleports)
    scripts       1-100       -> 201-300 (script and dialogue files, object,
                                         tile and timed script calls)
    global flags  1-4         -> 45-48 (scripts, dialogue gf); 49 is new
                                         ("ending shown")
    quests        1001-1002   -> 1931-1932 (gamequest.mes, quest logs,
                                         dialogue qu/qa/qb, script quest checks)
    descriptions  30000-30049 -> 31923-31972 (gamedesc.mes; the module's
                                         other descriptions are Arcanum's own,
                                         with the same text)
    keys          1-3         -> 71-73 (gamekey.mes: the module has no names
                                         for them, so they get some)
    townmaps      1-6         -> 176-181 (townmap.mes; the images are stored
                                         as "Hellgate <name>")
    generator     1           -> 203 (the demons the portal brings)
    light schemes 3-4         -> 13-14 ("Hellgate BrighterInt", "Hellgate
                                         BrightCave": Arcanum's 3 and 4 are
                                         other schemes)
    slide         2           -> 108 (Worthington saved)

  Left out: quest 1000 and the other entries of the module template, scripts
  997-999 (end slides, death, credits), the shop map, the module's random
  encounters.

  Way in: the ship captain at the Tarant docks has a second list of ports
  ("Do you sail anywhere farther?"), with Worthington; the player lands at
  the module's start (80,70), the camp where Serene waits.
  Way out: Herb the herbalist and the meditating mage next door (scripts 12
  and 13, now 212 and 213) tell of the fishing boats in the cove below the
  valley: 200 coin to the Tarant docks.

  The ending (script 50, now 250, called when the portal is closed and the
  one responsible is dead) showed the slide and ended the game. Now it shows
  the slide once (flag 49) and the game goes on.
.EXAMPLE
  .\Convert-HellgateData.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -OutDir D:\ArcanumRemaster\work\modules\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $OwnPatch = 'Arcanum.PATCH5'
)

. (Join-Path $PSScriptRoot 'ModuleLib.ps1')
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path (Join-Path $OutDir 'slide\tm_end2.bmp'))) { throw "Run Convert-TimeData.ps1 into $OutDir first" }

$arc = Get-ArchiveIndex (Get-ArcanumArchives $GameDir $OwnPatch)
$hg = Get-ArchiveIndex (Get-ModuleArchives $GameDir 'Hellgate')
$ops = Get-OpTypes

$mapNum = 5086
$mapName = 'Hellgate'
$start = @(80, 70)
$fare = 200
$docks = @(5000, 62183, 65730)   # the Tarant docks, where the captain's ships land
$endingFlag = 49
$endSlide = 108
$rules = @{
    gflag  = ,@(1, 4, 44)
    quest  = ,@(1001, 1002, 930)
    script = ,@(1, 100, 200)
    map    = ,@(5001, 5001, 85)
    gen    = ,@(1, 1, 202)
}
$dlgRules = @{ gf = $rules.gflag; qu = $rules.quest; qa = $rules.quest; qb = $rules.quest }
$label = 'Hellgate integration (remaster).'

# --- Message files -----------------------------------------------------------

Merge-Mes $hg 'mes\gamedesc.mes' @(,@(30000, 30049, 1923)) $label
Merge-Mes $hg 'mes\gamequestlog.mes' @(,$rules.quest[0]) $label
Merge-Mes $hg 'mes\gamequestlogdumb.mes' @(,$rules.quest[0]) $label
Merge-Mes $hg 'rules\gamequest.mes' @(,$rules.quest[0]) $label
Merge-Mes $hg 'mes\gamekey.mes' @() $label @('{71}{Key to the House in Worthington}', '{72}{Key to the Basement in Worthington}', '{73}{Key to the Chests in Worthington}')
# Town map names are also their image folders (packed with the "Hellgate " prefix).
$townmaps = foreach ($e in Get-MesEntries (Read-Text $hg 'rules\townmap.mes')) {
    if ($e.Num -ge 1 -and $e.Num -le 6) { "{$($e.Num + 175)}{Hellgate $($e.Text)}" }
}
Merge-Mes $hg 'rules\townmap.mes' @() $label $townmaps
Merge-Mes $hg 'rules\lighting schemes.mes' @() $label @('{13}{Hellgate BrighterInt}', '{14}{Hellgate BrightCave}')
Write-Out 'rules\Hellgate BrighterInt.mes' (Read-Bytes $hg 'rules\lighting brighterint.mes')
Write-Out 'rules\Hellgate BrightCave.mes' (Read-Bytes $hg 'rules\lighting brightcave.mes')
Merge-Mes $hg 'rules\maplist.mes' @() $label @("{$mapNum}{$mapName, $($start[0]), $($start[1]), WorldMap: 0}")
Merge-Mes $hg 'rules\slide.mes' @() "REMASTER: Hellgate ending (script 250)." @("{$endSlide}{hg_end.bmp 10second.mp3}")
Write-Out 'slide\hg_end.bmp' (Repair-SlidePalette (Read-Bytes $hg 'slide\slide1.bmp'))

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

$changed = 0
$n = 0
foreach ($k in ($hg.Keys | Where-Object { Test-ModuleFile $_ 'scr' } | Sort-Object)) {
    $b = Read-Bytes $hg $k
    $changed += Update-ScriptNumbers $b $rules $ops
    Write-Out (Get-NewName $k) $b
    $n++
}
"scr: $n scripts, $changed values changed"

$changed = 0
$n = 0
foreach ($k in ($hg.Keys | Where-Object { Test-ModuleFile $_ 'dlg' } | Sort-Object)) {
    $text = Update-DialogCodes (Read-Text $hg $k) $dlgRules
    $changed += $script:dlgChanged
    Write-Out (Get-NewName $k) $text
    $n++
}
"dlg: $n dialogues, $changed codes changed"

# --- Ending ------------------------------------------------------------------
# Script 50 (now 250): END_GAME_AND_PLAY_SLIDES, then script 997 queued slide 2.
# Callers: Serene's "wonderful news" (dialogue line 131/132 through his script
# line 2), the portal (script 9) and Wadsworth's death (script 16), each once
# the portal is closed and the monk or Wadsworth is dead. They enter at line 0.

function New-IfLine([int] $cond, [object[]] $condValues, [byte[]] $then) {
    $line = [byte[]]$then.Clone()
    [BitConverter]::GetBytes($cond).CopyTo($line, 0)
    for ($j = 0; $j -lt $condValues.Count; $j++) {
        $line[4 + $j] = $SVT_NUMBER
        [BitConverter]::GetBytes([int]$condValues[$j]).CopyTo($line, 12 + 4 * $j)
    }
    return ,$line
}
$skip = New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT
$endName = Get-NewName 'scr\00050_end.scr'
$endScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $endName))
if ([BitConverter]::ToInt32($endScr, 52) -ne 2 -or [BitConverter]::ToInt32($endScr, 64 + 44) -ne $SAT_END_GAME_AND_PLAY_SLIDES) { throw "Script 50 is not the end-game script" }
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)
$lines = @(
    (New-IfLine $ops['SCT_GLOBAL_FLAG'] @($endingFlag) $skip),              # 0
    (New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] @($endingFlag)),            # 1
    (New-ActionLine $SAT_QUEUE_SLIDE @($endSlide)),                         # 2
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES),                             # 3
    $skip)                                                                  # 4
Write-Out $endName (Add-ScriptLines $header $lines)
"${endName}: the ending slide once, then the game goes on"

# --- Way in: the ship captain at the Tarant docks ----------------------------
# After Time's converter, the fare line 29 has five options for each kind of
# player (three towns, "somewhere else", the exit). Options 36-39 become
# "farther ports" (to line 900, the second list) and "somewhere else"; the
# second list has room for two more towns.

$capScrName = 'scr\01749ship_captain.scr'
$capDlgName = 'dlg\01749ship_captain.dlg'
$capScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $capScrName))
$cap = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $capDlgName), $enc))
if ($cap[34][0] -ne 'The town by the ruins. Here is the money.' -or $cap[36][4] -ne '47' -or $cap[37][0] -ne 'E:' -or $cap.ContainsKey(38) -or $cap.ContainsKey(900)) { throw "Captain dialogue is not as Convert-TimeData.ps1 writes it" }
$vtVoyageLine = [int]($cap[30][4].TrimStart('-'))
$voyage = Get-ScriptLine $capScr $vtVoyageLine
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT) { throw "Captain script line $vtVoyageLine is not the Vormantown voyage" }
$homeVoyage = [byte[]]$voyage.Clone()
$hgVoyageLine = [BitConverter]::ToInt32($capScr, 52)
Set-ActionValue $voyage 4 $mapNum
Set-ActionValue $voyage 5 $start[0]
Set-ActionValue $voyage 6 $start[1]
Write-Out $capScrName (Add-ScriptLines $capScr @($voyage, $skip))

foreach ($i in 36, 37) { $cap.Remove($i) }
Add-DialogLine $cap 36 "Do you sail anywhere farther?" "" "5" "" "900" ""
Add-DialogLine $cap 37 "You go more far places?" "" "-4" "" "900" ""
Add-DialogLine $cap 38 "I would like to go somewhere else." "" "5" "" "47" ""
Add-DialogLine $cap 39 "E:" "" "-4" "" "0" ""
$npc = "Farther up the coast there's Worthington, a new settlement in the hills above a little cove. I hear there's been trouble up there of late; nobody's come down in weeks. I can put ye ashore in the cove for $fare coin, if ye've a mind to see for yerself."
Add-DialogLine $cap 900 $npc $npc "" "" "" ""
Add-DialogLine $cap 901 "Worthington. Here is the money." "" "5" "`$`$ $fare" "-$hgVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 902 "Me pay! Worth-ing town!" "" "-4" "`$`$ $fare" "-$hgVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 903 "Let us talk of the nearer ports again." "" "5" "" "29" ""
Add-DialogLine $cap 904 "Me wan' hear 'bout udder towns." "" "-4" "" "29" ""
Add-DialogLine $cap 905 "E:" "" "1" "" "0" ""
Write-Out $capDlgName (Format-Dialog $cap)
"${capDlgName}: second list of ports, Worthington at script line $hgVoyageLine"

# --- Way out: Herb and the mage ----------------------------------------------
# Their greeting (line 1: barter, "what happened", exit) gets "how do I get
# back to Tarant" before the exit; line 30 is the answer, and their script
# line 2 the voyage.

Set-ActionValue $homeVoyage 4 $docks[0]
Set-ActionValue $homeVoyage 5 $docks[1]
Set-ActionValue $homeVoyage 6 $docks[2]
$wayOut = @{
    12 = "There's a cove below the valley, at the end of the old trail. The fishermen there take folk down the coast to Tarant, for $fare coin or so. I'd go with you myself, but someone has to look after the town."
    13 = "[She opens her eyes.] The trail past the camp leads down to a cove. Fishing boats put in there, and they will carry you to Tarant for $fare coin. Mind the demons on the way."
}
foreach ($num in $wayOut.Keys) {
    $sName = ($hg.Keys | Where-Object { $_ -like ('scr\{0:D5}*' -f $num) } | ForEach-Object { Get-NewName $_ })
    $dName = ($hg.Keys | Where-Object { $_ -like ('dlg\{0:D5}*' -f $num) } | ForEach-Object { Get-NewName $_ })
    $s = [IO.File]::ReadAllBytes((Join-Path $OutDir $sName))
    if ([BitConverter]::ToInt32($s, 52) -ne 2 -or [BitConverter]::ToInt32($s, 64 + 44) -ne $SAT_DIALOG) { throw "$sName is not a two-line dialogue script" }
    Write-Out $sName (Add-ScriptLines $s @($homeVoyage, $skip))
    $d = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $dName), $enc))
    if ($d[5][0] -ne 'E:' -or $d.ContainsKey(6) -or $d.ContainsKey(30)) { throw "$dName greeting is not as expected" }
    $d.Remove(5)
    Add-DialogLine $d 5 "I need to get back to Tarant. Is there a way out of this valley?" "" "5" "" "30" ""
    Add-DialogLine $d 6 "Me wan' go Tuh-rant. How me get out?" "" "-4" "" "30" ""
    Add-DialogLine $d 7 "E:" "" "1" "" "0" ""
    Add-DialogLine $d 30 $wayOut[$num] $wayOut[$num] "" "" "" ""
    Add-DialogLine $d 31 "Then I'll take a boat to Tarant. [Leave for Tarant, $fare coin]" "" "5" "`$`$ $fare" "-2" "`$`$ -$fare"
    Add-DialogLine $d 32 "Me go boat! [Go Tuh-rant, $fare coin]" "" "-4" "`$`$ $fare" "-2" "`$`$ -$fare"
    Add-DialogLine $d 33 "Not yet. There is something else." "" "5" "" "1" ""
    Add-DialogLine $d 34 "Not now." "" "-4" "" "1" ""
    Write-Out $dName (Format-Dialog $d)
    "${dName}: way back to Tarant"
}
