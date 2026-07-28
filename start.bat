@echo off
chcp 65001 >nul
cd /d "%~dp0"

where node >nul 2>nul
if errorlevel 1 (
  echo 未找到 Node.js，请先安装: https://nodejs.org/
  echo.
  pause
  exit /b 1
)

if not exist "node_modules\express" (
  echo 正在安装依赖...
  call npm install
  if errorlevel 1 (
    echo 依赖安装失败
    echo.
    pause
    exit /b 1
  )
)

REM 若 3789 已被占用，先结束旧进程，避免 EADDRINUSE 报错
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$conns = Get-NetTCPConnection -LocalPort 3789 -State Listen -ErrorAction SilentlyContinue; foreach ($c in $conns) { try { Stop-Process -Id $c.OwningProcess -Force -ErrorAction Stop; Write-Host ('已结束旧进程 PID=' + $c.OwningProcess) } catch {} }"

echo.
echo 磁盘清理工具 启动中...
echo 浏览器打开 http://127.0.0.1:3789
echo 关闭本窗口或按 Ctrl+C 可停止服务。
echo.

start "" "http://127.0.0.1:3789"

REM 用 cmd /c 包一层：Ctrl+C 停掉 node 后，仍回到本脚本执行 pause
cmd /c "node server\index.js"
set "EXITCODE=%ERRORLEVEL%"

echo.
if not "%EXITCODE%"=="0" (
  echo 服务已退出，错误码 %EXITCODE%
) else (
  echo 服务已停止。
)
echo.
pause
exit /b %EXITCODE%
