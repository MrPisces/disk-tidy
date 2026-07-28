@echo off
chcp 65001 >nul
cd /d "%~dp0"

echo 磁盘清理工具 — 一键打包
echo.

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0pack\Pack-Release.ps1" %*
if errorlevel 1 (
  echo.
  echo 打包失败。
  pause
  exit /b 1
)

echo.
pause
