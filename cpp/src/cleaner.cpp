#include "cleaner.hpp"
#include "common.hpp"
#include "logger.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string NormalizeDeleteError(const std::string& raw, const std::string& targetPath) {
  std::string text = raw;
  std::string lower = text;
  for (auto& c : lower) c = (char)tolower((unsigned char)c);

  if (lower.find("ownership") != std::string::npos || text.find("所有权") != std::string::npos ||
      lower.find("takeown") != std::string::npos) {
    return "没有该路径的所有权权限，请尝试以管理员身份运行本工具后再删：" + targetPath;
  }
  if (lower.find("access is denied") != std::string::npos || text.find("拒绝访问") != std::string::npos) {
    return "拒绝访问：文件可能被占用，或需要管理员权限：" + targetPath;
  }
  if (lower.find("being used") != std::string::npos || lower.find("in use") != std::string::npos ||
      text.find("正由另一进程") != std::string::npos) {
    return "文件正在被其他程序占用，请关闭后重试：" + targetPath;
  }
  if (lower.find("cannot find") != std::string::npos || lower.find("not find") != std::string::npos ||
      text.find("找不到") != std::string::npos) {
    return "路径不存在或已被删除：" + targetPath;
  }
  // ERROR_DIR_NOT_EMPTY = 145
  if (text == "145" || lower.find("directory not empty") != std::string::npos ||
      text.find("目录不是空的") != std::string::npos) {
    return "未能清空目录（部分文件被占用、受系统保护或需要更高权限）。"
           "若是系统组件请到「应用和功能」卸载，勿强删：" +
           targetPath;
  }
  if (text.empty()) {
    return "删除失败（权限不足、文件占用或需要管理员权限）：" + targetPath;
  }
  return text + "：" + targetPath;
}

std::wstring NormLower(std::wstring s) {
  for (auto& c : s) c = (wchar_t)towlower(c);
  while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
  return s;
}

bool IsWindowsCleanableTemp(const std::wstring& lower) {
  // e.g. c:\windows\temp  /  c:\windows\softwaredistribution\download
  for (wchar_t drive = L'a'; drive <= L'z'; ++drive) {
    const std::wstring prefix = std::wstring(1, drive) + L":\\windows\\";
    if (lower == prefix + L"temp") return true;
    if (lower == prefix + L"softwaredistribution\\download") return true;
  }
  return false;
}

bool IsBlocked(const std::wstring& path) {
  if (path.size() <= 3) return true; // drive root (e.g. C:)
  std::wstring lower = NormLower(path);

  // Allowlisted system temp trees are cleared by contents-only logic, not blocked.
  if (IsWindowsCleanableTemp(lower)) return false;

  for (wchar_t drive = L'a'; drive <= L'z'; ++drive) {
    std::wstring win = std::wstring(1, drive) + L":\\windows";
    if (lower == win) return true;
    if (lower.rfind(win + L"\\", 0) == 0) return true;

    std::wstring pf = std::wstring(1, drive) + L":\\program files";
    if (lower == pf || lower == pf + L" (x86)") return true;

    std::wstring pd = std::wstring(1, drive) + L":\\programdata";
    if (lower == pd) return true;

    std::wstring users = std::wstring(1, drive) + L":\\users";
    if (lower == users) return true;
    // Any user profile root: X:\Users\<name>
    if (lower.rfind(users + L"\\", 0) == 0) {
      const auto rest = lower.substr(users.size() + 1);
      if (!rest.empty() && rest.find(L'\\') == std::wstring::npos) return true;
    }
  }
  if (lower.find(L"\\system volume information") != std::wstring::npos) return true;
  if (lower.find(L"$recycle.bin") != std::wstring::npos) return true;
  if (lower.size() >= 12 && lower.compare(lower.size() - 12, 12, L"pagefile.sys") == 0) return true;
  if (lower.size() >= 12 && lower.compare(lower.size() - 12, 12, L"hiberfil.sys") == 0) return true;
  if (lower.size() >= 11 && lower.compare(lower.size() - 11, 11, L"swapfile.sys") == 0) return true;

  wchar_t profile[MAX_PATH * 4];
  DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH * 4);
  if (n > 0 && n < MAX_PATH * 4) {
    std::wstring home = NormLower(std::wstring(profile, n));
    if (lower == home) return true;
  }
  return false;
}

bool IsTempDir(const std::wstring& path) {
  wchar_t temp[MAX_PATH * 4] = {};
  wchar_t local[MAX_PATH * 4] = {};
  GetEnvironmentVariableW(L"TEMP", temp, MAX_PATH * 4);
  GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH * 4);

  std::wstring lower = NormLower(path);

  if (temp[0] && lower == NormLower(temp)) return true;
  if (local[0]) {
    std::wstring localTemp = NormLower(std::wstring(local) + L"\\Temp");
    if (lower == localTemp) return true;
  }
  if (IsWindowsCleanableTemp(lower)) return true;
  return false;
}

bool PathHasUnsafeShellChars(const std::wstring& path) {
  // Refuse ownership helpers on paths that break Windows command-line quoting.
  return path.find(L'"') != std::wstring::npos;
}

bool RunSystemTool(const std::wstring& exePath, const std::vector<std::wstring>& args) {
  if (PathHasUnsafeShellChars(exePath)) return false;
  for (const auto& a : args) {
    if (PathHasUnsafeShellChars(a)) return false;
  }

  std::wstring cmd = L"\"" + exePath + L"\"";
  for (const auto& a : args) {
    cmd += L" \"";
    cmd += a;
    cmd += L"\"";
  }

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
  mutableCmd.push_back(L'\0');

  if (!CreateProcessW(exePath.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                      nullptr, &si, &pi)) {
    return false;
  }
  WaitForSingleObject(pi.hProcess, 15000);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

void BestEffortTakeOwnership(const std::wstring& path) {
  if (PathHasUnsafeShellChars(path)) return;

  wchar_t sysDir[MAX_PATH];
  UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return;
  const std::wstring takeown = std::wstring(sysDir) + L"\\takeown.exe";
  const std::wstring icacls = std::wstring(sysDir) + L"\\icacls.exe";

  // No cmd.exe — avoids shell metacharacter injection.
  RunSystemTool(takeown, {L"/F", path, L"/R", L"/D", L"Y"});

  wchar_t user[256];
  DWORD userLen = 256;
  if (!GetUserNameW(user, &userLen) || userLen == 0) return;
  const std::wstring grant = std::wstring(user) + L":(OI)(CI)F";
  RunSystemTool(icacls, {path, L"/grant", grant, L"/T", L"/C", L"/Q"});
}

int ClearDirectoryContents(const std::wstring& dir) {
  int failed = 0;
  std::error_code ec;
  for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
       it != fs::directory_iterator(); ++it) {
    std::error_code removeEc;
    // Skip reparse points to avoid deleting through junctions.
    DWORD attr = GetFileAttributesW(it->path().c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
    SetFileAttributesW(it->path().c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove_all(it->path(), removeEc);
    if (removeEc) ++failed;
  }
  return failed;
}

DeleteResult RemoveOne(const std::string& utf8Path) {
  DeleteResult r;
  r.path = utf8Path;
  std::wstring path = Utf8ToWide(utf8Path);

  if (IsBlocked(path)) {
    r.status = "failed";
    r.error = "拒绝删除受保护路径：" + utf8Path;
    return r;
  }

  DWORD attr = GetFileAttributesW(path.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES) {
    r.status = "missing";
    return r;
  }
  if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
    r.status = "failed";
    r.error = "拒绝删除重解析点/联接：" + utf8Path;
    return r;
  }

  BestEffortTakeOwnership(path);

  if (IsTempDir(path)) {
    int failed = ClearDirectoryContents(path);
    r.status = "cleaned";
    if (failed) r.error = std::to_string(failed) + " 个文件被占用已跳过";
    return r;
  }

  SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
  std::error_code ec;
  fs::remove_all(path, ec);
  if (ec) {
    r.status = "failed";
    if (ec.value() == 5 || ec.value() == 32) {
      r.error = NormalizeDeleteError("Access is denied", utf8Path);
    } else if (ec.value() == 145) {
      r.status = "partial";
      r.error = NormalizeDeleteError("145", utf8Path);
    } else {
      r.error = NormalizeDeleteError(std::to_string(ec.value()), utf8Path);
    }
    return r;
  }

  if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
    r.status = "partial";
    r.error = "目录仍存在：可能有文件被占用或受系统保护，请关闭相关程序或以管理员重试：" + utf8Path;
    return r;
  }

  r.status = "deleted";
  return r;
}

} // namespace

std::vector<DeleteResult> DeletePaths(const std::vector<std::string>& paths) {
  std::vector<DeleteResult> out;
  out.reserve(paths.size());
  for (const auto& p : paths) {
    auto result = RemoveOne(p);
    Logger::Info("delete.item", result.status + ": " + result.path);
    out.push_back(std::move(result));
  }
  return out;
}

bool CleanerIsBlockedPath(const std::string& utf8Path) {
  return IsBlocked(Utf8ToWide(utf8Path));
}

bool CleanerIsTempPath(const std::string& utf8Path) {
  return IsTempDir(Utf8ToWide(utf8Path));
}
