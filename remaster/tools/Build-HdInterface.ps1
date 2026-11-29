<#
.SYNOPSIS
  Builds high-resolution interface art for the remaster from YOUR OWN game files.
.DESCRIPTION
  1. Finds every art\interface\*.ART in the game's archives (the newest copy wins:
     arcanum*.dat in name order, then the module's .dat and .PATCHn files).
  2. Decodes every frame (palette 0) to PNG with transparency. Transparent pixels are
     filled with neighbouring colors so the upscaler does not create halos.
  3. Upscales all frames 4x with Real-ESRGAN (realesrgan-ncnn-vulkan, GPU).
  4. Scales the result to exactly 2x, restores the original transparency pixel by pixel
     and writes hd\art\interface\<name>_f<frame>.bmp next to the game.

  The output is derived from the game's artwork: keep it on your own computer, do not
  publish it. Run again after changing settings; existing outputs are overwritten.
.EXAMPLE
  .\Build-HdInterface.ps1 -GameDir "D:\ArcanumRemaster\game\Arcanum" -RealEsrgan "D:\ArcanumRemaster\tools\realesrgan\app\realesrgan-ncnn-vulkan.exe"
#>
param(
    [Parameter(Mandatory)] [string] $GameDir,
    [Parameter(Mandatory)] [string] $RealEsrgan,
    [string] $WorkDir = (Join-Path $env:TEMP "arcanum-hd-interface"),
    [string] $Model = "realesrgan-x4plus",
    [string] $Filter = "art\interface\*.art",
    [switch] $SkipUpscale
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;

public static class ArcanumHd
{
    public class DatEntry { public string Name; public int Flags, Size, CompressedSize, Offset; public string Archive; public long Base; }

    public static List<DatEntry> ListDat(string path)
    {
        var list = new List<DatEntry>();
        using (var fs = File.OpenRead(path))
        using (var br = new BinaryReader(fs))
        {
            fs.Seek(-4, SeekOrigin.End);
            int tableOffset = br.ReadInt32();
            fs.Seek(-4 - tableOffset, SeekOrigin.End);
            int tableSize = br.ReadInt32();
            long baseOffset = fs.Length - tableSize - tableOffset;
            uint count = br.ReadUInt32();
            for (uint i = 0; i < count; i++)
            {
                int nameSize = br.ReadInt32();
                string name = System.Text.Encoding.ASCII.GetString(br.ReadBytes(nameSize)).TrimEnd('\0');
                br.ReadInt32();
                var e = new DatEntry();
                e.Name = name; e.Flags = br.ReadInt32(); e.Size = br.ReadInt32();
                e.CompressedSize = br.ReadInt32(); e.Offset = br.ReadInt32();
                e.Archive = path; e.Base = baseOffset;
                list.Add(e);
            }
        }
        return list;
    }

    public static byte[] Extract(DatEntry e)
    {
        using (var fs = File.OpenRead(e.Archive))
        {
            fs.Seek(e.Base + e.Offset, SeekOrigin.Begin);
            if ((e.Flags & 2) != 0)
            {
                byte[] raw = new byte[e.CompressedSize];
                fs.Read(raw, 0, raw.Length);
                using (var ms = new MemoryStream(raw, 2, raw.Length - 2))
                using (var ds = new DeflateStream(ms, CompressionMode.Decompress))
                {
                    byte[] data = new byte[e.Size];
                    int read = 0;
                    while (read < e.Size) { int n = ds.Read(data, read, e.Size - read); if (n <= 0) break; read += n; }
                    return data;
                }
            }
            byte[] plain = new byte[e.Size];
            fs.Read(plain, 0, plain.Length);
            return plain;
        }
    }

    // Decodes an ART file and writes each frame (palette 0) as PNG named
    // <prefix>__r<rot>__f<frame>.png. Returns the number of frames written.
    public static int DecodeArt(byte[] b, string prefix, string outDir)
    {
        int flags = BitConverter.ToInt32(b, 0);
        int bpp = BitConverter.ToInt32(b, 8);
        if (bpp != 8) return 0;
        bool[] hasPal = new bool[4];
        for (int p = 0; p < 4; p++) hasPal[p] = BitConverter.ToInt32(b, 12 + 4 * p) != 0;
        int numFrames = BitConverter.ToInt32(b, 32);
        int pos = 132;
        int[] pal = null;
        for (int p = 0; p < 4; p++)
        {
            if (!hasPal[p]) continue;
            if (pal == null) { pal = new int[256]; for (int i = 0; i < 256; i++) pal[i] = BitConverter.ToInt32(b, pos + 4 * i); }
            pos += 1024;
        }
        if (pal == null || numFrames <= 0) return 0;

        int rotations = (flags & 1) != 0 ? 1 : 8;
        var w = new int[rotations, numFrames]; var h = new int[rotations, numFrames]; var size = new int[rotations, numFrames];
        for (int r = 0; r < rotations; r++)
            for (int f = 0; f < numFrames; f++)
            {
                w[r, f] = BitConverter.ToInt32(b, pos); h[r, f] = BitConverter.ToInt32(b, pos + 4); size[r, f] = BitConverter.ToInt32(b, pos + 8);
                pos += 28;
            }

        int written = 0;
        for (int r = 0; r < rotations; r++)
            for (int f = 0; f < numFrames; f++)
            {
                int fw = w[r, f], fh = h[r, f], ds = size[r, f];
                byte[] pix = new byte[Math.Max(fw * fh, 0)];
                if (ds == fw * fh) { Array.Copy(b, pos, pix, 0, ds); pos += ds; }
                else if (ds > 0)
                {
                    int end = pos + ds, k = 0;
                    while (pos < end)
                    {
                        int v = b[pos], len = v & 0x7F;
                        if ((v & 0x80) != 0) { Array.Copy(b, pos + 1, pix, k, len); pos += 1 + len; }
                        else { for (int j = 0; j < len; j++) pix[k + j] = b[pos + 1]; pos += 2; }
                        k += len;
                    }
                }
                if (fw <= 0 || fh <= 0) continue;
                if (rotations > 1 && r > 0) continue; // interface art: rotations repeat
                WritePng(pix, fw, fh, pal, Path.Combine(outDir, prefix + "__r" + r + "__f" + f + ".png"));
                written++;
            }
        return written;
    }

    static void WritePng(byte[] pix, int w, int h, int[] pal, string path)
    {
        int[] argb = new int[w * h];
        bool[] opaque = new bool[w * h];
        for (int i = 0; i < w * h; i++)
        {
            int c = pix[i];
            opaque[i] = c != 0;
            argb[i] = c != 0 ? (int)(0xFF000000u | ((uint)pal[c] & 0xFFFFFF)) : 0;
        }
        // Bleed opaque colors into transparent pixels (alpha stays 0) so the
        // upscaler sees no hard color edge at the silhouette.
        for (int pass = 0; pass < 6; pass++)
        {
            bool[] next = (bool[])opaque.Clone();
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                {
                    int i = y * w + x;
                    if (opaque[i]) continue;
                    int rs = 0, gs = 0, bs = 0, n = 0;
                    for (int dy = -1; dy <= 1; dy++)
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            int xx = x + dx, yy = y + dy;
                            if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                            int j = yy * w + xx;
                            if (!opaque[j]) continue;
                            rs += (argb[j] >> 16) & 0xFF; gs += (argb[j] >> 8) & 0xFF; bs += argb[j] & 0xFF; n++;
                        }
                    if (n > 0) { argb[i] = (int)(0x01000000u | (uint)((rs / n) << 16) | (uint)((gs / n) << 8) | (uint)(bs / n)); next[i] = true; }
                }
            opaque = next;
        }
        // Real-ESRGAN gets an opaque RGB image; transparency is restored later.
        using (var bmp = new Bitmap(w, h, PixelFormat.Format24bppRgb))
        {
            var data = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb);
            byte[] row = new byte[data.Stride];
            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    int c = argb[y * w + x];
                    row[x * 3] = (byte)(c & 0xFF); row[x * 3 + 1] = (byte)((c >> 8) & 0xFF); row[x * 3 + 2] = (byte)((c >> 16) & 0xFF);
                }
                Marshal.Copy(row, 0, data.Scan0 + y * data.Stride, data.Stride);
            }
            bmp.UnlockBits(data);
            bmp.Save(path, ImageFormat.Png);
        }
        // Alpha mask (1 byte per pixel) next to it.
        byte[] mask = new byte[w * h + 8];
        BitConverter.GetBytes(w).CopyTo(mask, 0); BitConverter.GetBytes(h).CopyTo(mask, 4);
        for (int i = 0; i < w * h; i++) mask[8 + i] = pix[i] != 0 ? (byte)255 : (byte)0;
        File.WriteAllBytes(path + ".mask", mask);
    }

    // Scales an upscaled frame to exactly 2x, applies the original mask
    // (nearest) and writes a 32-bit BMP with alpha (BITMAPV4 header).
    public static void Finish(string upscaledPng, string maskPath, string outBmp)
    {
        byte[] mask = File.ReadAllBytes(maskPath);
        int w = BitConverter.ToInt32(mask, 0), h = BitConverter.ToInt32(mask, 4);
        int W = w * 2, H = h * 2;
        using (var src = Image.FromFile(upscaledPng))
        using (var dst = new Bitmap(W, H, PixelFormat.Format32bppArgb))
        {
            using (var g = Graphics.FromImage(dst))
            {
                g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
                g.PixelOffsetMode = System.Drawing.Drawing2D.PixelOffsetMode.HighQuality;
                g.DrawImage(src, new Rectangle(0, 0, W, H));
            }
            var data = dst.LockBits(new Rectangle(0, 0, W, H), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
            int[] px = new int[W * H];
            for (int y = 0; y < H; y++) Marshal.Copy(data.Scan0 + y * data.Stride, px, y * W, W);
            dst.UnlockBits(data);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++)
                {
                    int i = y * W + x;
                    px[i] = mask[8 + (y / 2) * w + (x / 2)] != 0 ? (int)((uint)px[i] | 0xFF000000u) : 0;
                }
            WriteBmp32(px, W, H, outBmp);
        }
    }

    static void WriteBmp32(int[] px, int w, int h, string path)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        int headerSize = 14 + 108, imageSize = w * h * 4;
        using (var bw = new BinaryWriter(File.Create(path)))
        {
            bw.Write((ushort)0x4D42); bw.Write(headerSize + imageSize); bw.Write(0); bw.Write(headerSize);
            bw.Write(108); bw.Write(w); bw.Write(-h); bw.Write((ushort)1); bw.Write((ushort)32);
            bw.Write(3); bw.Write(imageSize); bw.Write(2835); bw.Write(2835); bw.Write(0); bw.Write(0);
            bw.Write(0x00FF0000); bw.Write(0x0000FF00); bw.Write(0x000000FF); bw.Write(unchecked((int)0xFF000000));
            bw.Write(0x73524742); for (int i = 0; i < 12; i++) bw.Write(0);
            foreach (int p in px) bw.Write(p);
        }
    }
}
'@

$inDir = Join-Path $WorkDir "in"
$upDir = Join-Path $WorkDir "up"
New-Item -ItemType Directory -Force $inDir, $upDir | Out-Null

# 1. Archives in load order (later wins).
$archives = @(Get-ChildItem $GameDir -File -Filter "arcanum*.dat" | Sort-Object Name)
$archives += @(Get-ChildItem (Join-Path $GameDir "modules") -File |
    Where-Object { $_.Name -like 'Arcanum.*' -and $_.Extension -match '^\.(dat|patch\d)$' } |
    Sort-Object { if ($_.Extension -ieq '.dat') { 0 } else { [int]($_.Extension.Substring(6)) + 1 } })

$latest = @{}
foreach ($a in $archives) {
    foreach ($e in [ArcanumHd]::ListDat($a.FullName)) {
        if ($e.Size -gt 0 -and $e.Name -like $Filter) { $latest[$e.Name.ToLower()] = $e }
    }
}
Write-Host "Interface art files: $($latest.Count)"

# 2. Decode.
if (-not $SkipUpscale) {
    Get-ChildItem $inDir -File | Remove-Item
    Get-ChildItem $upDir -File | Remove-Item
}
$frames = 0
foreach ($e in $latest.Values) {
    $prefix = ($e.Name -replace '\.art$', '' -replace '\\', '~')
    $frames += [ArcanumHd]::DecodeArt([ArcanumHd]::Extract($e), $prefix, $inDir)
}
Write-Host "Frames decoded: $frames"

# 3. Upscale (whole folder at once, on the GPU).
if (-not $SkipUpscale) {
    # Real-ESRGAN prints progress to stderr; judge it by its exit code only.
    $ErrorActionPreference = 'Continue'
    & $RealEsrgan -i $inDir -o $upDir -n $Model -s 4 -f png 2>&1 | Out-Null
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($code -ne 0) { throw "Real-ESRGAN failed ($code)" }
}

# 4. Finish into <game>\hd\.
$done = 0
foreach ($png in Get-ChildItem $inDir -Filter "*.png") {
    $up = Join-Path $upDir $png.Name
    if (-not (Test-Path $up)) { continue }
    if ($png.BaseName -notmatch '^(.*)__r(\d+)__f(\d+)$') { continue }
    $rel = $Matches[1] -replace '~', '\'
    $rot = [int]$Matches[2]; $frame = [int]$Matches[3]
    $name = if ($rot -gt 0) { "${rel}_r${rot}_f${frame}.bmp" } else { "${rel}_f${frame}.bmp" }
    [ArcanumHd]::Finish($up, "$($png.FullName).mask", (Join-Path $GameDir "hd\$name"))
    $done++
}
Write-Host "HD frames written: $done -> $(Join-Path $GameDir 'hd')"
