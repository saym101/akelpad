# Generates 16x16 PNG-in-ICO diff icon: AkelFiles\ICO\Diff\compare.ico
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent $PSScriptRoot
$outDir = Join-Path $root 'AkelFiles\ICO\Diff'
New-Item -ItemType Directory -Force $outDir | Out-Null

$accent = [System.Drawing.Color]::FromArgb(255, 47, 93, 138)
$red = [System.Drawing.Color]::FromArgb(255, 200, 30, 30)
$green = [System.Drawing.Color]::FromArgb(255, 17, 99, 41)
$pen = New-Object System.Drawing.Pen($accent, 1.3)
$redPen = New-Object System.Drawing.Pen($red, 1.5)
$greenPen = New-Object System.Drawing.Pen($green, 1.5)

$bmp = New-Object System.Drawing.Bitmap(16, 16, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.Clear([System.Drawing.Color]::Transparent)

$g.DrawRectangle($pen, 1, 2, 6, 11)
$g.DrawRectangle($pen, 9, 2, 6, 11)
$g.DrawLine($redPen, 2, 5, 6, 5)
$g.DrawLine($redPen, 2, 8, 6, 8)
$g.DrawLine($redPen, 2, 11, 5, 11)
$g.DrawLine($greenPen, 10, 5, 14, 5)
$g.DrawLine($greenPen, 10, 8, 14, 8)
$g.DrawLine($greenPen, 10, 11, 13, 11)
$g.Dispose()

$ms = New-Object System.IO.MemoryStream
$bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
$png = $ms.ToArray()
$ms.Dispose()
$bmp.Dispose()

$path = Join-Path $outDir 'compare.ico'
$fs = [System.IO.File]::Create($path)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]1)
$bw.Write([byte]16); $bw.Write([byte]16); $bw.Write([byte]0); $bw.Write([byte]0)
$bw.Write([UInt16]1); $bw.Write([UInt16]32)
$bw.Write([UInt32]$png.Length); $bw.Write([UInt32]22)
$bw.Write($png)
$bw.Dispose(); $fs.Dispose()
Write-Output "Written $path"
