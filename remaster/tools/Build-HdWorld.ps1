<#
.SYNOPSIS
  Builds opt-in 2x HD world textures and portraits for Arcanum Remaster from YOUR OWN game files.
.DESCRIPTION
  Extracts art categories you choose (portraits, tiles, walls, scenery, critters) from the game's
  .dat archives, dilates transparent borders to prevent halos, upscales 4x on your GPU with an
  NCNN model (default: ultrasharp-4x; also supports high-fidelity-4x, remacri-4x, etc.), downscales
  cleanly to exact 2x with crisp restored transparency, and saves compact RGBA PNGs to `hd\`.

  Output is derived from the game's artwork: keep it local in `hd\`, never publish it.
  Every category can be toggled on/off independently in `remaster.ini` (`WorldHD`, `HdTiles`,
  `HdWalls`, `HdScenery`, `HdCritters`, `HdPortraits`).
.EXAMPLE
  .\Build-HdWorld.ps1 -GameDir "D:\ArcanumRemaster\game\Arcanum" -Categories portraits,tiles,walls,scenery -Model ultrasharp-4x
  .\Build-HdWorld.ps1 -GameDir "D:\ArcanumRemaster\game\Arcanum" -Categories portraits,tiles -Model high-fidelity-4x -Force
#>
param(
    [string] $GameDir = "D:\ArcanumRemaster\game\Arcanum",
    [string] $RealEsrgan = "D:\ArcanumRemaster\tools\realesrgan\app\realesrgan-ncnn-vulkan.exe",
    [string] $ModelsDir = "",
    [string] $Model = "ultrasharp-4x",
    [string] $PortraitModel = "",
    [string[]] $Categories = @("portraits", "tiles", "walls", "scenery"),
    [string] $NameFilter = "",
    [int] $MaxFiles = 0,
    [string] $WorkDir = (Join-Path $env:TEMP "arcanum-hd-world"),
    [switch] $Force
)

$ErrorActionPreference = 'Stop'
if (-not $ModelsDir) { $ModelsDir = Join-Path (Split-Path $RealEsrgan -Parent) "models" }
if (-not $PortraitModel) { $PortraitModel = $Model }

if (-not (Test-Path $RealEsrgan)) { throw "Upscaler binary not found: $RealEsrgan" }
foreach ($m in @($Model, $PortraitModel) | Select-Object -Unique) {
    if (-not (Test-Path (Join-Path $ModelsDir "$m.param")) -or -not (Test-Path (Join-Path $ModelsDir "$m.bin"))) {
        throw "Model '$m' (.param/.bin) not found in $ModelsDir"
    }
}

Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading.Tasks;

public static class ArcanumWorldHd
{
    public class DatEntry { public string Name; public int Flags, Size, CSize, Offset; public string Archive; public long Base; }

    public static List<DatEntry> ListDat(string path)
    {
        var list = new List<DatEntry>();
        using (var fs = File.OpenRead(path))
        using (var br = new BinaryReader(fs))
        {
            if (fs.Length < 12) return list;
            fs.Seek(-4, SeekOrigin.End);
            int tableOffset = br.ReadInt32();
            if (tableOffset <= 0 || tableOffset > fs.Length - 4) return list;
            fs.Seek(-4 - tableOffset, SeekOrigin.End);
            int tableSize = br.ReadInt32();
            long baseOffset = fs.Length - tableSize - tableOffset;
            uint count = br.ReadUInt32();
            for (uint i = 0; i < count; i++)
            {
                int nameSize = br.ReadInt32();
                string name = Encoding.ASCII.GetString(br.ReadBytes(nameSize)).TrimEnd('\0');
                br.ReadInt32();
                list.Add(new DatEntry {
                    Name = name, Flags = br.ReadInt32(), Size = br.ReadInt32(),
                    CSize = br.ReadInt32(), Offset = br.ReadInt32(),
                    Archive = path, Base = baseOffset
                });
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
                byte[] raw = new byte[e.CSize];
                fs.Read(raw, 0, raw.Length);
                using (var ms = new MemoryStream(raw, 2, raw.Length - 2))
                using (var ds = new DeflateStream(ms, CompressionMode.Decompress))
                {
                    byte[] data = new byte[e.Size];
                    int rd = 0;
                    while (rd < e.Size) { int n = ds.Read(data, rd, e.Size - rd); if (n <= 0) break; rd += n; }
                    return data;
                }
            }
            byte[] plain = new byte[e.Size];
            fs.Read(plain, 0, plain.Length);
            return plain;
        }
    }

    public class FrameJob
    {
        public string TempKey;
        public string FinalPath;
        public int OrigW, OrigH;
        public int PadW, PadH;
        public byte[] AlphaMask; // null for opaque BMPs (portraits)
    }

    // Decodes an .ART file (palette 0) into dilated RGB PNGs in workInDir for GPU upscaling.
    public static List<FrameJob> PrepareArt(byte[] b, string relArtPathNoExt, string hdRoot, string workInDir, bool force)
    {
        var jobs = new List<FrameJob>();
        if (b.Length < 132) return jobs;
        int flags = BitConverter.ToInt32(b, 0);
        int bpp = BitConverter.ToInt32(b, 8);
        if (bpp != 8) return jobs;
        int numFrames = BitConverter.ToInt32(b, 32);
        int pos = 132;
        int[] pal = null;
        for (int p = 0; p < 4; p++)
        {
            if (BitConverter.ToInt32(b, 12 + 4 * p) != 0)
            {
                if (pal == null)
                {
                    pal = new int[256];
                    for (int i = 0; i < 256; i++) pal[i] = BitConverter.ToInt32(b, pos + 4 * i);
                }
                pos += 1024;
            }
        }
        if (pal == null || numFrames <= 0) return jobs;

        int rots = (flags & 1) != 0 ? 1 : 8;
        int[,] w = new int[rots, numFrames];
        int[,] h = new int[rots, numFrames];
        int[,] sz = new int[rots, numFrames];
        for (int r = 0; r < rots; r++)
            for (int f = 0; f < numFrames; f++)
            {
                w[r, f] = BitConverter.ToInt32(b, pos);
                h[r, f] = BitConverter.ToInt32(b, pos + 4);
                sz[r, f] = BitConverter.ToInt32(b, pos + 8);
                pos += 28;
            }

        for (int r = 0; r < rots; r++)
        {
            for (int f = 0; f < numFrames; f++)
            {
                int fw = w[r, f], fh = h[r, f], ds = sz[r, f];
                if (fw <= 0 || fh <= 0 || ds <= 0) { pos += Math.Max(ds, 0); continue; }
                byte[] pix = new byte[fw * fh];
                if (ds == fw * fh)
                {
                    if (pos + ds <= b.Length) Array.Copy(b, pos, pix, 0, ds);
                    pos += ds;
                }
                else
                {
                    int end = Math.Min(pos + ds, b.Length), k = 0;
                    while (pos < end && k < pix.Length)
                    {
                        int v = b[pos], len = v & 0x7F;
                        if ((v & 0x80) != 0)
                        {
                            int take = Math.Min(len, Math.Min(pix.Length - k, end - (pos + 1)));
                            if (take > 0) Array.Copy(b, pos + 1, pix, k, take);
                            pos += 1 + len;
                        }
                        else
                        {
                            byte val = (pos + 1 < end) ? b[pos + 1] : (byte)0;
                            for (int j = 0; j < len && k + j < pix.Length; j++) pix[k + j] = val;
                            pos += 2;
                        }
                        k += len;
                    }
                }

                if (fw < 8 || fh < 8 || fw > 1024 || fh > 1024) continue;

                string suffix = (r > 0) ? ("_r" + r + "_f" + f + ".png") : ("_f" + f + ".png");
                string finalPath = Path.Combine(hdRoot, relArtPathNoExt + suffix);
                if (!force && File.Exists(finalPath)) continue;

                string safeKey = (relArtPathNoExt + suffix).Replace('\\', '_').Replace('/', '_');
                byte[] mask = new byte[fw * fh];
                int[] rgb = new int[fw * fh];
                bool anyOpaque = false;
                for (int i = 0; i < fw * fh; i++)
                {
                    byte idx = pix[i];
                    if (idx != 0) { mask[i] = 255; rgb[i] = pal[idx] & 0xFFFFFF; anyOpaque = true; }
                }
                if (!anyOpaque) continue;

                // Dilate opaque border colors 4 passes into transparent region so AI upscaler
                // never introduces black or green halos around sprite silhouettes.
                DilateRgb(rgb, mask, fw, fh, 4);

                // Pad to a multiple of 32 (min 32) so tiled NCNN inference (-t 256 / -t 128)
                // never produces tiny <16px remainder tiles that trigger VK_ERROR_DEVICE_LOST.
                int padW = Math.Max(32, ((fw + 31) / 32) * 32);
                int padH = Math.Max(32, ((fh + 31) / 32) * 32);
                WriteOpaquePng(rgb, fw, fh, padW, padH, Path.Combine(workInDir, safeKey));
                jobs.Add(new FrameJob { TempKey = safeKey, FinalPath = finalPath, OrigW = fw, OrigH = fh, PadW = padW, PadH = padH, AlphaMask = mask });
            }
        }
        return jobs;
    }

    static void DilateRgb(int[] rgb, byte[] mask, int w, int h, int passes)
    {
        byte[] curMask = (byte[])mask.Clone();
        byte[] nxtMask = new byte[w * h];
        int[] nxtRgb = new int[w * h];
        for (int pass = 0; pass < passes; pass++)
        {
            Array.Copy(rgb, nxtRgb, rgb.Length);
            Array.Copy(curMask, nxtMask, curMask.Length);
            bool changed = false;
            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    int idx = y * w + x;
                    if (curMask[idx] != 0) continue;
                    int sr = 0, sg = 0, sb = 0, cnt = 0;
                    for (int dy = -1; dy <= 1; dy++)
                    {
                        int ny = y + dy; if (ny < 0 || ny >= h) continue;
                        for (int dx = -1; dx <= 1; dx++)
                        {
                            int nx = x + dx; if (nx < 0 || nx >= w) continue;
                            int ni = ny * w + nx;
                            if (curMask[ni] != 0)
                            {
                                int c = rgb[ni];
                                sr += (c >> 16) & 255; sg += (c >> 8) & 255; sb += c & 255; cnt++;
                            }
                        }
                    }
                    if (cnt > 0)
                    {
                        nxtRgb[idx] = ((sr / cnt) << 16) | ((sg / cnt) << 8) | (sb / cnt);
                        nxtMask[idx] = 255;
                        changed = true;
                    }
                }
            }
            Array.Copy(nxtRgb, rgb, rgb.Length);
            Array.Copy(nxtMask, curMask, curMask.Length);
            if (!changed) break;
        }
    }

    static void WriteOpaquePng(int[] rgb, int w, int h, int padW, int padH, string path)
    {
        int[] argb = new int[padW * padH];
        for (int y = 0; y < padH; y++)
        {
            int sy = Math.Min(y, h - 1);
            for (int x = 0; x < padW; x++)
            {
                int sx = Math.Min(x, w - 1);
                argb[y * padW + x] = unchecked((int)0xFF000000) | (rgb[sy * w + sx] & 0xFFFFFF);
            }
        }
        using (var bmp = new Bitmap(padW, padH, PixelFormat.Format32bppArgb))
        {
            var bd = bmp.LockBits(new Rectangle(0, 0, padW, padH), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            Marshal.Copy(argb, 0, bd.Scan0, argb.Length);
            bmp.UnlockBits(bd);
            bmp.Save(path, ImageFormat.Png);
        }
    }

    // Downscales 4x upscaled PNGs to exact 2x (cropping any min-size padding) and applies crisp restored alpha mask in parallel.
    public static int FinalizeJobs(List<FrameJob> jobs, string workOutDir)
    {
        int done = 0;
        Parallel.ForEach(jobs, job =>
        {
            string upPath = Path.Combine(workOutDir, job.TempKey);
            if (!File.Exists(upPath)) return;

            int dw = job.OrigW * 2, dh = job.OrigH * 2;
            string dir = Path.GetDirectoryName(job.FinalPath);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);

            using (var src = new Bitmap(upPath))
            using (var dst = new Bitmap(dw, dh, PixelFormat.Format32bppArgb))
            {
                int srcCropW = Math.Min(src.Width, job.OrigW * 4);
                int srcCropH = Math.Min(src.Height, job.OrigH * 4);
                using (var g = Graphics.FromImage(dst))
                {
                    g.InterpolationMode = InterpolationMode.HighQualityBicubic;
                    g.PixelOffsetMode = PixelOffsetMode.HighQuality;
                    g.SmoothingMode = SmoothingMode.HighQuality;
                    g.DrawImage(src, new Rectangle(0, 0, dw, dh), new Rectangle(0, 0, srcCropW, srcCropH), GraphicsUnit.Pixel);
                }

                if (job.AlphaMask != null)
                {
                    // Upscale 1x alpha mask with bilinear smoothing + crisp S-curve so edges
                    // stay clean without jagged stair-stepping or dark halo bleed.
                    var bd = dst.LockBits(new Rectangle(0, 0, dw, dh), ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
                    int[] px = new int[dw * dh];
                    Marshal.Copy(bd.Scan0, px, 0, px.Length);
                    int sw = job.OrigW, sh = job.OrigH;
                    byte[] m = job.AlphaMask;
                    for (int y = 0; y < dh; y++)
                    {
                        float fy = (y + 0.5f) * 0.5f - 0.5f;
                        int y0 = Math.Max(0, Math.Min(sh - 1, (int)Math.Floor(fy)));
                        int y1 = Math.Max(0, Math.Min(sh - 1, y0 + 1));
                        float wy = Math.Max(0f, Math.Min(1f, fy - y0));
                        for (int x = 0; x < dw; x++)
                        {
                            float fx = (x + 0.5f) * 0.5f - 0.5f;
                            int x0 = Math.Max(0, Math.Min(sw - 1, (int)Math.Floor(fx)));
                            int x1 = Math.Max(0, Math.Min(sw - 1, x0 + 1));
                            float wx = Math.Max(0f, Math.Min(1f, fx - x0));
                            float a00 = m[y0 * sw + x0], a10 = m[y0 * sw + x1];
                            float a01 = m[y1 * sw + x0], a11 = m[y1 * sw + x1];
                            float a = (a00 * (1 - wx) + a10 * wx) * (1 - wy) + (a01 * (1 - wx) + a11 * wx) * wy;
                            // Sharpen alpha edge slightly (0..255 -> crisp anti-aliased alpha).
                            float t = Math.Max(0f, Math.Min(1f, (a / 255f - 0.25f) * 2.0f));
                            int ai = (int)(t * 255f + 0.5f);
                            int i = y * dw + x;
                            px[i] = (ai == 0) ? 0 : ((ai << 24) | (px[i] & 0xFFFFFF));
                        }
                    }
                    Marshal.Copy(px, 0, bd.Scan0, px.Length);
                    dst.UnlockBits(bd);
                }

                dst.Save(job.FinalPath, ImageFormat.Png);
                System.Threading.Interlocked.Increment(ref done);
            }
        });
        return done;
    }
}
'@

# Collect all .dat files in Arcanum override order (newest wins).
$dats = @()
$dats += Get-ChildItem $GameDir -Filter "Arcanum*.dat" | Sort-Object Name
$modDir = Join-Path $GameDir "modules\Arcanum"
if (Test-Path $modDir) {
    $dats += Get-ChildItem $modDir -Filter "*.dat" | Sort-Object Name
    $dats += Get-ChildItem $modDir -Filter "*.PATCH*" | Sort-Object Name
}

Write-Host "Scanning $($dats.Count) .dat archives..."
$byName = @{}
foreach ($dat in $dats) {
    foreach ($e in [ArcanumWorldHd]::ListDat($dat.FullName)) {
        $byName[$e.Name.ToLowerInvariant()] = $e
    }
}

$hdRoot = Join-Path $GameDir "hd"
New-Item -ItemType Directory -Force $hdRoot | Out-Null

# Map category names to regex patterns (editor-only `facade` is excluded).
$catRegex = @{
    "portraits" = '^portrait\\.*\.bmp$'
    "tiles"     = '^art\\tile\\.*\.art$'
    "walls"     = '^art\\(wall|portal|roof)\\.*\.art$'
    "scenery"   = '^art\\(scenery|container)\\.*\.art$'
    "critters"  = '^art\\(critter|monster|unique_npc)\\.*\.art$'
}

$Categories = @($Categories | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
foreach ($cat in $Categories) {
    $c = $cat.ToLowerInvariant()
    if (-not $catRegex.ContainsKey($c)) { Write-Warning "Unknown category '$cat' (valid: portraits, tiles, walls, scenery, critters)"; continue }
    $rx = $catRegex[$c]
    $entries = $byName.Values | Where-Object { $_.Name -imatch $rx } | Sort-Object Name
    if ($NameFilter) { $entries = $entries | Where-Object { $_.Name -ilike $NameFilter } }
    if ($MaxFiles -gt 0) { $entries = $entries | Select-Object -First $MaxFiles }

    $catModel = if ($c -eq "portraits") { $PortraitModel } else { $Model }
    $inDir  = Join-Path $WorkDir "$c\in"
    $outDir = Join-Path $WorkDir "$c\out"
    if (Test-Path (Join-Path $WorkDir $c)) { Remove-Item (Join-Path $WorkDir $c) -Recurse -Force }
    New-Item -ItemType Directory -Force $inDir, $outDir | Out-Null

    Write-Host "`n[$c] Preparing $($entries.Count) archive entries (model: $catModel)..."
    $jobs = New-Object System.Collections.Generic.List[ArcanumWorldHd+FrameJob]

    foreach ($e in $entries) {
        $data = [ArcanumWorldHd]::Extract($e)
        if ($c -eq "portraits") {
            $relNoExt = $e.Name -replace '\.bmp$', ''
            $finalPath = Join-Path $hdRoot ($relNoExt + ".png")
            if (-not $Force -and (Test-Path $finalPath)) { continue }
            try {
                $ms = New-Object System.IO.MemoryStream(,$data)
                $img = [System.Drawing.Image]::FromStream($ms)
                $safeKey = ($relNoExt + ".png").Replace('\', '_').Replace('/', '_')
                $img.Save((Join-Path $inDir $safeKey), [System.Drawing.Imaging.ImageFormat]::Png)
                $j = New-Object ArcanumWorldHd+FrameJob
                $j.TempKey = $safeKey; $j.FinalPath = $finalPath; $j.OrigW = $img.Width; $j.OrigH = $img.Height; $j.AlphaMask = $null
                $jobs.Add($j)
                $img.Dispose(); $ms.Dispose()
            } catch {}
        } else {
            $relNoExt = $e.Name -replace '\.art$', ''
            $artJobs = [ArcanumWorldHd]::PrepareArt($data, $relNoExt, $hdRoot, $inDir, [bool]$Force)
            foreach ($aj in $artJobs) { $jobs.Add($aj) }
        }
    }

    if ($jobs.Count -eq 0) {
        Write-Host "[$c] Nothing new to upscale (all outputs already exist; pass -Force to rebuild)."
        continue
    }

    # Process in 250-frame chunks with safe single-queue tiling (`-t 128 -j 1:1:2`) to prevent
    # Windows WDDM GPU TDR / vkQueueSubmit device-lost errors on large sprites.
    $chunkSize = 250
    $total = $jobs.Count
    $doneTotal = 0
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    for ($offset = 0; $offset -lt $total; $offset += $chunkSize) {
        $take = [Math]::Min($chunkSize, $total - $offset)
        $chunkIn  = Join-Path $WorkDir "$c\c_in"
        $chunkOut = Join-Path $WorkDir "$c\c_out"
        $errLog   = Join-Path $WorkDir "$c\vk_err.log"
        if (Test-Path $chunkIn)  { Remove-Item $chunkIn  -Recurse -Force }
        if (Test-Path $chunkOut) { Remove-Item $chunkOut -Recurse -Force }
        New-Item -ItemType Directory -Force $chunkIn, $chunkOut | Out-Null

        $chunkJobs = New-Object System.Collections.Generic.List[ArcanumWorldHd+FrameJob]
        for ($k = 0; $k -lt $take; $k++) {
            $jb = $jobs[$offset + $k]
            Move-Item (Join-Path $inDir $jb.TempKey) (Join-Path $chunkIn $jb.TempKey)
            $chunkJobs.Add($jb)
        }

        Write-Host "[$c] Upscaling chunk $($offset + 1)..$($offset + $take) / $total with $catModel..."
        # Use `-t 256 -j 1:1:2` (paired with 32px-multiple padding above, every remainder tile
        # is >= 32px so NCNN never hits sliver-tile crashes or WDDM 2s TDR on large sprites).
        $tileArg = "256"
        $threadArg = "1:1:2"
        $ok = $false
        for ($attempt = 1; $attempt -le 2; $attempt++) {
            if (Test-Path $errLog) { Remove-Item $errLog -Force }
            $proc = Start-Process -FilePath $RealEsrgan -ArgumentList @("-i", $chunkIn, "-o", $chunkOut, "-m", $ModelsDir, "-n", $catModel, "-s", "4", "-t", $tileArg, "-f", "png", "-j", $threadArg) -NoNewWindow -Wait -PassThru -RedirectStandardError $errLog
            $errText = if (Test-Path $errLog) { Get-Content $errLog -Raw -ErrorAction SilentlyContinue } else { "" }
            $vkFail = ($errText -match 'vkWaitForFences|vkQueueSubmit')
            if ($proc.ExitCode -eq 0 -and -not $vkFail) {
                $ok = $true
                break
            }
            Write-Warning "[$c] Vulkan error on chunk $offset (attempt $attempt); retrying with -t 128 -j 1:1:1..."
            if (Test-Path $chunkOut) { Remove-Item $chunkOut -Recurse -Force }
            New-Item -ItemType Directory -Force $chunkOut | Out-Null
            $tileArg = "128"
            $threadArg = "1:1:1"
        }
        if (-not $ok) { throw "realesrgan-ncnn-vulkan failed with Vulkan error on category $c chunk $offset" }

        $doneTotal += [ArcanumWorldHd]::FinalizeJobs($chunkJobs, $chunkOut)
        Remove-Item $chunkIn, $chunkOut -Recurse -Force -ErrorAction SilentlyContinue
    }
    Write-Host "[$c] Completed $doneTotal / $total HD textures -> $hdRoot (total $([Math]::Round($sw.Elapsed.TotalSeconds, 1))s)."
    Remove-Item (Join-Path $WorkDir $c) -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Host "`nAll requested categories complete!"
