<#
.SYNOPSIS
  Packs the converted module files (Vormantown, and Dusty Dunes through
  remaster\tools\modules\Build-ModulesMod.ps1) into one Arcanum patch archive.

.DESCRIPTION
  Puts together, in the game's DAT format:
    * what the data converters wrote (scripts, dialogues, message files,
      slides), from -ConvertedDir;
    * each converted map written by `-vtconvert` (map files, *.mob, *.sec), from
      -MapDir, stored as maps\<-MapName>\... (default vormantown);
    * the town map images, copied still compressed from the user's own module
      archives (-TownmapModule, default Vormantown; they need no conversion),
      optionally renamed with a prefix (-TownmapPrefix).

  The archive is meant to be installed as modules\Arcanum.PATCH<n>. The engine
  adds Arcanum.dat, then PATCH0..PATCH9 (a later one wins), then the loose
  modules\Arcanum folder (gamelib_load_module_data). The files the mod changes
  are Arcanum files with Vormantown entries appended; the script stops if a
  higher PATCH than the one written already holds one of them, since that copy
  would hide the mod's.

  DAT layout (tig database.c): file data from offset 0; then the entry table:
  int (table start + 4), int count, per entry int name size (with the NUL),
  name, int (unused), int flags (1 plain, 2 zlib, 0x400 directory), int size,
  int compressed size, int offset; then 16 bytes GUID, "1TAD", int total name
  size, int (bytes from the table start to the end, less 4). Entries are sorted
  by lower-case name (the engine looks them up with bsearch/strcmp), and every
  folder has its own entry so that file searches (*.mob) find the files. The
  GUID of a patch archive is not used by the engine (only Arcanum.dat's).

  After writing, the archive is read back and every file compared with its
  source.

.EXAMPLE
  .\Pack-VormantownMod.ps1 -GameDir D:\ArcanumRemaster\game\Arcanum `
      -ConvertedDir D:\ArcanumRemaster\work\vormantown\out `
      -MapDir D:\ArcanumRemaster\game\Arcanum\vtconvert\maps\vormantown `
      -Out D:\ArcanumRemaster\work\vormantown\Arcanum.PATCH5
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $ConvertedDir,
    # One or more converted maps (-vtconvert output) and the names they are
    # stored under (maps\<name>\...), in the same order.
    [Parameter(Mandatory)] [string[]] $MapDir,
    [Parameter(Mandatory)] [string] $Out,
    [string[]] $MapName = @("vormantown"),
    # Modules whose town map images go in, as stored in <module>.dat/.PATCH<n>.
    [string[]] $TownmapModule = @("Vormantown"),
    # Per -TownmapModule, a prefix for its town map names (folder and files:
    # townmap\town\town.tmi -> townmap\Time town\Time town.tmi); empty: none.
    [string[]] $TownmapPrefix = @()
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$src = Get-Content (Join-Path $PSScriptRoot "..\Build-HdInterface.ps1") -Raw
$cs = [regex]::Match($src, "(?s)-TypeDefinition @'\r?\n(.*?)\r?\n'@").Groups[1].Value
if (-not ("ArcanumHd" -as [type])) { Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition $cs }

if (-not ("ArcanumDatWriter" -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;

public class ArcanumDatWriter
{
    class Item { public string Name; public byte[] Data; public string RawArchive; public long RawOffset; public int Flags, Size, CompressedSize; }

    readonly Dictionary<string, Item> items = new Dictionary<string, Item>(StringComparer.Ordinal);

    static string Key(string name) { return name.Replace('/', '\\').ToLowerInvariant(); }

    // A file given uncompressed; it is compressed when that makes it smaller.
    public void AddFile(string name, byte[] data)
    {
        string k = Key(name);
        if (items.ContainsKey(k)) throw new InvalidOperationException("Duplicate " + name);
        items[k] = new Item { Name = name.Replace('/', '\\'), Data = data };
    }

    // A file copied as stored in another archive (compressed or not).
    public void AddRaw(string name, string archive, long offset, int flags, int size, int compressedSize)
    {
        string k = Key(name);
        if (items.ContainsKey(k)) throw new InvalidOperationException("Duplicate " + name);
        items[k] = new Item { Name = name.Replace('/', '\\'), RawArchive = archive, RawOffset = offset, Flags = flags, Size = size, CompressedSize = compressedSize };
    }

    public int Count { get { return items.Count; } }

    static uint Adler32(byte[] d)
    {
        uint a = 1, b = 0;
        for (int i = 0; i < d.Length; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
        return (b << 16) | a;
    }

    static byte[] Zlib(byte[] data)
    {
        using (var ms = new MemoryStream())
        {
            ms.WriteByte(0x78); ms.WriteByte(0x9C);
            using (var ds = new DeflateStream(ms, CompressionLevel.Optimal, true)) ds.Write(data, 0, data.Length);
            uint ad = Adler32(data);
            ms.WriteByte((byte)(ad >> 24)); ms.WriteByte((byte)(ad >> 16)); ms.WriteByte((byte)(ad >> 8)); ms.WriteByte((byte)ad);
            return ms.ToArray();
        }
    }

    public void Write(string path)
    {
        // Every folder of every file gets an entry of its own.
        var dirs = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var it in items.Values)
        {
            string n = it.Name;
            int p = n.LastIndexOf('\\');
            while (p > 0)
            {
                n = n.Substring(0, p);
                string k = Key(n);
                if (!dirs.ContainsKey(k)) dirs[k] = n;
                p = n.LastIndexOf('\\');
            }
        }
        foreach (var k in dirs.Keys) if (items.ContainsKey(k)) throw new InvalidOperationException("File and folder share a name: " + k);

        var keys = new List<string>(items.Keys);
        keys.AddRange(dirs.Keys);
        keys.Sort(StringComparer.Ordinal);

        var offsets = new Dictionary<string, int>(StringComparer.Ordinal);
        using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write))
        using (var bw = new BinaryWriter(fs))
        {
            var archives = new Dictionary<string, FileStream>(StringComparer.OrdinalIgnoreCase);
            try
            {
                foreach (var k in keys)
                {
                    Item it;
                    if (!items.TryGetValue(k, out it)) continue;
                    offsets[k] = checked((int)fs.Position);
                    if (it.Data != null)
                    {
                        byte[] z = Zlib(it.Data);
                        if (z.Length < it.Data.Length) { bw.Write(z); it.Flags = 2; it.Size = it.Data.Length; it.CompressedSize = z.Length; }
                        else { bw.Write(it.Data); it.Flags = 1; it.Size = it.Data.Length; it.CompressedSize = it.Data.Length; }
                    }
                    else
                    {
                        FileStream a;
                        if (!archives.TryGetValue(it.RawArchive, out a)) { a = File.OpenRead(it.RawArchive); archives[it.RawArchive] = a; }
                        a.Seek(it.RawOffset, SeekOrigin.Begin);
                        int len = (it.Flags & 2) != 0 ? it.CompressedSize : it.Size;
                        byte[] buf = new byte[len];
                        int read = 0;
                        while (read < len) { int r = a.Read(buf, read, len - read); if (r <= 0) throw new EndOfStreamException(it.Name); read += r; }
                        bw.Write(buf);
                    }
                }
            }
            finally { foreach (var a in archives.Values) a.Dispose(); }

            int tableStart = checked((int)fs.Position);
            bw.Write(tableStart + 4);
            bw.Write((uint)keys.Count);
            int nameTotal = 0;
            foreach (var k in keys)
            {
                Item it;
                bool isFile = items.TryGetValue(k, out it);
                string name = isFile ? it.Name : dirs[k];
                byte[] nb = Encoding.ASCII.GetBytes(name + "\0");
                if (Encoding.ASCII.GetString(nb, 0, nb.Length - 1) != name) throw new InvalidOperationException("Non-ASCII name " + name);
                bw.Write(nb.Length); bw.Write(nb);
                bw.Write(0);
                if (isFile) { bw.Write(it.Flags); bw.Write(it.Size); bw.Write(it.CompressedSize); bw.Write(offsets[k]); }
                else { bw.Write(0x400); bw.Write(0); bw.Write(0); bw.Write(0); }
                nameTotal += nb.Length;
            }
            bw.Write(new byte[16]);
            bw.Write(Encoding.ASCII.GetBytes("1TAD"));
            bw.Write(nameTotal);
            // Written as the last 4 bytes: from the table start to here.
            bw.Write(checked((int)(fs.Position - tableStart)));
        }
    }
}
'@
}

$GameDir = [IO.Path]::GetFullPath($GameDir)
$ConvertedDir = [IO.Path]::GetFullPath($ConvertedDir)
$MapDir = @($MapDir | ForEach-Object { [IO.Path]::GetFullPath($_) })
if ($MapDir.Count -ne $MapName.Count) { throw "Give one -MapName for each -MapDir" }
$Out = [IO.Path]::GetFullPath($Out)
$moduleDir = Join-Path $GameDir "modules"

$w = New-Object ArcanumDatWriter
$sources = @{}   # lower-case name -> full path of a loose source file

function Add-Folder([string] $dir, [string] $prefix) {
    foreach ($f in Get-ChildItem $dir -Recurse -File) {
        $name = $prefix + $f.FullName.Substring($dir.Length + 1)
        $w.AddFile($name, [IO.File]::ReadAllBytes($f.FullName))
        $sources[$name.ToLowerInvariant()] = $f.FullName
    }
}

# Converted scripts, dialogues, messages and slides. Town map images, if the
# converter wrote them, come from Vormantown.dat below instead.
foreach ($f in Get-ChildItem $ConvertedDir -Recurse -File) {
    $name = $f.FullName.Substring($ConvertedDir.Length + 1)
    if ($name -like 'townmap\*') { continue }
    $w.AddFile($name, [IO.File]::ReadAllBytes($f.FullName))
    $sources[$name.ToLowerInvariant()] = $f.FullName
}
"converted: $($w.Count) files"

$n = $w.Count
for ($i = 0; $i -lt $MapDir.Count; $i++) {
    Add-Folder $MapDir[$i] "maps\$($MapName[$i])\"
    if (-not ($sources.Keys | Where-Object { $_ -like "maps\$($MapName[$i])\*.mob" })) { throw "No .mob files in $($MapDir[$i])" }
}
"map: $($w.Count - $n) files"


# Town map images, as stored in each module's archives (a later archive of the
# same module wins; two modules must not share a town map folder).
$townmaps = @{}
$townmapNames = @{}
for ($mi = 0; $mi -lt $TownmapModule.Count; $mi++) {
    $module = $TownmapModule[$mi]
    $prefix = if ($mi -lt $TownmapPrefix.Count) { $TownmapPrefix[$mi] } else { '' }
    $archives = @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match ('^' + [regex]::Escape($module) + '\.(dat|PATCH\d+)$') } | Sort-Object Name | ForEach-Object FullName)
    if ($archives.Count -eq 0) { throw "$module.dat not found in $moduleDir" }
    $mine = @{}
    foreach ($a in $archives) {
        foreach ($e in [ArcanumHd]::ListDat($a)) {
            if ($e.Size -gt 0 -and $e.Name -match '^townmap\\[^\\]+\\') { $mine[$e.Name.ToLowerInvariant()] = $e }
        }
    }
    foreach ($k in $mine.Keys) {
        $name = $mine[$k].Name
        if ($prefix) {
            if ($name -notmatch '^townmap\\([^\\]+)\\(.+)$') { throw "Unexpected town map file $name" }
            $name = "townmap\$prefix$($Matches[1])\$prefix$($Matches[2])"
        }
        $nk = $name.ToLowerInvariant()
        if ($townmaps.ContainsKey($nk)) { throw "$module and another module both have $nk" }
        $townmaps[$nk] = $mine[$k]
        $townmapNames[$nk] = $name
    }
}
foreach ($k in $townmaps.Keys) { $e = $townmaps[$k]; $w.AddRaw($townmapNames[$k], $e.Archive, $e.Base + $e.Offset, $e.Flags, $e.Size, $e.CompressedSize) }
"townmap: $($townmaps.Count) files"

# A higher patch than this one must not hold any of the files.
if ($Out -match '\.PATCH(\d+)$') {
    $mine = [int]$Matches[1]
    $higher = @(Get-ChildItem $moduleDir -File | Where-Object { $_.Name -match '^Arcanum\.PATCH(\d+)$' -and [int]$Matches[1] -gt $mine })
    foreach ($h in $higher) {
        foreach ($e in [ArcanumHd]::ListDat($h.FullName)) {
            $k = $e.Name.ToLowerInvariant()
            if ($sources.ContainsKey($k) -or $townmaps.ContainsKey($k)) { throw "$($h.Name) holds $($e.Name) and would hide the mod's copy" }
        }
    }
}

New-Item -ItemType Directory -Force (Split-Path $Out -Parent) | Out-Null
$w.Write($Out)
"written: $Out ($([math]::Round((Get-Item $Out).Length / 1MB, 1)) MB, $($w.Count) files)"

# Read back and compare.
$entries = [ArcanumHd]::ListDat($Out)
$files = @($entries | Where-Object { ($_.Flags -band 0x400) -eq 0 })
if ($files.Count -ne $w.Count) { throw "Read back $($files.Count) files, wrote $($w.Count)" }
$prev = $null
foreach ($e in $entries) {
    $k = $e.Name.ToLowerInvariant()
    if ($null -ne $prev -and [string]::CompareOrdinal($prev, $k) -ge 0) { throw "Not sorted at $($e.Name)" }
    $prev = $k
}
$bad = 0
foreach ($e in $files) {
    $k = $e.Name.ToLowerInvariant()
    $got = [ArcanumHd]::Extract($e)
    if ($sources.ContainsKey($k)) { $want = [IO.File]::ReadAllBytes($sources[$k]) }
    else { $want = [ArcanumHd]::Extract($townmaps[$k]) }
    if ($got.Length -ne $want.Length -or -not [Linq.Enumerable]::SequenceEqual([byte[]]$got, [byte[]]$want)) {
        $bad++
        if ($bad -le 5) { "DIFF $($e.Name)" }
    }
}
if ($bad -gt 0) { throw "$bad files differ after reading back" }
"verified: $($files.Count) files read back identical, $($entries.Count - $files.Count) folders"
