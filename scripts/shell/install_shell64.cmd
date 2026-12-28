@echo off
setlocal

rem AkelPad 64-bit Explorer context menu installer (per-user, no admin required)
set "EXE=%~dp0AkelPad.exe"
if not exist "%EXE%" set "EXE=S:\_Portable\PortableApps\AkelPadPortable\AkelPad.exe"
if not exist "%EXE%" (
  echo AkelPad.exe not found. Put this script next to AkelPad.exe.
  pause
  exit /b 1
)

rem File context menu: right-click any file
reg add "HKCU\Software\Classes\*\shell\AkelPad" /ve /d "Open in AkelPad" /f >nul
reg add "HKCU\Software\Classes\*\shell\AkelPad" /v Icon /d "\"%EXE%\",0" /f >nul
reg add "HKCU\Software\Classes\*\shell\AkelPad" /v MultiSelectModel /d "Player" /f >nul
reg add "HKCU\Software\Classes\*\shell\AkelPad\command" /ve /d "\"%EXE%\" \"%%1\"" /f >nul

rem Folder background context menu: right-click empty space in a folder
reg add "HKCU\Software\Classes\Directory\Background\shell\AkelPad" /ve /d "Open AkelPad here" /f >nul
reg add "HKCU\Software\Classes\Directory\Background\shell\AkelPad" /v Icon /d "\"%EXE%\",0" /f >nul
reg add "HKCU\Software\Classes\Directory\Background\shell\AkelPad\command" /ve /d "\"%EXE%\"" /f >nul

echo AkelPad context menu installed.
exit /b 0
