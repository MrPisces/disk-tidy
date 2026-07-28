#include "logger.hpp"
#include "common.hpp"

#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>

namespace Logger {
namespace {

std::mutex g_mu;

std::wstring ExeDirW() {
  wchar_t buf[MAX_PATH * 4];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
  std::wstring p(buf, n);
  auto pos = p.find_last_of(L"\\/");
  if (pos == std::wstring::npos) return L".";
  return p.substr(0, pos);
}

std::wstring ResolveLogDir() {
  // Prefer <exe>/../../log when running from cpp/build, else <exe>/../log, else cwd/log
  const std::wstring exeDir = ExeDirW();
  const std::wstring candidates[] = {
      exeDir + L"\\..\\..\\log",
      exeDir + L"\\..\\log",
      exeDir + L"\\log",
      L"log",
  };
  for (const auto& c : candidates) {
    // Prefer existing sibling of cpp/ or repo root created by Node
    DWORD attr = GetFileAttributesW(c.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return c;
  }
  // Default: repo-style log next to cpp folder when exe is in cpp/build
  return exeDir + L"\\..\\..\\log";
}

std::string TodayStamp() {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char buf[32];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
  return buf;
}

std::string NowIso() {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buf;
}

void JsonEscape(std::ostream& os, const std::string& s) {
  os << '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': os << "\\\""; break;
      case '\\': os << "\\\\"; break;
      case '\n': os << "\\n"; break;
      case '\r': os << "\\r"; break;
      case '\t': os << "\\t"; break;
      default:
        if (c < 0x20) {
          char tmp[8];
          snprintf(tmp, sizeof(tmp), "\\u%04x", c);
          os << tmp;
        } else {
          os << c;
        }
    }
  }
  os << '"';
}

void Write(const char* level, const std::string& action, const std::string& message, const std::string& dataJson) {
  std::lock_guard<std::mutex> lock(g_mu);
  const std::wstring dir = ResolveLogDir();
  CreateDirectoryW(dir.c_str(), nullptr);

  const std::wstring file = dir + L"\\app-" + Utf8ToWide(TodayStamp()) + L".log";
  std::ofstream ofs(file.c_str(), std::ios::app | std::ios::binary);
  std::ostringstream line;
  line << '{';
  line << "\"ts\":"; JsonEscape(line, NowIso());
  line << ",\"level\":"; JsonEscape(line, level);
  line << ",\"action\":"; JsonEscape(line, action);
  if (!message.empty()) {
    line << ",\"message\":";
    JsonEscape(line, message);
  }
  if (!dataJson.empty()) {
    line << ",\"data\":" << dataJson;
  }
  line << ",\"pid\":" << GetCurrentProcessId();
  line << "}\n";
  const std::string out = line.str();
  if (ofs) ofs.write(out.data(), (std::streamsize)out.size());

  const std::string consoleLine = "[" + NowIso() + "] " + level + " " + action +
                                  (message.empty() ? "" : " - " + message);
  // Only mirror to console when one is attached (e.g. --console)
  if (GetConsoleWindow() != nullptr) {
    if (std::string(level) == "error") std::cerr << consoleLine << std::endl;
    else if (std::string(level) == "warn") std::cerr << consoleLine << std::endl;
    else std::cout << consoleLine << std::endl;
  }
}

} // namespace

void Info(const std::string& action, const std::string& message, const std::string& dataJson) {
  Write("info", action, message, dataJson);
}
void Warn(const std::string& action, const std::string& message, const std::string& dataJson) {
  Write("warn", action, message, dataJson);
}
void Error(const std::string& action, const std::string& message, const std::string& dataJson) {
  Write("error", action, message, dataJson);
}

std::string LogDir() {
  return WideToUtf8(ResolveLogDir());
}

} // namespace Logger
