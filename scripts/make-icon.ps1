# Generates resources\lighttaskmgr.ico from code (rounded blue/indigo accent
# tile with a white pulse trace). Run once; the ico is committed as a binary
# resource. -PreviewPath writes a 256px PNG preview for visual checks.
param(
    [string]$OutPath = (Join-Path $PSScriptRoot '..\resources\lighttaskmgr.ico'),
    [string]$PreviewPath = ''
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function Add-Polyline([System.Drawing.Drawing2D.GraphicsPath]$path, [float[]]$x, [float[]]$y) {
    $pts = New-Object 'System.Drawing.PointF[]' $x.Count
    for ($i = 0; $i -lt $x.Count; $i++) {
        $pts[$i] = New-Object System.Drawing.PointF($x[$i], $y[$i])
    }
    $path.AddLines($pts)
}

function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $pad = [float]($size * 0.06)
    $rect = New-Object System.Drawing.RectangleF($pad, $pad, [float]($size - 2 * $pad), [float]($size - 2 * $pad))
    $radius = [float]($size * 0.22)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $radius * 2
    $path.AddArc($rect.X, $rect.Y, $d, $d, 180, 90)
    $path.AddArc($rect.Right - $d, $rect.Y, $d, $d, 270, 90)
    $path.AddArc($rect.Right - $d, $rect.Bottom - $d, $d, $d, 0, 90)
    $path.AddArc($rect.X, $rect.Bottom - $d, $d, $d, 90, 90)
    $path.CloseFigure()

    # Family tile: same rounded square as LightCleaner, distinct blue -> indigo gradient.
    $c1 = [System.Drawing.Color]::FromArgb(255, 18, 104, 220)
    $c2 = [System.Drawing.Color]::FromArgb(255, 84, 80, 224)
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect, $c1, $c2, [float]45)
    $g.FillPath($brush, $path)

    # White pulse trace (monitor / activity motif).
    $px = @(0.205, 0.345, 0.435, 0.540, 0.630, 0.690, 0.795)
    $py = @(0.570, 0.570, 0.330, 0.730, 0.455, 0.570, 0.570)
    for ($i = 0; $i -lt $px.Count; $i++) {
        $px[$i] = [float]($px[$i] * $size)
        $py[$i] = [float]($py[$i] * $size)
    }
    $trace = New-Object System.Drawing.Drawing2D.GraphicsPath
    Add-Polyline $trace $px $py
    $penWidth = [Math]::Max(1.4, [float]($size * 0.078))
    $pen = New-Object System.Drawing.Pen([System.Drawing.Color]::White, $penWidth)
    $pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $pen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawPath($pen, $trace)

    $pen.Dispose(); $trace.Dispose()
    $brush.Dispose(); $path.Dispose(); $g.Dispose()
    return $bmp
}

$sizes = @(16, 20, 24, 32, 40, 48, 64, 128, 256)
$pngs = @()
foreach ($s in $sizes) {
    $bmp = New-IconBitmap $s
    if ($PreviewPath -and $s -eq 256) {
        $prevDir = Split-Path -Parent $PreviewPath
        if ($prevDir -and -not (Test-Path $prevDir)) { New-Item -ItemType Directory -Force -Path $prevDir | Out-Null }
        $bmp.Save($PreviewPath, [System.Drawing.Imaging.ImageFormat]::Png)
    }
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngs += ,$ms.ToArray()
    $bmp.Dispose(); $ms.Dispose()
}

$outDir = Split-Path -Parent $OutPath
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$fs = [System.IO.File]::Create($OutPath)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]
    $bw.Write([byte]$(if ($s -ge 256) { 0 } else { $s }))
    $bw.Write([byte]$(if ($s -ge 256) { 0 } else { $s }))
    $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32)
    $bw.Write([uint32]$pngs[$i].Length)
    $bw.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($png in $pngs) { $bw.Write($png) }
$bw.Dispose(); $fs.Dispose()
Write-Host "wrote $OutPath ($((Get-Item $OutPath).Length) bytes)"
