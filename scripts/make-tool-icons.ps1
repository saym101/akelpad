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

# --- run.ico: document with external-open arrow ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$g.FillRectangle($docBrush, 2, 2, 9, 12)
$g.DrawRectangle($docPen, 2, 2, 9, 12)
$g.DrawLine($bluePen, 5, 5, 8, 5)
$g.DrawLine($bluePen, 5, 8, 8, 8)
$arrowPen = New-Object System.Drawing.Pen($green, 1.8)
$g.DrawLine($arrowPen, 8, 12, 13, 7)
$g.DrawLine($arrowPen, 9, 7, 13, 7)
$g.DrawLine($arrowPen, 13, 7, 13, 11)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'run.ico')
$bmp.Dispose()

# --- missing.ico: red dot for a tab whose file doesn't exist ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$redBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 220, 38, 38))
$whitePen = New-Object System.Drawing.Pen([System.Drawing.Color]::White, 1.4)
$g.FillEllipse($redBrush, 2, 2, 12, 12)
$g.DrawEllipse($docPen, 2, 2, 12, 12)
$g.DrawLine($whitePen, 8, 5, 8, 9)
$g.DrawLine($whitePen, 8, 11, 8, 12)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'missing.ico')
$bmp.Dispose()

# --- project.ico: folder with blue plus ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$folderBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 245, 190, 70))
$g.FillRectangle($folderBrush, 1, 4, 14, 10)
$g.DrawRectangle($docPen, 1, 4, 14, 10)
$g.FillRectangle($folderBrush, 1, 2, 6, 3)
$g.DrawRectangle($docPen, 1, 2, 6, 3)
$g.DrawLine($bluePen, 9, 7, 13, 7)
$g.DrawLine($bluePen, 11, 5, 11, 12)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'project.ico')
$bmp.Dispose()

# --- unlinked.ico: file page with amber dot ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$g.FillRectangle($docBrush, 2, 1, 9, 12)
$g.DrawRectangle($docPen, 2, 1, 9, 12)
$amberBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 217, 119, 6))
$g.FillEllipse($amberBrush, 8, 8, 7, 7)
$g.DrawEllipse($docPen, 8, 8, 7, 7)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'unlinked.ico')
$bmp.Dispose()

# --- table.ico: small grid table ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$gridPen = New-Object System.Drawing.Pen($accent, 1.2)
$g.FillRectangle($docBrush, 1, 2, 14, 12)
$g.DrawRectangle($gridPen, 1, 2, 14, 12)
$g.DrawLine($gridPen, 1, 6, 15, 6)
$g.DrawLine($gridPen, 1, 10, 15, 10)
$g.DrawLine($gridPen, 6, 2, 6, 14)
$g.DrawLine($gridPen, 11, 2, 11, 14)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'table.ico')
$bmp.Dispose()

# --- align.ico: columns of aligned text ---
$c = New-Canvas; $bmp = $c[0]; $g = $c[1]
$lineBrush = New-Object System.Drawing.SolidBrush($accent)
$g.FillRectangle($lineBrush, 1, 3, 5, 2); $g.FillRectangle($lineBrush, 8, 3, 4, 2); $g.FillRectangle($lineBrush, 14, 3, 1, 2)
$g.FillRectangle($lineBrush, 1, 7, 3, 2); $g.FillRectangle($lineBrush, 8, 7, 6, 2)
$g.FillRectangle($lineBrush, 1, 11, 6, 2); $g.FillRectangle($lineBrush, 8, 11, 3, 2); $g.FillRectangle($lineBrush, 14, 11, 1, 2)
$g.DrawLine($gridPen, 7, 1, 7, 15)
$g.Dispose()
Save-Ico $bmp (Join-Path $outDir 'align.ico')
$bmp.Dispose()

Write-Output "Written $(Join-Path $outDir 'yaml.ico')"
Write-Output "Written $(Join-Path $outDir 'table.ico')"
Write-Output "Written $(Join-Path $outDir 'align.ico')"
Write-Output "Written $(Join-Path $outDir 'project.ico')"
Write-Output "Written $(Join-Path $outDir 'unlinked.ico')"
Write-Output "Written $(Join-Path $outDir 'missing.ico')"
Write-Output "Written $(Join-Path $outDir 'run.ico')"
Write-Output "Written $(Join-Path $outDir 'lf.ico')"
Write-Output "Written $(Join-Path $outDir 'xml.ico')"
