# 磁盘清理工具（C++ 版）

与上级 Node.js 版功能对齐的 Windows 原生实现：扫描大目录、分类、进度/剩余时间、二次确认删除。

Node 版项目仍保留在仓库根目录；本目录为 C++ 实现。

## 功能对照

| 功能 | Node 版 | C++ 版 |
|------|---------|--------|
| 磁盘概览 | ✅ | ✅ |
| 大目录扫描 + 最近写入 | ✅ | ✅（Win32 递归） |
| 分类规则 | ✅ | ✅（同规则） |
| 扫描进度 / ETA | ✅ | ✅ |
| 二次确认删除 | ✅ | ✅ |
| 打开目录（资源管理器置前） | ✅ | ✅ |
| 操作日志 `log/app-*.log` | ✅ | ✅ |
| Web UI | ✅ | ✅（与 Node 版同步） |
| 默认端口 | 3789 | **3790** |

## 依赖

- Windows 10/11
- CMake 3.16+
- C++17 编译器（推荐 LLVM-MinGW 或 MSVC）

若本机已有 `cpp/tools/llvm-mingw`，`build.bat` 会自动使用。

第三方头文件（已放在 `third_party/`）：

- [cpp-httplib](https://github.com/yhirose/cpp-httplib)
- [nlohmann/json](https://github.com/nlohmann/json)

## 构建

```bat
cd cpp
build.bat
```

或手动：

```bat
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

## 运行

```bat
run.bat
```

浏览器打开 http://127.0.0.1:3790（程序也会自动打开）。

## 目录结构

```
cpp/
  src/           扫描、分类、删除、HTTP 服务
  web/           前端（与 Node 版同步）
  third_party/   httplib / json
  CMakeLists.txt
  build.bat
  run.bat
```
