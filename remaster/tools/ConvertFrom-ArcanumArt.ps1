<#
.SYNOPSIS
  Renders one frame of an Arcanum .ART file to PNG (for inspecting game art).
.DESCRIPTION
  Mirrors art_read_header / the loader in first_party/tig/src/art.c:
    header (132 B): flags, fps, bpp, palette present[4], action frame, frame count,
                    frames ptr[8] (ignored), data size[8], pixels ptr[8] (ignored)
    palettes: 256 x uint32 (0x00RRGGBB) for each present palette
    frame table: rotations x frames x {w, h, dataSize, hotX, hotY, offX, offY}
    pixels: per frame, raw if dataSize == w*h, otherwise RLE
            (bit 7 set: copy N literal bytes; clear: repeat next byte N times)
  Rotations = 1 when flags & 1, otherwise 8. Colour index 0 is transparent.
.EXAMPLE
  .\ConvertFrom-ArcanumArt.ps1 -Path IntBotom.ART -Out IntBotom.png
#>
param(
    [Parameter(Mandatory)] [string] $Path,
    [Parameter(Mandatory)] [string] $Out,
    [int] $Frame = 0,
    [int] $Rotation = 0,
    [int] $Palette = 0
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$b = [System.IO.File]::ReadAllBytes($Path)
function I32([int] $o) { [BitConverter]::ToInt32($b, $o) }

$flags = I32 0
$bpp = I32 8
if ($bpp -ne 8) { throw "Unsupported bpp $bpp" }
$hasPal = 0..3 | ForEach-Object { (I32 (12 + 4 * $_)) -ne 0 }
$numFrames = I32 32
$pos = 132

$palettes = @{}
for ($p = 0; $p -lt 4; $p++) {
    if ($hasPal[$p]) {
        $colors = New-Object int[] 256
        for ($i = 0; $i -lt 256; $i++) { $colors[$i] = I32 ($pos + 4 * $i) }
        $palettes[$p] = $colors
        $pos += 1024
    }
}
if (-not $palettes.ContainsKey($Palette)) { $Palette = ($palettes.Keys | Sort-Object)[0] }
$pal = $palettes[$Palette]

$rotations = if ($flags -band 1) { 1 } else { 8 }
$frames = @{}
for ($r = 0; $r -lt $rotations; $r++) {
    for ($f = 0; $f -lt $numFrames; $f++) {
        $frames["$r/$f"] = [pscustomobject]@{ W = (I32 $pos); H = (I32 ($pos + 4)); Size = (I32 ($pos + 8)) }
        $pos += 28
    }
}

# Walk pixel data up to the requested frame.
for ($r = 0; $r -lt $rotations; $r++) {
    for ($f = 0; $f -lt $numFrames; $f++) {
        $fr = $frames["$r/$f"]
        $want = ($r -eq $Rotation -and $f -eq $Frame)
        $pix = if ($want) { New-Object byte[] ($fr.W * $fr.H) } else { $null }
        if ($fr.Size -eq $fr.W * $fr.H) {
            if ($want) { [Array]::Copy($b, $pos, $pix, 0, $fr.Size) }
            $pos += $fr.Size
        } elseif ($fr.Size -gt 0) {
            $end = $pos + $fr.Size; $k = 0
            while ($pos -lt $end) {
                $v = $b[$pos]; $len = $v -band 0x7F
                if ($v -band 0x80) {
                    if ($want) { [Array]::Copy($b, $pos + 1, $pix, $k, $len) }
                    $pos += 1 + $len
                } else {
                    if ($want) { for ($j = 0; $j -lt $len; $j++) { $pix[$k + $j] = $b[$pos + 1] } }
                    $pos += 2
                }
                $k += $len
            }
        }
        if ($want) {
            $bmp = New-Object System.Drawing.Bitmap $fr.W, $fr.H
            for ($y = 0; $y -lt $fr.H; $y++) {
                for ($x = 0; $x -lt $fr.W; $x++) {
                    $c = $pix[$y * $fr.W + $x]
                    $argb = if ($c -eq 0) { 0 } else { (0xFF -shl 24) -bor ($pal[$c] -band 0xFFFFFF) }
                    $bmp.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($argb))
                }
            }
            $bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
            $bmp.Dispose()
            Write-Host "Saved $Out ($($fr.W)x$($fr.H), frame $f of $numFrames, rotation $r)"
            return
        }
    }
}
throw "Frame $Frame / rotation $Rotation not found"
