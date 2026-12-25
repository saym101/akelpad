# Generates config\ToolBar.ini from readable config\ToolBar.txt (one toolbar item per line).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$txtPath = Join-Path $root 'config\ToolBar.txt'
$iniPath = Join-Path $root 'config\ToolBar.ini'
$items = @(Get-Content $txtPath -Encoding UTF8 | Where-Object { $_.Length -gt 0 })
$text = ($items -join "`r") + [char]0
$bytes = [Text.Encoding]::Unicode.GetBytes($text)
$hex = -join ($bytes | ForEach-Object { $_.ToString('X2') })
$ini = "[Options]`r`nToolBarText=$hex`r`nBigIcons=0`r`nFlatButtons=1`r`nIconsBit=32`r`nGrayedIcons=0`r`nToolbarSide=3`r`nSidePriority=1`r`nArrowOverlay=2`r`n"
[IO.File]::WriteAllText($iniPath, $ini, (New-Object Text.UnicodeEncoding($false, $true)))
Write-Host "Written $iniPath ($($items.Count) items)"
