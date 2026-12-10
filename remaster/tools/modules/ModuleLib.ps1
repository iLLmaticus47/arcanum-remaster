<#
  Shared helpers for the module integration tools (dot-source this file).

  Part of the module integration mod (see REMASTER.md): the converted
  scripts, dialogues and message files of all integrated modules go into one
  patch archive (Arcanum.PATCH5), so every converter adds its entries to the
  files the previous one wrote. The "base" copy of a file is therefore the
  converter output folder's copy when there is one, else Arcanum's own copy
  from the game archives, never the installed mod archive.
#>

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
if (-not ("ArcanumHd" -as [type])) {
    $hdSrc = Get-Content (Join-Path $PSScriptRoot "..\Build-HdInterface.ps1") -Raw
    $cs = [regex]::Match($hdSrc, "(?s)-TypeDefinition @'\r?\n(.*?)\r?\n'@").Groups[1].Value
    Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition $cs
}

$script:enc = [Text.Encoding]::GetEncoding(1252)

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

# Arcanum's archives in load order, without the mod's own patch archive.
function Get-ArcanumArchives([string] $gameDir, [string] $ownPatch = 'Arcanum.PATCH5') {
    $moduleDir = Join-Path $gameDir "modules"
    $list = @(Get-ChildItem $gameDir -Filter *.dat | Sort-Object Name | ForEach-Object FullName)
    $list += @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match '^Arcanum\.(dat|PATCH\d+)$' -and $_.Name -ne $ownPatch } | Sort-Object Name | ForEach-Object FullName)
    return $list
}

function Get-ModuleArchives([string] $gameDir, [string] $module) {
    $moduleDir = Join-Path $gameDir "modules"
    $list = @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match ('^' + [regex]::Escape($module) + '\.(dat|PATCH\d+)$') } | Sort-Object Name | ForEach-Object FullName)
    if ($list.Count -eq 0) { throw "$module.dat not found in $moduleDir" }
    return $list
}

function Read-Bytes($index, [string] $name) {
    $e = $index[$name.ToLowerInvariant()]
    if ($null -eq $e) { throw "Missing $name" }
    return ,([ArcanumHd]::Extract($e))
}
function Read-Text($index, [string] $name) { $enc.GetString((Read-Bytes $index $name)) }

# $OutDir and $arc must be set by the caller.
function Write-Out([string] $name, $data) {
    $p = Join-Path $OutDir $name
    New-Item -ItemType Directory -Force (Split-Path $p -Parent) | Out-Null
    if ($data -is [string]) { $data = $enc.GetBytes($data) }
    [IO.File]::WriteAllBytes($p, $data)
}
function Read-BaseBytes([string] $name) {
    $p = Join-Path $OutDir $name
    if (Test-Path $p) { return ,([IO.File]::ReadAllBytes($p)) }
    return ,(Read-Bytes $arc $name)
}
function Read-BaseText([string] $name) { $enc.GetString((Read-BaseBytes $name)) }

# Message entries: {number}{text}, text may span lines.
$script:mesEntry = [regex]'(?s)\{(\d+)\}\{(.*?)\}'
function Get-MesEntries([string] $text) {
    $list = @()
    $clean = [regex]::Replace($text, '(?m)^\s*//.*$', '')
    foreach ($m in $mesEntry.Matches($clean)) {
        $list += [pscustomobject]@{ Num = [int]$m.Groups[1].Value; Text = $m.Groups[2].Value }
    }
    return $list
}

# Appends a module's entries to the base copy of a message file.
# $ranges: @(@(first, last, delta), ...); $extra: lines added as they are.
function Merge-Mes($moduleIndex, [string] $name, $ranges, [string] $label, [string[]] $extra = @(), [string] $moduleName = $null) {
    $baseText = Read-BaseText $name
    $taken = @{}
    foreach ($e in Get-MesEntries $baseText) { $taken[$e.Num] = $true }
    $lines = New-Object System.Collections.Generic.List[string]
    if ($ranges.Count -gt 0) {
        foreach ($e in Get-MesEntries (Read-Text $moduleIndex $(if ($moduleName) { $moduleName } else { $name }))) {
            foreach ($r in $ranges) {
                if ($e.Num -ge $r[0] -and $e.Num -le $r[1]) {
                    $n = $e.Num + $r[2]
                    if ($taken.ContainsKey($n)) { throw "$name already has entry $n" }
                    $taken[$n] = $true
                    $lines.Add("{$n}{$($e.Text)}")
                }
            }
        }
    }
    foreach ($x in $extra) {
        if ($x -match '^\{(\d+)\}') {
            if ($taken.ContainsKey([int]$Matches[1])) { throw "$name already has entry $($Matches[1])" }
            $taken[[int]$Matches[1]] = $true
        }
        $lines.Add($x)
    }
    $out = $baseText.TrimEnd() + "`r`n`r`n// $label`r`n" + ($lines -join "`r`n") + "`r`n"
    Write-Out $name $out
    "{0}: {1} entries" -f $name, $lines.Count
}

# A slide BMP with fewer than 256 palette colours (biClrUsed 1-255) gets the
# full 256 entries: the game's BMP loader does not show it otherwise.
function Repair-SlidePalette([byte[]] $bmp) {
    $used = [BitConverter]::ToInt32($bmp, 46)
    if ([BitConverter]::ToInt16($bmp, 28) -ne 8 -or $used -le 0 -or $used -ge 256) { return ,$bmp }
    $palEnd = 14 + [BitConverter]::ToInt32($bmp, 14) + 4 * $used
    $pad = 4 * (256 - $used)
    $fixed = New-Object byte[] ($bmp.Length + $pad)
    [Array]::Copy($bmp, 0, $fixed, 0, $palEnd)
    [Array]::Copy($bmp, $palEnd, $fixed, $palEnd + $pad, $bmp.Length - $palEnd)
    [BitConverter]::GetBytes([int]$fixed.Length).CopyTo($fixed, 2)
    [BitConverter]::GetBytes([int]([BitConverter]::ToInt32($bmp, 10) + $pad)).CopyTo($fixed, 10)
    [BitConverter]::GetBytes([int]0).CopyTo($fixed, 46)
    return ,$fixed
}

# --- Scripts -----------------------------------------------------------------
# 64-byte header, then 0x84-byte lines: condition, action, else action, each
# = type (int) + 8 operand types (bytes) + 8 operand values (ints).

$script:SVT_NUMBER = 3
$script:SVT_GL_FLAG = 4
$script:SVT_PC_FLAG = 6
$script:SAT_RETURN_AND_SKIP_DEFAULT = 1
$script:SAT_DIALOG = 4
$script:SAT_TELEPORT = 44
$script:SAT_FADE_AND_TELEPORT = 102
$script:SAT_QUEUE_SLIDE = 131
$script:SAT_END_GAME_AND_PLAY_SLIDES = 132
$script:SAT_REMASTER_PLAY_SLIDES = 1000
$script:SAT_REMASTER_END_GAME_SLIDES = 1001
$script:SCT_OBJ_WITHIN_RANGE = 34

function Get-OpTypes() {
    # Opcode numbers by name, from the engine's enums.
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

# Rewrites a script's global numbers. $rules: kind -> @(@(first, last, delta), ...)
# Kinds: gflag (flag numbers and global flag operands), pflag (PC flag
# operands), quest, script, map,
# bless, curse, slide, name (object names), gen (monster generators), book.
# Returns the number of values changed.
function Update-ScriptNumbers([byte[]] $b, $rules, $ops) {
    if (-not $script:numberOps) {
        $script:numberOps = @{ cond = @{}; act = @{} }
        foreach ($n in 'SCT_GLOBAL_FLAG') { $numberOps.cond[$ops[$n]] = ,@(0, 'gflag') }
        foreach ($n in 'SCT_PC_QUEST_STATE') { $numberOps.cond[$ops[$n]] = ,@(1, 'quest') }
        foreach ($n in 'SCT_GLOBAL_QUEST_STATE') { $numberOps.cond[$ops[$n]] = ,@(0, 'quest') }
        $numberOps.cond[$ops['SCT_OBJ_HAS_BLESS']] = ,@(1, 'bless')
        $numberOps.cond[$ops['SCT_OBJ_HAS_CURSE']] = ,@(1, 'curse')
        foreach ($n in 'SAT_SET_GLOBAL_FLAG', 'SAT_CLEAR_GLOBAL_FLAG') { $numberOps.act[$ops[$n]] = ,@(0, 'gflag') }
        foreach ($n in 'SAT_SET_PC_QUEST_STATE') { $numberOps.act[$ops[$n]] = ,@(1, 'quest') }
        foreach ($n in 'SAT_SET_QUEST_GLOBAL_STATE') { $numberOps.act[$ops[$n]] = ,@(0, 'quest') }
        foreach ($n in 'SAT_CALL_SCRIPT', 'SAT_CALL_SCRIPT_IN', 'SAT_CALL_SCRIPT_AT', 'SAT_CHANGE_THIS_SCRIPT_TO_SCRIPT', 'SAT_REMOVE_SCRIPT_CALL') { $numberOps.act[$ops[$n]] = ,@(0, 'script') }
        foreach ($n in 'SAT_ADD_BLESSING', 'SAT_REMOVE_BLESSING') { $numberOps.act[$ops[$n]] = ,@(0, 'bless') }
        foreach ($n in 'SAT_ADD_CURSE', 'SAT_REMOVE_CURSE') { $numberOps.act[$ops[$n]] = ,@(0, 'curse') }
        foreach ($n in 'SAT_QUEUE_SLIDE') { $numberOps.act[$ops[$n]] = ,@(0, 'slide') }
        $numberOps.act[$ops['SAT_CHANGE_SCRIPT']] = ,@(2, 'script')
        $numberOps.act[$ops['SAT_TELEPORT']] = ,@(1, 'map')
        $numberOps.act[$ops['SAT_FADE_AND_TELEPORT']] = ,@(4, 'map')
        foreach ($n in 'SCT_OBJ_IS_NAMED', 'SCT_OBJ_HAS_ITEM_NAMED', 'SCT_OBJ_IS_WIELDING_ITEM') { $numberOps.cond[$ops[$n]] = ,@(1, 'name') }
        $numberOps.act[$ops['SAT_DESTROY_ITEM_NAMED']] = ,@(0, 'name')
        $numberOps.act[$ops['SAT_RENAME']] = ,@(1, 'name')
        $numberOps.cond[$ops['SCT_MONSTERGEN_DISABLED']] = ,@(0, 'gen')
        $numberOps.act[$ops['SAT_TOGGLE_MONSTER_GENERATOR']] = ,@(0, 'gen')
        $numberOps.act[$ops['SAT_WRITTEN_UI_START_BOOK']] = ,@(0, 'book')
    }
    $changed = 0
    $count = [BitConverter]::ToInt32($b, 52)
    for ($i = 0; $i -lt $count; $i++) {
        for ($k = 0; $k -lt 3; $k++) {
            $at = 64 + $i * 0x84 + 44 * $k
            $type = [BitConverter]::ToInt32($b, $at)
            $table = if ($k -eq 0) { $numberOps.cond } else { $numberOps.act }
            $todo = @()
            # Global flag operands, in any operand slot (an unused slot holds
            # leftovers that the engine never reads, so changing it is harmless).
            for ($j = 0; $j -lt 8; $j++) { if ($b[$at + 4 + $j] -eq $SVT_GL_FLAG) { $todo += ,@($j, 'gflag') } }
            for ($j = 0; $j -lt 8; $j++) { if ($b[$at + 4 + $j] -eq $SVT_PC_FLAG) { $todo += ,@($j, 'pflag') } }
            if ($table.ContainsKey($type)) { foreach ($x in $table[$type]) { if ($b[$at + 4 + $x[0]] -eq $SVT_NUMBER) { $todo += ,$x } } }
            foreach ($x in $todo) {
                if (-not $rules.ContainsKey($x[1])) { continue }
                $p = $at + 12 + 4 * $x[0]
                $v = [BitConverter]::ToInt32($b, $p)
                foreach ($r in $rules[$x[1]]) {
                    if ($v -ge $r[0] -and $v -le $r[1]) {
                        [BitConverter]::GetBytes([int]($v + $r[2])).CopyTo($b, $p)
                        $changed++
                        break
                    }
                }
            }
        }
    }
    return $changed
}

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
# An unconditional line: action with number operands (or @(type, value) pairs).
function New-ActionLine([int] $action, [object[]] $values = @()) {
    $line = New-Object byte[] 0x84
    [BitConverter]::GetBytes($action).CopyTo($line, 44)
    for ($j = 0; $j -lt $values.Count; $j++) {
        $v = $values[$j]
        if ($v -is [array]) { $line[44 + 4 + $j] = [byte]$v[0]; [BitConverter]::GetBytes([int]$v[1]).CopyTo($line, 44 + 12 + 4 * $j) }
        else { $line[44 + 4 + $j] = $SVT_NUMBER; [BitConverter]::GetBytes([int]$v).CopyTo($line, 44 + 12 + 4 * $j) }
    }
    return ,$line
}
# Moves every SAT_DIALOG line operand >= $from by $shift (THEN and ELSE).
function Move-ScriptDialogLines([byte[]] $b, [int] $from, [int] $shift) {
    $n = 0
    $count = [BitConverter]::ToInt32($b, 52)
    for ($i = 0; $i -lt $count; $i++) {
        foreach ($a in @((64 + $i * 0x84 + 44), (64 + $i * 0x84 + 88))) {
            if ([BitConverter]::ToInt32($b, $a) -eq $SAT_DIALOG -and $b[$a + 4] -eq $SVT_NUMBER) {
                $v = [BitConverter]::ToInt32($b, $a + 12)
                if ($v -ge $from) { [BitConverter]::GetBytes([int]($v + $shift)).CopyTo($b, $a + 12); $n++ }
            }
        }
    }
    return $n
}

# --- Dialogues ---------------------------------------------------------------
# {line}{text}{female text}{intelligence}{conditions}{response}{actions}

$script:dlgLine = [regex]'\{(\d+)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}\{([^}]*)\}'

function Read-Dialog([string] $text) {
    # A plain hashtable: an [ordered] one would read $entries[26] as a position.
    $entries = @{}
    foreach ($m in $dlgLine.Matches($text)) {
        $n = [int]$m.Groups[1].Value
        if ($entries.ContainsKey($n)) { throw "Duplicate dialogue line $n" }
        $entries[$n] = @($m.Groups[2].Value, $m.Groups[3].Value, $m.Groups[4].Value, $m.Groups[5].Value, $m.Groups[6].Value, $m.Groups[7].Value)
    }
    return $entries
}
function Format-Dialog($entries) {
    $lines = foreach ($n in ($entries.Keys | Sort-Object)) { $f = $entries[$n]; "{$n}{$($f[0])}{$($f[1])}{$($f[2])}{$($f[3])}{$($f[4])}{$($f[5])}" }
    return (($lines -join "`r`n") + "`r`n")
}
function Add-DialogLine($entries, [int] $n, [string] $text, [string] $female, [string] $iq, [string] $cond, [string] $response, [string] $action) {
    if ($entries.Contains($n)) { throw "Dialogue line $n is taken" }
    $entries[$n] = @($text, $female, $iq, $cond, $response, $action)
}
# Moves every line >= $from up by $shift, with the responses, "fl" actions and
# the lines "jo" and "uw" go on to (their second number) that point to them.
# Returns the new table.
function Move-DialogLines($entries, [int] $from, [int] $shift) {
    $out = @{}
    foreach ($n in $entries.Keys) {
        $f = [string[]]$entries[$n].Clone()
        if ($f[4] -match '^\s*(\d+)\s*$' -and [int]$Matches[1] -ge $from) { $f[4] = [string]([int]$Matches[1] + $shift) }
        $f[5] = [regex]::Replace($f[5], '(?<![a-z])fl(\s*)(\d+)', { param($m) if ([int]$m.Groups[2].Value -ge $from) { 'fl' + $m.Groups[1].Value + ([int]$m.Groups[2].Value + $shift) } else { $m.Value } })
        $f[5] = [regex]::Replace($f[5], '(?<![a-z])(jo|uw)(\s*-?\d+\s+)(\d+)', { param($m) if ([int]$m.Groups[3].Value -ge $from) { $m.Groups[1].Value + $m.Groups[2].Value + ([int]$m.Groups[3].Value + $shift) } else { $m.Value } })
        $out[$(if ($n -ge $from) { $n + $shift } else { $n })] = $f
    }
    return $out
}
# Renumbers dialogue codes in conditions and actions. $rules: code ->
# @(@(first, last, delta), ...), e.g. @{ gf = ,@(1, 11, 20) }.
function Update-DialogCodes([string] $text, $rules) {
    $script:dlgChanged = 0
    $codes = ($rules.Keys | ForEach-Object { [regex]::Escape($_) }) -join '|'
    $codeRe = [regex]"(?<![a-z])($codes)(\s*)(-?\d+)"
    $fix = {
        param($s)
        $codeRe.Replace($s, {
            param($q)
            $v = [int]$q.Groups[3].Value
            $abs = [math]::Abs($v)
            foreach ($r in $rules[$q.Groups[1].Value]) {
                if ($abs -ge $r[0] -and $abs -le $r[1]) {
                    $script:dlgChanged++
                    $nv = $abs + $r[2]
                    if ($v -lt 0) { $nv = -$nv }
                    return $q.Groups[1].Value + $q.Groups[2].Value + $nv
                }
            }
            return $q.Value
        })
    }
    $out = $dlgLine.Replace($text, {
        param($m)
        $g = $m.Groups
        '{' + $g[1].Value + '}{' + $g[2].Value + '}{' + $g[3].Value + '}{' + $g[4].Value + '}{' + (& $fix $g[5].Value) + '}{' + $g[6].Value + '}{' + (& $fix $g[7].Value) + '}'
    })
    return $out
}
