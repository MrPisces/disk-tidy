@echo off
chcp 65001 >nul
cd /d "%~dp0"

set EXE=
if exist "build\disk_tidy_cpp.exe" set "EXE=build\disk_tidy_cpp.exe"
if exist "build\Release\disk_tidy_cpp.exe" set "EXE=build\Release\disk_tidy_cpp.exe"
if exist "build\Debug\disk_tidy_cpp.exe" set "EXE=build\Debug\disk_tidy_cpp.exe"

if "%EXE%"=="" (
  echo 未找到可执行文件，请先运行 build.bat
  echo.
  pause
  exit /b 1
)

REM GUI 子系统：无控制台；直接启动并打开浏览器
start "" "%EXE%" --port 3790
exit /b 0
