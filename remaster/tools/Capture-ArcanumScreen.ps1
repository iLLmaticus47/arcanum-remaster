<#
.SYNOPSIS
  Starts the remaster windowed, optionally loads a save and presses keys, then saves a screenshot.
.DESCRIPTION
  Developer tool for checking UI changes. Uses `-window` and `-autoload:<save>`.
  The game window is brought to the front while capturing, then the game is closed
  (nothing is saved).
.EXAMPLE
  .\Capture-ArcanumScreen.ps1 -Save "Slot0006nastavak" -Out shot.png
  .\Capture-ArcanumScreen.ps1 -Save "Slot0006nastavak" -Keys "I" -Out inventory.png
  .\Capture-ArcanumScreen.ps1 -Out mainmenu.png          # main menu, no save
#>
param(
    [string] $GameDir = "D:\ArcanumRemaster\game\Arcanum",
    [string] $Exe = "arcanum-ce.exe",
    [string] $Save,
    [string[]] $Keys = @(),          # e.g. "I", "C", "L", "W", "ESCAPE", "TAB", "F1"...
    [string[]] $Clicks = @(),        # left clicks "x,y" in window client pixels, sent only to the game window
    [string[]] $Wheel = @(),         # mouse wheel "x,y,notches" after the keys (negative = down), sent only to the game window
    [string[]] $ClicksAfter = @(),   # left clicks "x,y" after the keys and the wheel
    [string[]] $Hover = @(),         # move the cursor to "x,y" last and rest there (tooltips), sent only to the game window
    [string[]] $Hold = @(),          # hold keys "W:1500" or "W+D:1500" (posted key down, wait ms, key up) after the keys
    [int] $HoldWaitMs = 1000,
    [int] $HoverWaitMs = 1500,
    [switch] $PostKeys,              # post keys to the game window instead of typing them (works in the background)
    [string[]] $Drag = @(),          # "x1,y1,x2,y2,ms": hold the left button at x1,y1, move to x2,y2 over ms, release (after the wheel)
    [int] $ClickWaitMs = 3000,
    [int] $LoadWaitSec = 12,
    [int] $KeyWaitMs = 1500,
    [string[]] $ExtraArgs = @(),
    [Parameter(Mandatory)] [string] $Out
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class ArcWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref System.Drawing.Point p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint mapType);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
}
"@ -ReferencedAssemblies System.Drawing
[ArcWin]::SetProcessDPIAware() | Out-Null

$vk = @{ ESCAPE = 0x1B; TAB = 0x09; ENTER = 0x0D; SPACE = 0x20; ALT = 0x12 }
1..12 | ForEach-Object { $vk["F$_"] = 0x6F + $_ }

$gameArgs = @("-window", "-nosound") + $ExtraArgs
if ($Save) { $gameArgs += "-autoload:$Save" }
$p = Start-Process -FilePath (Join-Path $GameDir $Exe) -WorkingDirectory $GameDir -PassThru -ArgumentList $gameArgs
try {
    $deadline = (Get-Date).AddSeconds(30)
    while ($p.MainWindowHandle -eq 0 -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 250; $p.Refresh() }
    if ($p.MainWindowHandle -eq 0) { throw "Game window did not appear" }
    $h = $p.MainWindowHandle
    Start-Sleep -Seconds $LoadWaitSec
    if (-not $PostKeys) { [ArcWin]::SetForegroundWindow($h) | Out-Null }
    Start-Sleep -Milliseconds 500

    # Mouse clicks are posted to the game window itself, so they can never reach another program.
    foreach ($c in $Clicks) {
        $xy = $c -split ','
        $lp = [IntPtr](([int]$xy[1] -shl 16) -bor ([int]$xy[0] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp) | Out-Null   # WM_MOUSEMOVE
        Start-Sleep -Milliseconds 300
        [ArcWin]::PostMessage($h, 0x0201, [IntPtr]1, $lp) | Out-Null        # WM_LBUTTONDOWN
        Start-Sleep -Milliseconds 80
        [ArcWin]::PostMessage($h, 0x0202, [IntPtr]::Zero, $lp) | Out-Null   # WM_LBUTTONUP
        Start-Sleep -Milliseconds $ClickWaitMs
    }

    # Key presses: with -PostKeys they are posted to the game window itself
    # (works in the background); otherwise they are typed, which goes to
    # whatever window is in front, so only when the game is in front.
    if (-not $PostKeys -and $Keys.Count -gt 0 -and [ArcWin]::GetForegroundWindow() -ne $h) {
        throw "Game window is not in front; not sending keys (they would go to another program). Use -PostKeys."
    }

    foreach ($k in $Keys) {
        $code = if ($vk.ContainsKey($k.ToUpper())) { $vk[$k.ToUpper()] } else { [int][char]$k.ToUpper() }
        $scan = [ArcWin]::MapVirtualKey($code, 0)
        if ($PostKeys) {
            [ArcWin]::PostMessage($h, 0x0100, [IntPtr]$code, [IntPtr](1 -bor ($scan -shl 16))) | Out-Null                       # WM_KEYDOWN
            Start-Sleep -Milliseconds 80
            [ArcWin]::PostMessage($h, 0x0101, [IntPtr]$code, [IntPtr]([int](1 -bor ($scan -shl 16) -bor 0x40000000) -bor [int]0xC0000000)) | Out-Null   # WM_KEYUP
        } else {
            if ([ArcWin]::GetForegroundWindow() -ne $h) { throw "Game window lost focus; stopped sending keys." }
            [ArcWin]::keybd_event([byte]$code, [byte]$scan, 0, [UIntPtr]::Zero)
            Start-Sleep -Milliseconds 80
            [ArcWin]::keybd_event([byte]$code, [byte]$scan, 2, [UIntPtr]::Zero)
        }
        Start-Sleep -Milliseconds $KeyWaitMs
    }

    # Held keys, posted to the game window.
    foreach ($hk in $Hold) {
        if ($hk -like '*;*') {
            # "W:400;W+D:400;D:400": segments held back to back (keys that stay
            # down are not released in between); a screenshot after each one.
            $down = @()
            $seg = 0
            foreach ($part in ($hk -split ';')) {
                $p2 = $part -split ':'
                $want = @($p2[0] -split '\+' | ForEach-Object { [int][char]$_.ToUpper() })
                foreach ($code in $down) {
                    if ($want -notcontains $code) {
                        $scan = [ArcWin]::MapVirtualKey($code, 0)
                        [ArcWin]::PostMessage($h, 0x0101, [IntPtr]$code, [IntPtr]([int](1 -bor ($scan -shl 16) -bor 0x40000000) -bor [int]0xC0000000)) | Out-Null
                    }
                }
                foreach ($code in $want) {
                    if ($down -notcontains $code) {
                        $scan = [ArcWin]::MapVirtualKey($code, 0)
                        [ArcWin]::PostMessage($h, 0x0100, [IntPtr]$code, [IntPtr](1 -bor ($scan -shl 16))) | Out-Null
                    }
                }
                $down = $want
                Start-Sleep -Milliseconds ([int]$p2[1])
                $r0 = New-Object ArcWin+RECT
                [ArcWin]::GetClientRect($h, [ref]$r0) | Out-Null
                $b0 = New-Object System.Drawing.Bitmap ($r0.Right - $r0.Left), ($r0.Bottom - $r0.Top)
                $g0 = [System.Drawing.Graphics]::FromImage($b0); $hdc0 = $g0.GetHdc()
                [ArcWin]::PrintWindow($h, $hdc0, 3) | Out-Null
                $g0.ReleaseHdc($hdc0); $g0.Dispose()
                $b0.Save(($Out -replace '\.png$', "_seg$seg.png"), [System.Drawing.Imaging.ImageFormat]::Png); $b0.Dispose()
                $seg++
            }
            foreach ($code in $down) {
                $scan = [ArcWin]::MapVirtualKey($code, 0)
                [ArcWin]::PostMessage($h, 0x0101, [IntPtr]$code, [IntPtr]([int](1 -bor ($scan -shl 16) -bor 0x40000000) -bor [int]0xC0000000)) | Out-Null
            }
            Start-Sleep -Milliseconds $HoldWaitMs
            continue
        }
        $parts = $hk -split ':'
        $codes = @($parts[0] -split '\+' | ForEach-Object { [int][char]$_.ToUpper() })
        foreach ($code in $codes) {
            $scan = [ArcWin]::MapVirtualKey($code, 0)
            [ArcWin]::PostMessage($h, 0x0100, [IntPtr]$code, [IntPtr](1 -bor ($scan -shl 16))) | Out-Null   # WM_KEYDOWN
        }
        Start-Sleep -Milliseconds ([int]$parts[1])
        foreach ($code in $codes) {
            $scan = [ArcWin]::MapVirtualKey($code, 0)
            [ArcWin]::PostMessage($h, 0x0101, [IntPtr]$code, [IntPtr]([int](1 -bor ($scan -shl 16) -bor 0x40000000) -bor [int]0xC0000000)) | Out-Null   # WM_KEYUP
        }
        Start-Sleep -Milliseconds $HoldWaitMs
    }

    # Wheel notches, posted to the game window (after moving the cursor there).
    foreach ($wh in $Wheel) {
        $v = $wh -split ','
        $lp = [IntPtr](([int]$v[1] -shl 16) -bor ([int]$v[0] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp) | Out-Null       # WM_MOUSEMOVE
        Start-Sleep -Milliseconds 300
        $pt = New-Object System.Drawing.Point ([int]$v[0]), ([int]$v[1])
        [ArcWin]::ClientToScreen($h, [ref]$pt) | Out-Null
        $screen = [IntPtr]((($pt.Y -band 0xFFFF) -shl 16) -bor ($pt.X -band 0xFFFF))
        $notches = [int]$v[2]
        for ($i = 0; $i -lt [math]::Abs($notches); $i++) {
            $delta = if ($notches -lt 0) { -120 } else { 120 }
            [ArcWin]::PostMessage($h, 0x020A, [IntPtr](($delta -band 0xFFFF) -shl 16), $screen) | Out-Null   # WM_MOUSEWHEEL
            Start-Sleep -Milliseconds 600
        }
        Start-Sleep -Milliseconds $KeyWaitMs
    }

    foreach ($d in $Drag) {
        $v = $d -split ',' | ForEach-Object { [int]$_ }
        $lp = [IntPtr](($v[1] -shl 16) -bor ($v[0] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp) | Out-Null   # WM_MOUSEMOVE
        Start-Sleep -Milliseconds 200
        [ArcWin]::PostMessage($h, 0x0201, [IntPtr]1, $lp) | Out-Null        # WM_LBUTTONDOWN
        $steps = [math]::Max(1, [int]($v[4] / 30))
        for ($i = 1; $i -le $steps; $i++) {
            $x = $v[0] + [int](($v[2] - $v[0]) * $i / $steps)
            $y = $v[1] + [int](($v[3] - $v[1]) * $i / $steps)
            [ArcWin]::PostMessage($h, 0x0200, [IntPtr]1, [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF))) | Out-Null   # WM_MOUSEMOVE, button held
            Start-Sleep -Milliseconds 30
        }
        $lp = [IntPtr](($v[3] -shl 16) -bor ($v[2] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0202, [IntPtr]::Zero, $lp) | Out-Null   # WM_LBUTTONUP
        Start-Sleep -Milliseconds $ClickWaitMs
    }

    foreach ($c in $ClicksAfter) {
        $xy = $c -split ','
        $lp = [IntPtr](([int]$xy[1] -shl 16) -bor ([int]$xy[0] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp) | Out-Null   # WM_MOUSEMOVE
        Start-Sleep -Milliseconds 300
        [ArcWin]::PostMessage($h, 0x0201, [IntPtr]1, $lp) | Out-Null        # WM_LBUTTONDOWN
        Start-Sleep -Milliseconds 80
        [ArcWin]::PostMessage($h, 0x0202, [IntPtr]::Zero, $lp) | Out-Null   # WM_LBUTTONUP
        Start-Sleep -Milliseconds $ClickWaitMs
    }

    foreach ($c in $Hover) {
        $xy = $c -split ','
        $lp = [IntPtr](([int]$xy[1] -shl 16) -bor ([int]$xy[0] -band 0xFFFF))
        [ArcWin]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp) | Out-Null   # WM_MOUSEMOVE
        Start-Sleep -Milliseconds $HoverWaitMs
    }

    # Capture only the game window's own content (never whatever else is on screen).
    # PW_CLIENTONLY (1) | PW_RENDERFULLCONTENT (2) also works for GPU-rendered windows.
    $r = New-Object ArcWin+RECT
    [ArcWin]::GetClientRect($h, [ref]$r) | Out-Null
    $w = $r.Right - $r.Left; $hgt = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap $w, $hgt
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $hdc = $g.GetHdc()
    $ok = [ArcWin]::PrintWindow($h, $hdc, 3)
    $g.ReleaseHdc($hdc)
    $g.Dispose()
    if (-not $ok) { $bmp.Dispose(); throw "PrintWindow failed" }
    $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Host "Saved $Out (${w}x$hgt)"
}
finally {
    if (-not $p.HasExited) { $p.Kill() }
}
