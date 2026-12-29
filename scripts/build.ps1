# Сборка 64-битного AkelPad (форк) под MinGW-w64 (w64devkit)
# Пример:
#   .\scripts\build.ps1
#   .\scripts\build.ps1 -Stage C:\Dev\akelpad-research\dist-x64 -ScriptsDll C:\Dev\akelpad-research\plugsx64\Plugs\Scripts.dll
param(
    [string]$Toolchain = 'C:\Dev\tools\w64devkit\w64devkit\bin',
    [string]$Stage = '',
    [string]$ScriptsDll = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$make = Join-Path $Toolchain 'mingw32-make.exe'
if (-not (Test-Path $make)) { throw "MinGW-w64 make не найден: $make" }
$env:PATH = "$Toolchain;$env:PATH"
$common = @('BIT=64', 'CC=g++', 'RES=windres', 'STRIP=strip')

function Invoke-Make([string]$Dir, [string[]]$Extra) {
    Push-Location $Dir
    try {
        $prev = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        & $make @common @Extra all
        $code = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($code -ne 0) { throw "make failed in $Dir" }
    } finally {
        Pop-Location
    }
}

Write-Host '== AkelPad x64 =='
Invoke-Make $root @('LANGNAME=English', 'LANGID=0x409')

Write-Host '== Языковые модули x64 =='
$langsDir = Join-Path $root 'AkelFiles\Langs'
foreach ($l in @(@('Russian', '0x419'), @('English', '0x409'))) {
    Invoke-Make $langsDir @("LANGNAME=$($l[0])", "LANGID=$($l[1])")
}

Write-Host '== Плагины x64 =='
foreach ($d in Get-ChildItem (Join-Path $root 'AkelFiles\Plugs') -Directory) {
    $src = Join-Path $d.FullName 'Source'
    if (Test-Path (Join-Path $src 'makefile')) {
        Write-Host "  $($d.Name)"
        Invoke-Make $src @()
    } else {
        Write-Host "  $($d.Name): пропуск (нет makefile под MinGW)"
    }
}

if ($Stage) {
    if (-not (Test-Path (Join-Path $Stage 'AkelFiles\Plugs'))) {
        throw "Stage должен указывать на уже распакованную портативную сборку AkelPad: $Stage"
    }
    Write-Host "== Обновление стенда $Stage =="
    Copy-Item (Join-Path $root 'AkelPad.exe') (Join-Path $Stage 'AkelPad.exe') -Force
    foreach ($l in 'Russian.dll', 'English.dll') {
        Copy-Item (Join-Path $root "AkelFiles\Langs\$l") (Join-Path $Stage "AkelFiles\Langs\$l") -Force
    }
    $tbIni = Join-Path $root 'config\ToolBar.ini'
    if (Test-Path $tbIni) {
        Copy-Item $tbIni (Join-Path $Stage 'AkelFiles\Plugs\ToolBar.ini') -Force
    }
    $icoRoot = Join-Path $root 'AkelFiles\ICO'
    if (Test-Path $icoRoot) {
        New-Item -ItemType Directory -Force (Join-Path $Stage 'AkelFiles\ICO') | Out-Null
        Copy-Item (Join-Path $icoRoot '*') (Join-Path $Stage 'AkelFiles\ICO') -Recurse -Force
    }
    foreach ($d in Get-ChildItem (Join-Path $root 'AkelFiles\Plugs') -Directory) {
        $plugs = Join-Path $d.FullName 'Plugs'
        if (Test-Path $plugs) {
            Copy-Item (Join-Path $plugs '*') (Join-Path $Stage 'AkelFiles\Plugs') -Recurse -Force
        }
        $dll = Get-ChildItem (Join-Path $d.FullName 'Source') -Filter *.dll -ErrorAction SilentlyContinue |
            Where-Object { $_.BaseName -eq $d.Name } | Select-Object -First 1
        if ($dll) {
            Copy-Item $dll.FullName (Join-Path $Stage "AkelFiles\Plugs\$($dll.Name)") -Force
        }
    }
    if ($ScriptsDll) {
        Copy-Item $ScriptsDll (Join-Path $Stage 'AkelFiles\Plugs\Scripts.dll') -Force
        Write-Host '  Scripts.dll скопирован из готовой x64-сборки'
    }
    $shellDir = Join-Path $root 'scripts\shell'
    if (Test-Path $shellDir) {
        Copy-Item (Join-Path $shellDir '*.cmd') $Stage -Force
    }
    $akelIni = Join-Path $Stage 'AkelPad.ini'
    if (Test-Path $akelIni) {
        $iniText = [IO.File]::ReadAllText($akelIni, [Text.Encoding]::Unicode)
        if ($iniText -match '\[Plugs\]') {
            foreach ($fn in 'MdPreview::Main', 'Diff::Main', 'YamlCheck::Main', 'XmlTree::Main', 'RunFile::Main', 'TableEdit::Main', 'SidePanel::Main') {
                if ($iniText -notmatch [regex]::Escape($fn + '=')) {
                    $iniText = [regex]::Replace($iniText, '(\[Plugs\]\r?\n)', '${1}' + $fn + '=65536' + "`r`n", 1)
                    Write-Host "  $fn добавлен в [Plugs]"
                }
            }
            [IO.File]::WriteAllText($akelIni, $iniText, (New-Object Text.UnicodeEncoding($false, $true)))
        }
    }
    Remove-Item (Join-Path $Stage 'AkelFiles\Plugs\Coder\cache') -ErrorAction SilentlyContinue
}

Write-Host 'Готово.'
