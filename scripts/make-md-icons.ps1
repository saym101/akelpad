# Generates 16x16 PNG-in-ICO icons for the Markdown formatting toolbar.
# Output: AkelFiles\ICO\Markdown\*.ico
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root 'AkelFiles\ICO\Markdown'
New-Item -ItemType Directory -Force $outDir | Out-Null

$accent = [System.Drawing.Color]::FromArgb(255, 47, 93, 138)
$brush = New-Object System.Drawing.SolidBrush($accent)
$pen = New-Object System.Drawing.Pen($accent, 1.6)
$fSegoeBold = New-Object System.Drawing.Font('Segoe UI', 12, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)
$fSegoeBoldItalic = New-Object System.Drawing.Font('Segoe UI', 12, ([System.Drawing.FontStyle]::Bold -bor [System.Drawing.FontStyle]::Italic), [System.Drawing.GraphicsUnit]::Pixel)
$fMono = New-Object System.Drawing.Font('Consolas', 10, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)
$fMonoSmall = New-Object System.Drawing.Font('Consolas', 9, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)

function Draw-Text($g, $text, $font, $dy = 0) {
    $sf = New-Object System.Drawing.StringFormat
    $sf.Alignment = [System.Drawing.StringAlignment]::Center
    $sf.LineAlignment = [System.Drawing.StringAlignment]::Center
    $rect = New-Object System.Drawing.RectangleF(0, $dy, 16, 16)
    $g.DrawString($text, $font, $brush, $rect, $sf)
}

function New-MdIcon([string]$name, [scriptblock]$draw) {
    $bmp = New-Object System.Drawing.Bitmap(16, 16, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.Clear([System.Drawing.Color]::Transparent)
    & $draw $g
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $png = $ms.ToArray()
    $ms.Dispose()
    $bmp.Dispose()

    $path = Join-Path $outDir ($name + '.ico')
    $fs = [System.IO.File]::Create($path)
    $bw = New-Object System.IO.BinaryWriter($fs)
    $bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]1)
    $bw.Write([byte]16); $bw.Write([byte]16); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([UInt16]1); $bw.Write([UInt16]32)
    $bw.Write([UInt32]$png.Length); $bw.Write([UInt32]22)
    $bw.Write($png)
    $bw.Dispose(); $fs.Dispose()
}

New-MdIcon 'bold' { param($g) Draw-Text $g 'B' $fSegoeBold }
New-MdIcon 'italic' { param($g) Draw-Text $g 'I' $fSegoeBoldItalic }
New-MdIcon 'strike' {
    param($g)
    Draw-Text $g 'S' $fSegoeBold -1
    $g.DrawLine($pen, 2, 8, 14, 8)
}
New-MdIcon 'code' { param($g) Draw-Text $g '<>' $fMono }
New-MdIcon 'codeblock' { param($g) Draw-Text $g '```' $fMonoSmall -1 }
New-MdIcon 'h1' { param($g) Draw-Text $g 'H1' $fMono }
New-MdIcon 'h2' { param($g) Draw-Text $g 'H2' $fMono }
New-MdIcon 'h3' { param($g) Draw-Text $g 'H3' $fMono }
New-MdIcon 'ul' {
    param($g)
    $dot = New-Object System.Drawing.SolidBrush($accent)
    foreach ($y in 4, 8, 12) {
        $g.FillEllipse($dot, 2, $y - 1, 2.6, 2.6)
        $g.DrawLine($pen, 6.5, $y, 14, $y)
    }
}
New-MdIcon 'ol' { param($g) Draw-Text $g '1.' $fMono }
New-MdIcon 'quote' {
    param($g)
    $g.DrawLine($pen, 4, 3, 4, 13)
    $g.DrawLine($pen, 7, 5, 13, 5)
    $g.DrawLine($pen, 7, 8, 12, 8)
    $g.DrawLine($pen, 7, 11, 13, 11)
}
New-MdIcon 'link' { param($g) Draw-Text $g 'URL' $fMonoSmall }
New-MdIcon 'table' {
    param($g)
    $g.DrawRectangle($pen, 2, 3, 12, 10)
    $g.DrawLine($pen, 2, 6, 14, 6)
    $g.DrawLine($pen, 8, 3, 8, 13)
}
New-MdIcon 'hr' { param($g) $g.DrawLine($pen, 2, 8, 14, 8) }
New-MdIcon 'preview' {
    param($g)
    $light = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 198, 220, 244))
    $g.FillRectangle($light, 2, 3, 5, 10)
    $light.Dispose()
    $g.DrawRectangle($pen, 2, 3, 12, 10)
    $g.DrawLine($pen, 7, 3, 7, 13)
    $thin = New-Object System.Drawing.Pen($accent, 1.2)
    $g.DrawLine($thin, 9, 6, 12, 6)
    $g.DrawLine($thin, 9, 9, 12, 9)
    $g.DrawLine($thin, 4, 6, 5, 6)
    $g.DrawLine($thin, 4, 9, 5, 9)
    $thin.Dispose()
}

Write-Host "Icons written to ${outDir}: $((Get-ChildItem $outDir -Filter *.ico).Count)"
