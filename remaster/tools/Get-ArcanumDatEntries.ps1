<#
.SYNOPSIS
  Lists the files inside an Arcanum .dat archive, or extracts one of them.
.DESCRIPTION
  Mirrors tig_database_open (first_party/tig/src/database.c): the last int32 is the offset of
  the entry table from the end; the table holds a size, a count and records of
  nameSize, name, int32 (unused), flags, size, compressedSize, offset.
  Entry data starts at (fileSize - tableSize - tableOffset) + offset; flag 0x02 = zlib.
.EXAMPLE
  .\Get-ArcanumDatEntries.ps1 -Path "...\Arcanum1.dat" | Format-Table
  .\Get-ArcanumDatEntries.ps1 -Path "...\Arcanum1.dat" -Extract "art\interface\IntBotom.ART" -Out ".\IntBotom.ART"
#>
param(
    [Parameter(Mandatory)] [string] $Path,
    [string] $Extract,
    [string] $Out
)

$ErrorActionPreference = 'Stop'
$fs = [System.IO.File]::OpenRead($Path)
$br = New-Object System.IO.BinaryReader($fs)
try {
    $fs.Seek(-4, 'End') | Out-Null
    $tableOffset = $br.ReadInt32()
    $fs.Seek(-4 - $tableOffset, 'End') | Out-Null
    $tableSize = $br.ReadInt32()
    $base = $fs.Length - $tableSize - $tableOffset
    $count = $br.ReadUInt32()
    $entries = for ($i = 0; $i -lt $count; $i++) {
        $nameSize = $br.ReadInt32()
        $name = [System.Text.Encoding]::ASCII.GetString($br.ReadBytes($nameSize)).TrimEnd([char]0)
        $null = $br.ReadInt32()
        [pscustomobject]@{
            Name = $name
            Flags = $br.ReadInt32()
            Size = $br.ReadInt32()
            CompressedSize = $br.ReadInt32()
            Offset = $br.ReadInt32()
        }
    }

    if (-not $Extract) {
        $entries | Select-Object Name, Size, @{ n = 'Flags'; e = { '0x{0:X}' -f $_.Flags } }
        return
    }

    $e = $entries | Where-Object { $_.Name -ieq $Extract } | Select-Object -First 1
    if (-not $e) { throw "$Extract not found in $Path" }
    if (-not $Out) { throw "-Out is required with -Extract" }
    $fs.Seek($base + $e.Offset, 'Begin') | Out-Null
    if ($e.Flags -band 0x2) {
        $raw = $br.ReadBytes($e.CompressedSize)
        $ms = [System.IO.MemoryStream]::new($raw, 2, ($raw.Length - 2))   # skip zlib header
        $ds = [System.IO.Compression.DeflateStream]::new($ms, [System.IO.Compression.CompressionMode]::Decompress)
        $data = New-Object byte[] $e.Size
        $read = 0
        while ($read -lt $e.Size) {
            $n = $ds.Read($data, $read, $e.Size - $read)
            if ($n -le 0) { throw "Truncated compressed data for $Extract" }
            $read += $n
        }
        $ds.Dispose()
    } else {
        $data = $br.ReadBytes($e.Size)
    }
    $dir = Split-Path $Out -Parent
    if ($dir) { New-Item -ItemType Directory -Force $dir | Out-Null }
    [System.IO.File]::WriteAllBytes($Out, $data)
    Write-Host "Extracted $Extract ($($data.Length) B) -> $Out"
}
finally {
    $br.Dispose()
}
