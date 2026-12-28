# Generates 16x16 PNG-in-ICO icons for Tools toolbar buttons:
#   AkelFiles\ICO\Tools\yaml.ico   - "Проверить YAML"
#   AkelFiles\ICO\Tools\lf.ico     - "Копировать с LF"
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root 'AkelFiles\ICO\Tools'
New-Item -ItemType Directory -Force $outDir | Out-Null

function Save-Ico([System.Drawing.Bitmap]$bmp, [string]$path) {
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $png = $ms.ToArray()
    $ms.Dispose()
    $fs = [System.IO.File]::Create($path)
    $bw = New-Object System.IO.BinaryWriter($fs)
    $bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]1)
    $bw.Write([byte]16); $bw.Write([byte]16); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([UInt16]1); $bw.Write([UInt16]32)
    $bw.Write([UInt32]$png.Length); $bw.Write([UInt32]22)
    $bw.Write($png)
    $bw.Dispose(); $fs.Dispose()
}

function New-Canvas {
    $bmp = New-Object System.Drawing.Bitmap(16, 16, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.Clear([System.Drawing.Color]::Transparent)
    return @($bmp, $g)
}

$accent = [System.Drawing.Color]::FromArgb(255, 47, 93, 138)
$accentLight = [System.Drawing.Color]::FromArgb(255, 216, 230, 245)
$green = [System.Drawing.Color]::FromArgb(255, 17, 130, 60)
$docPen = New-Object System.Drawing.Pen($accent, 1.3)
$greenPen = New-Object System.Drawing.Pen($green, 1.8)
$bluePen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 30, 100, 190), 1.6)
$docBrush = New-Object System.Drawing.SolidBrush($accentLight)

# --- yaml.ico: document with green check ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$g.FillRectangle($docBrush, 2, 1, 10, 14)
$g.DrawRectangle($docPen, 2, 1, 10, 14)
$g.DrawLine($docPen, 4, 5, 8, 5)
$g.DrawLine($docPen, 4, 8, 7, 8)
$g.DrawLine($greenPen, 7, 11, 9, 13)
$g.DrawLine($greenPen, 9, 13, 13, 8)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'yaml.ico')
$bmp.Dispose()

# --- lf.ico: document with newline (return) arrow ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$accentPen = New-Object System.Drawing.Pen($accent, 1.2)
$g.FillRectangle($docBrush, 2, 1, 10, 14)
$g.DrawRectangle($docPen, 2, 1, 10, 14)
$g.DrawLine($accentPen, 4, 4, 9, 4)
$g.DrawLine($bluePen, 10, 6, 10, 11)
$g.DrawLine($bluePen, 10, 11, 4, 11)
$g.DrawLine($bluePen, 4, 11, 6, 9)
$g.DrawLine($bluePen, 4, 11, 6, 13)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'lf.ico')
$bmp.Dispose()

# --- xml.ico: document with tree branches ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$nodeBrush = New-Object System.Drawing.SolidBrush($accent)
$g.FillRectangle($docBrush, 2, 1, 10, 14)
$g.DrawRectangle($docPen, 2, 1, 10, 14)
$g.DrawLine($bluePen, 5, 4, 5, 12)
$g.DrawLine($bluePen, 5, 5, 9, 5)
$g.DrawLine($bluePen, 5, 8, 9, 8)
$g.DrawLine($bluePen, 5, 11, 9, 11)
$g.FillRectangle($nodeBrush, 3, 3, 3, 3)
$g.FillRectangle($nodeBrush, 8, 4, 4, 3)
$g.FillRectangle($nodeBrush, 8, 7, 4, 3)
$g.FillRectangle($nodeBrush, 8, 10, 4, 3)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'xml.ico')
$bmp.Dispose()

Write-Output "Written $(Join-Path $outDir 'yaml.ico')"
Write-Output "Written $(Join-Path $outDir 'lf.ico')"
Write-Output "Written $(Join-Path $outDir 'xml.ico')"
