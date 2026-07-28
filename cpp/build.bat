@echo off
chcp 65001 >nul
cd /d "%~dp0"

set "PATH=C:\Program Files\CMake\bin;%PATH%"

REM Prefer local portable LLVM-MinGW if present
if exist "%~dp0tools\llvm-mingw-20260616-ucrt-x86_64\bin\clang++.exe" (
  set "PATH=%~dp0tools\llvm-mingw-20260616-ucrt-x86_64\bin;%PATH%"
) else if exist "%~dp0tools\llvm-mingw\bin\clang++.exe" (
  set "PATH=%~dp0tools\llvm-mingw\bin;%PATH%"
)

where cmake >nul 2>nul
if errorlevel 1 (
  echo 未找到 CMake
  exit /b 1
)

where clang++ >nul 2>nul
if errorlevel 1 (
  echo 未找到 clang++，请安装 LLVM-MinGW 或将编译器加入 PATH
  exit /b 1
)

if not exist build mkdir build
cd build

cmake .. -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
if errorlevel 1 exit /b 1

cmake --build . --config Release -j 8
if errorlevel 1 exit /b 1

echo.
echo 构建完成: %cd%\disk_tidy_cpp.exe
