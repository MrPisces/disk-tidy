#include "opener.hpp"
#include "common.hpp"
#include "logger.hpp"

#include <Shellapi.h>

namespace {

const wchar_t* FindInsensitive(const wchar_t* hay, const wchar_t* needle) {
  if (!hay || !needle || !*needle) return hay;
  const size_t nlen = wcslen(needle);
  for (const wchar_t* p = hay; *p; ++p) {
    if (_wcsnicmp(p, needle, nlen) == 0) return p;
  }
  return nullptr;
}

struct EnumCtx {
  std::wstring needle;
  HWND found = nullptr;
};

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lParam) {
  auto* ctx = reinterpret_cast<EnumCtx*>(lParam);
  if (!IsWindowVisible(hwnd)) return TRUE;
  wchar_t title[512];
  if (!GetWindowTextW(hwnd, title, 512) || !title[0]) return TRUE;
  if (_wcsicmp(title, ctx->needle.c_str()) == 0 || FindInsensitive(title, ctx->needle.c_str()) != nullptr) {
    ctx->found = hwnd;
    return FALSE;
  }
  return TRUE;
}

bool ForceFocus(HWND h) {
  if (!h) return false;
  // Do NOT simulate Alt: it triggers Explorer KeyTips (floating shortcut letters).
  AllowSetForegroundWindow(ASFW_ANY);
  ShowWindow(h, SW_RESTORE);

  HWND fg = GetForegroundWindow();
  DWORD fgPid = 0;
  DWORD fgThread = GetWindowThreadProcessId(fg, &fgPid);
  DWORD thisThread = GetCurrentThreadId();
  if (fgThread != thisThread) AttachThreadInput(thisThread, fgThread, TRUE);

  BringWindowToTop(h);
  SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  bool ok = SetForegroundWindow(h) != FALSE;

  if (fgThread != thisThread) AttachThreadInput(thisThread, fgThread, FALSE);
  if (!ok) FlashWindow(h, TRUE);
  return ok || GetForegroundWindow() == h;
}

} // namespace

bool OpenFolderForeground(const std::string& folderUtf8, std::string* errorOut) {
  const std::wstring folder = Utf8ToWide(folderUtf8);
  if (folder.empty()) {
    if (errorOut) *errorOut = "未提供路径";
    return false;
  }

  DWORD attr = GetFileAttributesW(folder.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) {
    if (errorOut) *errorOut = "路径不存在或已被删除";
    Logger::Warn("open.missing", folderUtf8);
    return false;
  }

  std::wstring openTarget = folder;
  if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
    auto pos = openTarget.find_last_of(L"\\/");
    if (pos != std::wstring::npos) openTarget = openTarget.substr(0, pos);
  }

  const std::string openUtf8 = WideToUtf8(openTarget);
  Logger::Info("open.explorer", "已调用 explorer.exe 打开: " + openUtf8);

  HINSTANCE hi = ShellExecuteW(nullptr, L"open", openTarget.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(hi) <= 32) {
    hi = ShellExecuteW(nullptr, L"open", L"explorer.exe", openTarget.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(hi) <= 32) {
      if (errorOut) *errorOut = "无法打开目录";
      Logger::Error("open.spawn", "打开失败: " + openUtf8);
      return false;
    }
  }

  std::wstring leaf = openTarget;
  auto pos = leaf.find_last_of(L"\\/");
  if (pos != std::wstring::npos) leaf = leaf.substr(pos + 1);
  if (leaf.empty()) leaf = openTarget;

  Sleep(600);
  bool activated = false;
  for (int i = 0; i < 20 && !activated; ++i) {
    EnumCtx ctx{leaf, nullptr};
    EnumWindows(EnumProc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.found && ForceFocus(ctx.found)) {
      activated = true;
      break;
    }
    Sleep(150);
  }

  Logger::Info("open.verify",
               "打开校验: " + openUtf8 + " | activated=" + (activated ? "true" : "false"));
  return true;
}

bool IsRunningElevated() {
  BOOL elevated = FALSE;
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  TOKEN_ELEVATION te{};
  DWORD size = 0;
  if (GetTokenInformation(token, TokenElevation, &te, sizeof(te), &size)) {
    elevated = te.TokenIsElevated;
  }
  CloseHandle(token);
  return elevated == TRUE;
}

bool RelaunchElevated(std::string* errorOut) {
  wchar_t path[MAX_PATH * 4];
  DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH * 4);
  if (n == 0 || n >= MAX_PATH * 4) {
    if (errorOut) *errorOut = "无法定位当前程序路径";
    return false;
  }
  if (IsRunningElevated()) {
    if (errorOut) *errorOut = "当前已是管理员权限";
    return false;
  }

  SHELLEXECUTEINFOW sei{};
  sei.cbSize = sizeof(sei);
  sei.fMask = SEE_MASK_NOCLOSEPROCESS;
  sei.lpVerb = L"runas";
  sei.lpFile = path;
  sei.nShow = SW_SHOWNORMAL;
  if (!ShellExecuteExW(&sei)) {
    const DWORD err = GetLastError();
    if (errorOut) {
      if (err == ERROR_CANCELLED) *errorOut = "已取消管理员提权";
      else *errorOut = "提权启动失败，请右键程序选择「以管理员身份运行」";
    }
    Logger::Warn("elevate.fail", "ShellExecuteEx runas failed: " + std::to_string(err));
    return false;
  }
  Logger::Info("elevate.ok", "已请求以管理员身份重新启动");
  if (sei.hProcess) CloseHandle(sei.hProcess);
  return true;
}
