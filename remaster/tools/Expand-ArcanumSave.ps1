<#
.SYNOPSIS
  Unpacks an Arcanum save archive (SlotNNNN.tfai + SlotNNNN.tfaf) into a folder.
.DESCRIPTION
  Index format (little-endian int32 records):
    0 = file:      nameLen, name, dataSize  (data read sequentially from .tfaf)
    1 = enter dir: nameLen, name
    2 = leave dir
    3 = end
.EXAMPLE
  .\Expand-ArcanumSave.ps1 -Archive "...\Save\Slot0009" -Destination "...\out\Slot0009"
#>
param(
    [Parameter(Mandatory)] [string] $Archive,       # path without extension
    [Parameter(Mandatory)] [string] $Destination
)

$ErrorActionPreference = 'Stop'
$idx = [System.IO.File]::ReadAllBytes("$Archive.tfai")
$data = [System.IO.File]::OpenRead("$Archive.tfaf")
try {
    New-Item -ItemType Directory -Force $Destination | Out-Null
    $dir = (Resolve-Path $Destination).Path
    $pos = 0
    $ended = $false
    $count = 0
    while ($pos + 4 -le $idx.Length) {
        $type = [BitConverter]::ToInt32($idx, $pos); $pos += 4
        switch ($type) {
            0 {
                $len = [BitConverter]::ToInt32($idx, $pos); $pos += 4
                $name = [System.Text.Encoding]::ASCII.GetString($idx, $pos, $len); $pos += $len
                $size = [BitConverter]::ToInt32($idx, $pos); $pos += 4
                $buf = New-Object byte[] $size
                $read = 0
                while ($read -lt $size) {
                    $n = $data.Read($buf, $read, $size - $read)
                    if ($n -le 0) { throw "Unexpected end of .tfaf while reading $name" }
                    $read += $n
                }
                [System.IO.File]::WriteAllBytes((Join-Path $dir $name), $buf)
                $count++
            }
            1 {
                $len = [BitConverter]::ToInt32($idx, $pos); $pos += 4
                $name = [System.Text.Encoding]::ASCII.GetString($idx, $pos, $len); $pos += $len
                $dir = Join-Path $dir $name
                New-Item -ItemType Directory -Force $dir | Out-Null
            }
            2 { $dir = Split-Path $dir -Parent }
            3 { $ended = $true; break }
            default { throw "Unknown record type $type at index offset $($pos - 4)" }
        }
        if ($ended) { break }
    }
    if (-not $ended) { throw "Index has no end marker (type 3)" }
    $left = $data.Length - $data.Position
    [pscustomobject]@{ Files = $count; UnreadTfafBytes = $left }
}
finally {
    $data.Dispose()
}
