#include "server.hpp"
#include "rules.hpp"
#include "quarantine.hpp"
#include "logger.hpp"
#include "common.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static std::string ExeDir() {
  wchar_t buf[MAX_PATH * 4];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
  fs::path p(std::wstring(buf, n));
  return p.parent_path().string();
}

static std::string ResolveDir(const std::vector<std::string>& candidates, const std::string& marker) {
  for (const auto& c : candidates) {
    std::error_code ec;
    if (marker.empty()) {
      if (fs::exists(c, ec) || true) {
        auto canon = fs::weakly_canonical(c, ec);
        return ec ? c : canon.string();
      }
    } else if (fs::exists(c + "\\" + marker, ec)) {
      auto canon = fs::weakly_canonical(c, ec);
      return ec ? c : canon.string();
    }
  }
  return candidates.empty() ? "." : candidates.front();
}

static void ShowFatal(const std::string& utf8Msg) {
  Logger::Error("app.fatal", utf8Msg);
  MessageBoxW(nullptr, Utf8ToWide(utf8Msg).c_str(), L"DiskTidy", MB_OK | MB_ICONERROR);
}

static bool HasFlag(int argc, char** argv, const char* flag) {
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == flag) return true;
  }
  return false;
}

static void MaybeAttachConsole(int argc, char** argv) {
  if (!HasFlag(argc, argv, "--console") && !HasFlag(argc, argv, "-c")) return;
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
    AllocConsole();
  }
#if defined(_MSC_VER)
  FILE* fp = nullptr;
  freopen_s(&fp, "CONOUT$", "w", stdout);
  freopen_s(&fp, "CONOUT$", "w", stderr);
  freopen_s(&fp, "CONIN$", "r", stdin);
#else
  freopen("CONOUT$", "w", stdout);
  freopen("CONOUT$", "w", stderr);
  freopen("CONIN$", "r", stdin);
#endif
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
}

int main(int argc, char** argv) {
  MaybeAttachConsole(argc, argv);

  int port = 3790;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if ((a == "--port" || a == "-p") && i + 1 < argc) port = std::atoi(argv[++i]);
  }
  if (port <= 0) port = 3790;

  // Single-instance: avoid multiple trays/servers on same port
  HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\DiskTidySingleton");
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    ShellExecuteW(nullptr, L"open", (L"http://127.0.0.1:" + std::to_wstring(port)).c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
    if (mutex) CloseHandle(mutex);
    return 0;
  }

  const std::string exeDir = ExeDir();
  ServerPaths paths;
  paths.webRoot = ResolveDir({exeDir + "\\web", exeDir + "\\..\\web", "web"}, "index.html");
  paths.rulesDir = ResolveDir({exeDir + "\\rules", exeDir + "\\..\\rules", "rules"}, "ruleset-v1.json");
  paths.reportsDir = exeDir + "\\reports";
  paths.quarantineDir = exeDir + "\\quarantine";
  std::error_code ec;
  fs::create_directories(paths.reportsDir, ec);

  std::string rulesErr;
  if (!InitRulesEngine(paths.rulesDir, &rulesErr)) {
    ShowFatal("规则加载失败: " + rulesErr);
    if (mutex) CloseHandle(mutex);
    return 1;
  }

  std::string qErr;
  if (!InitQuarantine(paths.quarantineDir, &qErr)) {
    ShowFatal("隔离区初始化失败: " + qErr);
    if (mutex) CloseHandle(mutex);
    return 1;
  }
  PurgeExpiredQuarantine();

  Logger::Info("app.start", "DiskTidy 后台启动 port=" + std::to_string(port));
  Logger::Info("app.paths", "web=" + paths.webRoot + " rules=" + paths.rulesDir +
                                " reports=" + paths.reportsDir + " quarantine=" + paths.quarantineDir);

  ShellExecuteW(nullptr, L"open", (L"http://127.0.0.1:" + std::to_wstring(port)).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  const int code = RunHttpServer(paths, port);
  if (code != 0) {
    ShowFatal("无法启动服务（端口 " + std::to_string(port) + " 可能已被占用）。请关闭旧进程后重试。");
  }
  if (mutex) CloseHandle(mutex);
  return code;
}
