# Draws the app icon, the work/rest dial, at each size and packs them into src\gymclock.ico, with docs\icon\icon.png
# (256 px) for the README. It only needs Windows PowerShell. Run it again after changing the drawing:
#   powershell -NoProfile -ExecutionPolicy Bypass -File docs\icon\make-icon.ps1
# Drawn on a 64-unit grid: a black rounded tile; a ring, about two-thirds work red and one-third rest green; one white
# hand to 12. Colours are main.cpp's WORK, REST and FG. Small sizes get a thicker ring and hand, and no gaps, so they
# stay sharp.
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$red = [Drawing.Color]::FromArgb(0xFF, 0x5A, 0x52)
$green = [Drawing.Color]::FromArgb(0x3D, 0xDC, 0x84)
$white = [Drawing.Color]::FromArgb(0xF2, 0xF5, 0xF6)

function Draw-Dial([int]$s) {
    $k = $s / 64.0
    if ($s -le 20) { $ring = 11; $gap = 0; $hand = 7; $dot = 5.5 }
    elseif ($s -le 32) { $ring = 9; $gap = 8; $hand = 5.5; $dot = 4.5 }
    else { $ring = 7; $gap = 10.5; $hand = 4; $dot = 3.5 }
    $bmp = New-Object Drawing.Bitmap $s, $s, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.ScaleTransform($k, $k)
    # the tile: a square with corners of radius 14
    $p = New-Object Drawing.Drawing2D.GraphicsPath
    $d = 28
    $p.AddArc(0, 0, $d, $d, 180, 90); $p.AddArc(64 - $d, 0, $d, $d, 270, 90)
    $p.AddArc(64 - $d, 64 - $d, $d, $d, 0, 90); $p.AddArc(0, 64 - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    $g.FillPath([Drawing.Brushes]::Black, $p)
    # the ring, radius 22 from the middle: work from 12 o'clock for two-thirds of the way round, then rest
    $work = 240 - $gap
    $g.DrawArc((New-Object Drawing.Pen $red, $ring), 10, 10, 44, 44, -90, $work)
    $g.DrawArc((New-Object Drawing.Pen $green, $ring), 10, 10, 44, 44, -90 + 240, 120 - $gap)
    # the hand, to 12, and the dot it turns on
    $pen = New-Object Drawing.Pen $white, $hand
    $pen.StartCap = $pen.EndCap = [Drawing.Drawing2D.LineCap]::Round
    $g.DrawLine($pen, 32, 32, 32, 17)
    $g.FillEllipse((New-Object Drawing.SolidBrush $white), 32 - $dot, 32 - $dot, 2 * $dot, 2 * $dot)
    $g.Dispose()
    $ms = New-Object IO.MemoryStream
    if ($s -ge 256) { $bmp.Save($ms, [Drawing.Imaging.ImageFormat]::Png) }
    else {  # a 32-bit bitmap, as most icon readers expect below 256: header, BGRA rows bottom-up, empty AND mask
        $w = New-Object IO.BinaryWriter $ms
        $w.Write([uint32]40); $w.Write([int32]$s); $w.Write([int32](2 * $s)); $w.Write([uint16]1); $w.Write([uint16]32)
        $w.Write([uint32]0); $w.Write([uint32]($s * $s * 4)); $w.Write([int32]0); $w.Write([int32]0); $w.Write([uint32]0); $w.Write([uint32]0)
        $data = $bmp.LockBits((New-Object Drawing.Rectangle 0, 0, $s, $s), 'ReadOnly', ([Drawing.Imaging.PixelFormat]::Format32bppArgb))
        $px = New-Object byte[] ($data.Stride * $s)
        [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $px, 0, $px.Length)
        $bmp.UnlockBits($data)
        for ($y = $s - 1; $y -ge 0; $y--) { $w.Write($px, $y * $data.Stride, $s * 4) }
        $w.Write((New-Object byte[] ([Math]::Ceiling($s / 32) * 4 * $s)))
        $w.Flush()
    }
    $bmp.Dispose()
    return , $ms.ToArray()
}

# An .ico with each size drawn on its own; 256 px is stored as a PNG.
$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$pngs = foreach ($s in $sizes) { , (Draw-Dial $s) }
$ms = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter $ms
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $b = [byte]($sizes[$i] % 256)  # 256 is written as 0
    $w.Write($b); $w.Write($b); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([uint16]1); $w.Write([uint16]32); $w.Write([uint32]$pngs[$i].Length); $w.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($png in $pngs) { $w.Write($png) }
$w.Flush()
[IO.File]::WriteAllBytes((Join-Path $root 'src\gymclock.ico'), $ms.ToArray())
[IO.File]::WriteAllBytes((Join-Path $PSScriptRoot 'icon.png'), $pngs[-1])
"Wrote src\gymclock.ico ($($sizes -join ', ') px) and docs\icon\icon.png"
