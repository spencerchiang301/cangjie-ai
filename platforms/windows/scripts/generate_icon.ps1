# Generates crisp multi-size Windows .ico files for CangJie AI:
#   - resources/cangjie.ico     (App & installer icon: Fluent blue tile + "倉")
#   - resources/cangjie_zh.ico  (Taskbar IME indicator: Chinese mode "倉")
#   - resources/cangjie_en.ico  (Taskbar IME indicator: English mode "英")
param(
    [string]$OutDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "resources")
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing

if (-not (Test-Path $OutDir)) {
    New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
}

function New-RoundedRectPath {
    param([float]$X, [float]$Y, [float]$W, [float]$H, [float]$R)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $R * 2.0
    if ($d -le 0) {
        $path.AddRectangle([System.Drawing.RectangleF]::new($X, $Y, $W, $H))
        return $path
    }
    $path.AddArc($X, $Y, $d, $d, 180, 90)
    $path.AddArc($X + $W - $d, $Y, $d, $d, 270, 90)
    $path.AddArc($X + $W - $d, $Y + $H - $d, $d, $d, 0, 90)
    $path.AddArc($X, $Y + $H - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    return $path
}

function Render-GlyphPng {
    param(
        [int]$Size,
        [string]$Glyph,
        [System.Drawing.Color]$BgTop,
        [System.Drawing.Color]$BgBottom,
        [System.Drawing.Color]$FgColor
    )
    $bmp = New-Object System.Drawing.Bitmap($Size, $Size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.Clear([System.Drawing.Color]::Transparent)

    $margin = [math]::Max(1.0, $Size * 0.06)
    $box = $Size - ($margin * 2.0)
    $radius = $Size * 0.22
    $rectF = [System.Drawing.RectangleF]::new($margin, $margin, $box, $box)
    $path = New-RoundedRectPath -X $margin -Y $margin -W $box -H $box -R $radius

    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        $rectF, $BgTop, $BgBottom, [System.Drawing.Drawing2D.LinearGradientMode]::Vertical
    )
    $g.FillPath($brush, $path)
    $brush.Dispose()
    $path.Dispose()

    $fontSize = $Size * 0.56
    $fontFamily = "Microsoft JhengHei UI"
    try {
        $font = New-Object System.Drawing.Font($fontFamily, $fontSize, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)
    } catch {
        $font = New-Object System.Drawing.Font("Segoe UI", $fontSize, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)
    }

    $sf = New-Object System.Drawing.StringFormat
    $sf.Alignment = [System.Drawing.StringAlignment]::Center
    $sf.LineAlignment = [System.Drawing.StringAlignment]::Center

    $fgBrush = New-Object System.Drawing.SolidBrush($FgColor)
    $textRect = [System.Drawing.RectangleF]::new(0, $Size * 0.03, $Size, $Size)
    $g.DrawString($Glyph, $font, $fgBrush, $textRect, $sf)

    $fgBrush.Dispose()
    $sf.Dispose()
    $font.Dispose()
    $g.Dispose()

    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $bytes = $ms.ToArray()
    $ms.Dispose()
    return ,$bytes
}

function Write-IcoFile {
    param(
        [string]$Path,
        [int[]]$Sizes,
        [string]$Glyph,
        [System.Drawing.Color]$BgTop,
        [System.Drawing.Color]$BgBottom,
        [System.Drawing.Color]$FgColor
    )
    $images = @()
    foreach ($s in $Sizes) {
        $png = Render-GlyphPng -Size $s -Glyph $Glyph -BgTop $BgTop -BgBottom $BgBottom -FgColor $FgColor
        $images += ,@($s, $png)
    }

    $fs = [System.IO.File]::Create($Path)
    $bw = New-Object System.IO.BinaryWriter($fs)

    # ICONDIR header (6 bytes)
    $bw.Write([uint16]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]$images.Count)

    $offset = 6 + (16 * $images.Count)
    foreach ($entry in $images) {
        $s = [int]$entry[0]
        $png = [byte[]]$entry[1]
        $dim = if ($s -ge 256) { [byte]0 } else { [byte]$s }
        $bw.Write($dim)              # width
        $bw.Write($dim)              # height
        $bw.Write([byte]0)           # color count
        $bw.Write([byte]0)           # reserved
        $bw.Write([uint16]1)         # planes
        $bw.Write([uint16]32)        # bit count
        $bw.Write([uint32]$png.Length)
        $bw.Write([uint32]$offset)
        $offset += $png.Length
    }

    foreach ($entry in $images) {
        $png = [byte[]]$entry[1]
        $bw.Write($png)
    }

    $bw.Flush()
    $bw.Dispose()
    $fs.Dispose()
    Write-Host "Generated $Path"
}

$blueTop    = [System.Drawing.Color]::FromArgb(255, 0, 120, 212)
$blueBottom = [System.Drawing.Color]::FromArgb(255, 0, 84, 166)
$grayTop    = [System.Drawing.Color]::FromArgb(255, 92, 96, 104)
$grayBottom = [System.Drawing.Color]::FromArgb(255, 64, 68, 74)
$white      = [System.Drawing.Color]::White

Write-IcoFile -Path (Join-Path $OutDir "cangjie.ico") `
    -Sizes @(16, 24, 32, 48, 64, 256) -Glyph "倉" `
    -BgTop $blueTop -BgBottom $blueBottom -FgColor $white

Write-IcoFile -Path (Join-Path $OutDir "cangjie_zh.ico") `
    -Sizes @(16, 24, 32, 48) -Glyph "倉" `
    -BgTop $blueTop -BgBottom $blueBottom -FgColor $white

Write-IcoFile -Path (Join-Path $OutDir "cangjie_en.ico") `
    -Sizes @(16, 24, 32, 48) -Glyph "英" `
    -BgTop $grayTop -BgBottom $grayBottom -FgColor $white
