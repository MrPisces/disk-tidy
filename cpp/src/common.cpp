#include "common.hpp"

#include <Windows.h>

#include <chrono>
#include <cmath>
#include <sstream>
#include <iomanip>

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), nullptr, 0);
  std::wstring out(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), out.data(), n);
  return out;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), nullptr, 0, nullptr, nullptr);
  std::string out(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), out.data(), n, nullptr, nullptr);
  return out;
}

std::string FileTimeToIso(const FILETIME& ft) {
  SYSTEMTIME st{};
  FILETIME local{};
  FileTimeToLocalFileTime(&ft, &local);
  FileTimeToSystemTime(&local, &st);
  std::ostringstream oss;
  oss << std::setfill('0')
      << st.wYear << '-'
      << std::setw(2) << st.wMonth << '-'
      << std::setw(2) << st.wDay << 'T'
      << std::setw(2) << st.wHour << ':'
      << std::setw(2) << st.wMinute << ':'
      << std::setw(2) << st.wSecond;
  return oss.str();
}

std::optional<int> DaysSinceIso(const std::optional<std::string>& iso) {
  if (!iso || iso->size() < 19) return std::nullopt;
  // Parse YYYY-MM-DDTHH:MM:SS
  try {
    const auto& s = *iso;
    SYSTEMTIME st{};
    st.wYear = (WORD)std::stoi(s.substr(0, 4));
    st.wMonth = (WORD)std::stoi(s.substr(5, 2));
    st.wDay = (WORD)std::stoi(s.substr(8, 2));
    st.wHour = (WORD)std::stoi(s.substr(11, 2));
    st.wMinute = (WORD)std::stoi(s.substr(14, 2));
    st.wSecond = (WORD)std::stoi(s.substr(17, 2));

    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft)) return std::nullopt;
    ULARGE_INTEGER then{};
    then.LowPart = ft.dwLowDateTime;
    then.HighPart = ft.dwHighDateTime;

    FILETIME nowFt{};
    GetSystemTimeAsFileTime(&nowFt);
    // convert local-parsed time was local; approximate with local now
    FILETIME nowLocal{};
    FileTimeToLocalFileTime(&nowFt, &nowLocal);
    ULARGE_INTEGER now{};
    now.LowPart = nowLocal.dwLowDateTime;
    now.HighPart = nowLocal.dwHighDateTime;

    if (now.QuadPart < then.QuadPart) return 0;
    const ULONGLONG diff = now.QuadPart - then.QuadPart;
    const ULONGLONG day100ns = 24ULL * 60ULL * 60ULL * 10000000ULL;
    return (int)(diff / day100ns);
  } catch (...) {
    return std::nullopt;
  }
}
