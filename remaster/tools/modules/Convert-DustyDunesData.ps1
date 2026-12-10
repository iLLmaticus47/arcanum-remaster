<#
.SYNOPSIS
  Converts the Dusty Dunes module's scripts, dialogues and message files for
  use inside the Arcanum campaign.
.DESCRIPTION
  Part of the module integration mod (see REMASTER.md). Run it after
  remaster\tools\vormantown\Convert-VormantownData.ps1, into the same output
  folder: it adds its entries to the files that script wrote (one patch
  archive holds both modules). The map itself (objects and sectors) is
  converted by the game, with the same numbers:
    arcanum-ce.exe -window -nosound -debuglog
        -vtconvert:dusty dunes:dustydunes:<this folder>\dustydunes.remap
        -mod:Dusty Dunes

  Renumbering (Dusty Dunes -> Arcanum, after Vormantown's):
    map           5001        -> 5082  (maplist.mes, script teleports)
    scripts       1-49        -> 101-149 (script and dialogue files, object,
                                         tile and timed script calls)
    global flags  1-11        -> 21-31 (scripts, dialogue gf); 32 is new
                                         ("ending shown")
    quests        1001-1004   -> 1911-1914 (gamequest.mes, quest logs,
                                         dialogue qu/qa/qb, script quest checks)
    descriptions  30000-30044 -> 31840-31884, 31170-31171 -> 31885-31886
                                         (gamedesc.mes; 31170/31171 are
                                         Arcanum numbers Dusty Dunes reused)
    note          1010        -> 1910  (gamenote.mes, Franklin Payne's receipt)
    blessing      51 (the script's 510) -> 68 (gamebless.mes 680-682), its effect is a new
                                         module effect 1 (gameeffect.mes)
    townmaps      1-3         -> 156-158 (townmap.mes)
    AI packet     101         kept, added to gameai.mes (Arcanum has only 100)
    slide         103 (new)   Dusty Dunes' credits, shown by its ending

  Quest 1000 is the module template's placeholder and is left out, as are
  scripts 997-999 (multiplayer end slides, death, credits) and 1000 (an
  unused copy of script 1), and the unused maps map1 and shopmap.

  Way in: the ship captain's "far ports" branch (added for Vormantown) also
  sails to Dusty Dunes, landing at the module's start (21,19). Way out:
  Willard, the wizard at the swamp road (script 102), teleports the player to
  the Tarant docks for a fee. The ending (script 135, called 3 seconds after
  the last quest) shows the credits slide once and the game goes on.
.EXAMPLE
  .\Convert-DustyDunesData.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum -OutDir D:\ArcanumRemaster\work\modules\out
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $OwnPatch = 'Arcanum.PATCH5'
)

. (Join-Path $PSScriptRoot 'ModuleLib.ps1')
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (-not (Test-Path (Join-Path $OutDir 'dlg\01749ship_captain.dlg'))) { throw "Run Convert-VormantownData.ps1 into $OutDir first" }

$arc = Get-ArchiveIndex (Get-ArcanumArchives $GameDir $OwnPatch)
$dd = Get-ArchiveIndex (Get-ModuleArchives $GameDir 'Dusty Dunes')
$ops = Get-OpTypes

$map = 5082
$start = @(21, 19)
$fare = 200
$endingFlag = 32
$slide = 103
$rules = @{
    gflag  = ,@(1, 11, 20)
    quest  = ,@(1001, 1004, 910)
    script = ,@(1, 49, 100)
    map    = ,@(5001, 5001, ($map - 5001))
    # The script adds blessing 510, the message number of the module's blessing:
    # blessing ids are message numbers / 10 (bless.c), so it meant 51. As 510 it
    # found no blessing and gave effect 0, in Arcanum "st +6, be -6, in -6...".
    # It becomes Arcanum's first free blessing, 68 (messages 680-682).
    bless  = ,@(510, 510, -442)
}
$dlgRules = @{ gf = $rules.gflag; qu = $rules.quest; qa = $rules.quest; qb = $rules.quest }
$label = 'Dusty Dunes integration (remaster).'

# --- Message files -----------------------------------------------------------

Merge-Mes $dd 'mes\gamedesc.mes' @(@(30000, 30044, 1840), @(31170, 31171, 715)) $label
Merge-Mes $dd 'mes\gamenote.mes' @(,@(1010, 1010, 900)) $label
Merge-Mes $dd 'mes\gamequestlog.mes' @(,$rules.quest[0]) $label
Merge-Mes $dd 'mes\gamequestlogdumb.mes' @(,$rules.quest[0]) $label
Merge-Mes $dd 'rules\gamequest.mes' @(,$rules.quest[0]) $label
Merge-Mes $dd 'rules\townmap.mes' @(,@(1, 3, 155)) $label
Merge-Mes $dd 'rules\gameai.mes' @(,@(101, 101, 0)) $label
# The blessing: name, effect number, message (the module's own name for it
# was just "Blessing").
Merge-Mes $dd 'mes\gamebless.mes' @() $label @('{680}{Blessing of the Swamp Spirit}', '{681}{1}', '{682}{You received the blessing of the Swamp Spirit.}')
Merge-Mes $dd 'rules\gameeffect.mes' @() $label @('{1}{cn +1}	// Dusty Dunes: blessing of the Swamp Spirit')
Merge-Mes $dd 'rules\maplist.mes' @() $label @("{$map}{Dusty Dunes, $($start[0]), $($start[1]), WorldMap: 0}")
Merge-Mes $dd 'rules\slide.mes' @() "REMASTER: Dusty Dunes ending (script 135)." @("{$slide}{dd_credits.bmp 10second.mp3}")
# The module's credits.bmp has a 255-colour palette (biClrUsed 255), which
# the game's BMP loader does not show; it gets the full 256 entries.
$bmp = Read-Bytes $dd 'slide\credits.bmp'
$used = [BitConverter]::ToInt32($bmp, 46)
if ([BitConverter]::ToInt16($bmp, 28) -eq 8 -and $used -gt 0 -and $used -lt 256) {
    $palEnd = 14 + [BitConverter]::ToInt32($bmp, 14) + 4 * $used
    $pad = 4 * (256 - $used)
    $fixed = New-Object byte[] ($bmp.Length + $pad)
    [Array]::Copy($bmp, 0, $fixed, 0, $palEnd)
    [Array]::Copy($bmp, $palEnd, $fixed, $palEnd + $pad, $bmp.Length - $palEnd)
    [BitConverter]::GetBytes([int]$fixed.Length).CopyTo($fixed, 2)
    [BitConverter]::GetBytes([int]([BitConverter]::ToInt32($bmp, 10) + $pad)).CopyTo($fixed, 10)
    [BitConverter]::GetBytes([int]0).CopyTo($fixed, 46)
    $bmp = $fixed
}
Write-Out 'slide\dd_credits.bmp' $bmp

# --- Scripts and dialogues ---------------------------------------------------

function Get-NewName([string] $k) {
    $num = [int]$k.Substring(4, 5)
    return $k.Substring(0, 4) + ('{0:D5}' -f ($num + $rules.script[0][2])) + $k.Substring(9)
}

$changed = 0
$n = 0
foreach ($k in ($dd.Keys | Where-Object { $_ -match '^scr\\000([0-4]\d).*\.scr$' } | Sort-Object)) {
    if ([int]$k.Substring(4, 5) -eq 0) { continue }
    $b = Read-Bytes $dd $k
    $changed += Update-ScriptNumbers $b $rules $ops
    Write-Out (Get-NewName $k) $b
    $n++
}
"scr: $n scripts, $changed values changed"

$changed = 0
$n = 0
foreach ($k in ($dd.Keys | Where-Object { $_ -match '^dlg\\000([0-4]\d).*\.dlg$' } | Sort-Object)) {
    $text = Update-DialogCodes (Read-Text $dd $k) $dlgRules
    $changed += $script:dlgChanged
    Write-Out (Get-NewName $k) $text
    $n++
}
"dlg: $n dialogues, $changed codes changed"

# Franklin Payne (dialogue 3, now 103), taking the supplies, sets quest 1000,
# the template's placeholder, to "achieved": meant was 1001, "Deliver supplies
# to Franklin Payne". In the campaign 1000 is one of Arcanum's own quests.
$payneName = (Get-ChildItem (Join-Path $OutDir 'dlg') -Filter '00103*.dlg').FullName.Substring($OutDir.Length + 1)
$payne = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $payneName), $enc))
if ($payne[30][5] -ne 'qu 1000 3, gf24 1, in -5250, in 5700') { throw "$payneName line 30 is not as expected" }
$payne[30][5] = 'qu 1911 3, gf24 1, in -5250, in 5700'
Write-Out $payneName (Format-Dialog $payne)
"${payneName}: line 30 sets quest 1911 (was the placeholder quest 1000)"

# --- Ending ------------------------------------------------------------------
# Script 35 (now 135) ended the multiplayer game with "The End". In the
# campaign it shows the module's credits once (flag 32) and the game goes on.

$endName = Get-NewName 'scr\00035_endgame.scr'
$endScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $endName))
if ([BitConverter]::ToInt32($endScr, 64 + 44) -ne $ops['SAT_END_GAME_AND_PLAY_SLIDES']) { throw "Script 35 is not the end-game script" }
$header = New-Object byte[] 64
[Array]::Copy($endScr, $header, 64)
[BitConverter]::GetBytes([int]0).CopyTo($header, 52)
# IF global flag 32 THEN return
$once = New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT
[BitConverter]::GetBytes([int]$ops['SCT_GLOBAL_FLAG']).CopyTo($once, 0)
$once[4] = $SVT_NUMBER
[BitConverter]::GetBytes([int]$endingFlag).CopyTo($once, 12)
$lines = @($once,
    (New-ActionLine $ops['SAT_SET_GLOBAL_FLAG'] @($endingFlag)),
    (New-ActionLine $SAT_QUEUE_SLIDE @($slide)),
    (New-ActionLine $SAT_REMASTER_PLAY_SLIDES @(0)),
    (New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT))
Write-Out $endName (Add-ScriptLines $header $lines)
"${endName}: credits slide $slide once, the game goes on"

# --- Way in: the ship captain ------------------------------------------------
# Vormantown's converter gave the captain a "far ports" branch: options 27/28
# lead (through a check that he stands at the Tarant docks) to line 29, the
# fare, with options 30-33; line 34 (with 35/36) is the answer elsewhere.
# Lines from 34 on move up by 10, so the fare can offer both towns.

$capScrName = 'scr\01749ship_captain.scr'
$capDlgName = 'dlg\01749ship_captain.dlg'
$capScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $capScrName))
$cap = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $capDlgName), $enc))
if ($cap[29][0] -notlike 'Vormantown... Aye*' -or $cap[33][0] -ne 'E:' -or $cap[34][0] -notlike 'Vormantown? Aye*') { throw "Captain dialogue is not as Convert-VormantownData.ps1 writes it" }
$vtVoyageLine = [int]($cap[30][4].TrimStart('-'))
$moved = Move-ScriptDialogLines $capScr 34 10
$cap = Move-DialogLines $cap 34 10

$ddVoyageLine = [BitConverter]::ToInt32($capScr, 52)
$voyage = Get-ScriptLine $capScr $vtVoyageLine
if ([BitConverter]::ToInt32($voyage, 44) -ne $SAT_FADE_AND_TELEPORT) { throw "Captain script line $vtVoyageLine is not the Vormantown voyage" }
Set-ActionValue $voyage 4 $map
Set-ActionValue $voyage 5 $start[0]
Set-ActionValue $voyage 6 $start[1]
$capScr = Add-ScriptLines $capScr @($voyage, (New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT))
Write-Out $capScrName $capScr

$cap[27][0] = "I have heard of towns past the edge of the charts, Vormantown and Dusty Dunes. Can you take me to one of them?"
$cap[28][0] = "Me hear of far towns. You take me dere?"
$npc = "Aye, I put in at both now and again. Vormantown is a rough little port on the far shore, full of dwarves, elves and folk who'd rather not be found. Dusty Dunes is a dry little town on the edge of the wilderness; I can set ye ashore on the coast below it. Either way it'll cost ye $fare coin for the lot of ye."
$cap[29] = @($npc, $npc, '', '', '', '')
foreach ($i in 30..33) { $cap.Remove($i) }
Add-DialogLine $cap 30 "Vormantown. Here is the money." "" "5" "`$`$ $fare" "-$vtVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 31 "Me pay! Vor-man town!" "" "-4" "`$`$ $fare" "-$vtVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 32 "Dusty Dunes. Here is the money." "" "5" "`$`$ $fare" "-$ddVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 33 "Me pay! Dusty town!" "" "-4" "`$`$ $fare" "-$ddVoyageLine" "`$`$ -$fare"
Add-DialogLine $cap 34 "I would like to go somewhere else." "" "5" "" "47" ""
Add-DialogLine $cap 35 "E:" "" "1" "" "0" ""
$npc = "Aye, I know of those towns, but I don't sail there from this port. Ships for those parts leave from the Tarant docks."
$cap[44] = @($npc, $npc, '', '', '', '')
if ($cap[47][0] -ne 'Where would ye like to go?') { throw "Captain dialogue line 37 did not move to 47" }
Write-Out $capDlgName (Format-Dialog $cap)
"${capDlgName}: $moved script dialog lines moved, voyage to Dusty Dunes at script line $ddVoyageLine"

# --- Way out: Willard ----------------------------------------------------------
# Willard (script and dialogue 2, now 102) guards the road to the swamp and
# teleports the player there (script line 2). His greeting's options are
# lines 2-5; line 6 (with its option 7) moves to 16 to make room.

$wizScrName = Get-NewName 'scr\00002_wizard.scr'
$wizDlgName = (Get-ChildItem (Join-Path $OutDir 'dlg') -Filter '00102*.dlg').FullName.Substring($OutDir.Length + 1)
$wizScr = [IO.File]::ReadAllBytes((Join-Path $OutDir $wizScrName))
$wiz = Read-Dialog ([IO.File]::ReadAllText((Join-Path $OutDir $wizDlgName), $enc))
if ($wiz[6][0] -ne 'Oh I see. Go on ahead.' -or $wiz.Count -ne 7) { throw "Willard's dialogue is not as expected" }
$tele = Get-ScriptLine $wizScr 2
if ([BitConverter]::ToInt32($tele, 44) -ne $SAT_TELEPORT) { throw "Willard's script line 2 is not his teleport" }
Set-ActionValue $tele 1 5000
Set-ActionValue $tele 2 62183   # the Tarant docks, where the captain's ships land
Set-ActionValue $tele 3 65730
$backLine = [BitConverter]::ToInt32($wizScr, 52)
$moved = Move-ScriptDialogLines $wizScr 6 10
$wizScr = Add-ScriptLines $wizScr @($tele, (New-ActionLine $SAT_RETURN_AND_SKIP_DEFAULT))
Write-Out $wizScrName $wizScr

$wiz = Move-DialogLines $wiz 6 10
Add-DialogLine $wiz 6 "Could you teleport me to Tarant?" "" "5" "" "8" ""
Add-DialogLine $wiz 7 "You zap me to Tuh-rant?" "" "-4" "" "8" ""
$npc = "Tarant? A long way, but distance means little to a good spell. The components are not cheap, though: $fare coins, and you'll be standing on the Tarant docks."
Add-DialogLine $wiz 8 $npc $npc "" "" "" ""
Add-DialogLine $wiz 9 "Here is the money." "" "5" "`$`$ $fare" "-$backLine" "`$`$ -$fare"
Add-DialogLine $wiz 10 "Me pay! Zap me!" "" "-4" "`$`$ $fare" "-$backLine" "`$`$ -$fare"
Add-DialogLine $wiz 11 "Not now." "" "5" "" "1" ""
Add-DialogLine $wiz 12 "No zap." "" "-4" "" "1" ""
Write-Out $wizDlgName (Format-Dialog $wiz)
"${wizDlgName}: way back to Tarant at script line $backLine"
