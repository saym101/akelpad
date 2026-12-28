@echo off
setlocal

rem Remove AkelPad Explorer context menu entries installed by install_shell64.cmd
reg delete "HKCU\Software\Classes\*\shell\AkelPad" /f >nul 2>&1
reg delete "HKCU\Software\Classes\Directory\Background\shell\AkelPad" /f >nul 2>&1

echo AkelPad context menu removed.
exit /b 0
