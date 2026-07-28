@echo off
chcp 65001 >nul
setlocal
set "DEST=%LOCALAPPDATA%\DiskTidy"

echo Will uninstall: %DEST%
choice /C YN /M "Confirm uninstall"
if errorlevel 2 exit /b 0

taskkill /IM DiskTidy.exe /F >nul 2>nul

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$d=[Environment]::GetFolderPath('Desktop');" ^
  "Remove-Item (Join-Path $d 'DiskTidy.lnk') -Force -ErrorAction SilentlyContinue;" ^
  "$sm=[Environment]::GetFolderPath('StartMenu');" ^
  "Remove-Item (Join-Path $sm 'Programs\DiskTidy') -Recurse -Force -ErrorAction SilentlyContinue"

if exist "%DEST%" rmdir /S /Q "%DEST%"
echo Uninstall complete.
pause
