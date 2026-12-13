# Рисует иконку NativeWall (res\app.ico): тёмный скруглённый квадрат с «падающими» полосами.
param([string]$Out = "$PSScriptRoot\app.ico")
Add-Type -AssemblyName System.Drawing

function New-IconPng([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.Clear([System.Drawing.Color]::Transparent)
    $r = [math]::Max(2, [int]($s * 0.22))
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2; $m = $s - 1
    $path.AddArc(0, 0, $d, $d, 180, 90); $path.AddArc($m - $d, 0, $d, $d, 270, 90)
    $path.AddArc($m - $d, $m - $d, $d, $d, 0, 90); $path.AddArc(0, $m - $d, $d, $d, 90, 90); $path.CloseFigure()
    $bg = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.Point 0, 0), (New-Object System.Drawing.Point $s, $s),
        ([System.Drawing.Color]::FromArgb(255, 18, 26, 52)), ([System.Drawing.Color]::FromArgb(255, 4, 6, 14))
    $g.FillPath($bg, $path)
    $g.SetClip($path)
    $cols = @(@(0.22, 0.10, 0.62), @(0.42, 0.30, 0.88), @(0.62, 0.05, 0.50), @(0.80, 0.22, 0.74))
    foreach ($c in $cols) {
        $x = $s * $c[0]; $y0 = $s * $c[1]; $y1 = $s * $c[2]; $w = [math]::Max(1.5, $s * 0.085)
        $lg = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF $x, $y0), (New-Object System.Drawing.PointF $x, ($y1 + 0.01)),
            ([System.Drawing.Color]::FromArgb(0, 60, 255, 180)), ([System.Drawing.Color]::FromArgb(255, 60, 255, 180))
        $g.FillRectangle($lg, [float]($x - $w / 2), [float]$y0, [float]$w, [float]($y1 - $y0))
        $g.FillRectangle([System.Drawing.Brushes]::White, [float]($x - $w / 2), [float]($y1 - $w), [float]$w, [float]($w * 1.2))
    }
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    return , $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$pngs = foreach ($s in $sizes) { , (New-IconPng $s) }
$fs = [System.IO.File]::Create($Out)
$bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]; $b = if ($s -ge 256) { 0 } else { $s }
    $bw.Write([byte]$b); $bw.Write([byte]$b); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$pngs[$i].Length); $bw.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $bw.Write($p) }
$bw.Close()
