@echo off
chcp 65001 >nul
setlocal
set "SRC=%~dp0"
set "DEST=%LOCALAPPDATA%\DiskTidy"

echo Installing to: %DEST%
if not exist "%DEST%" mkdir "%DEST%"
xcopy "%SRC%DiskTidy.exe" "%DEST%\" /Y >nul
xcopy "%SRC%web" "%DEST%\web\" /E /I /Y >nul
if exist "%SRC%rules" xcopy "%SRC%rules" "%DEST%\rules\" /E /I /Y >nul
if exist "%SRC%README.txt" copy /Y "%SRC%README.txt" "%DEST%\" >nul
if exist "%SRC%使用说明.txt" copy /Y "%SRC%使用说明.txt" "%DEST%\" >nul
copy /Y "%SRC%uninstall.bat" "%DEST%\" >nul
if exist "%SRC%卸载.bat" copy /Y "%SRC%卸载.bat" "%DEST%\" >nul

powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$ws=New-Object -ComObject WScript.Shell;" ^
  "$d=[Environment]::GetFolderPath('Desktop');" ^
  "$s=$ws.CreateShortcut((Join-Path $d 'DiskTidy.lnk'));" ^
  "$s.TargetPath=$env:LOCALAPPDATA+'\DiskTidy\DiskTidy.exe';" ^
  "$s.WorkingDirectory=$env:LOCALAPPDATA+'\DiskTidy'; $s.Save();" ^
  "$sm=[Environment]::GetFolderPath('StartMenu');" ^
  "$dir=Join-Path $sm 'Programs\DiskTidy'; New-Item -ItemType Directory -Force -Path $dir | Out-Null;" ^
  "$s2=$ws.CreateShortcut((Join-Path $dir 'DiskTidy.lnk'));" ^
  "$s2.TargetPath=$env:LOCALAPPDATA+'\DiskTidy\DiskTidy.exe';" ^
  "$s2.WorkingDirectory=$env:LOCALAPPDATA+'\DiskTidy'; $s2.Save();" ^
  "$s3=$ws.CreateShortcut((Join-Path $dir 'Uninstall.lnk'));" ^
  "$s3.TargetPath=$env:LOCALAPPDATA+'\DiskTidy\uninstall.bat';" ^
  "$s3.WorkingDirectory=$env:LOCALAPPDATA+'\DiskTidy'; $s3.Save()"

echo.
echo Install complete. Shortcuts created on Desktop and Start Menu.
choice /C YN /M "Run DiskTidy now"
if errorlevel 2 goto :eof
start "" "%DEST%\DiskTidy.exe"
