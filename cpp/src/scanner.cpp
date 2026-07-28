#include "scanner.hpp"
#include "rules.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <set>
#include <sstream>

namespace {

std::atomic<bool> g_scanCancel{false};

struct Target {
  std::wstring path;
  bool isDir = true;
};

bool IsDotOrDotDot(const wchar_t* name) {
  return name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
}

bool ShouldSkipName(const wchar_t* name) {
  return _wcsicmp(name, L"System Volume Information") == 0 ||
         _wcsicmp(name, L"$RECYCLE.BIN") == 0 ||
         _wcsicmp(name, L"$Recycle.Bin") == 0;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
  if (a.empty()) return b;
  if (a.back() == L'\\' || a.back() == L'/') return a + b;
  return a + L'\\' + b;
}

std::vector<Target> ListChildren(const std::wstring& root) {
  std::vector<Target> out;
  const std::wstring pattern = JoinPath(root, L"*");
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    if (IsDotOrDotDot(fd.cFileName) || ShouldSkipName(fd.cFileName)) continue;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; // skip junctions/symlinks
    Target t;
    t.path = JoinPath(root, fd.cFileName);
    t.isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out.push_back(std::move(t));
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

struct WalkStats {
  uint64_t bytes = 0;
  FILETIME latest{0, 0};
  bool hasLatest = false;
};

void ConsiderFileTime(WalkStats& st, const FILETIME& ft) {
  ULARGE_INTEGER a{}, b{};
  a.LowPart = ft.dwLowDateTime;
  a.HighPart = ft.dwHighDateTime;
  b.LowPart = st.latest.dwLowDateTime;
  b.HighPart = st.latest.dwHighDateTime;
  if (!st.hasLatest || a.QuadPart > b.QuadPart) {
    st.latest = ft;
    st.hasLatest = true;
  }
}

void WalkAccumulate(const std::wstring& path, bool isDir, WalkStats& st) {
  if (!isDir) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
      ULARGE_INTEGER sz{};
      sz.LowPart = fad.nFileSizeLow;
      sz.HighPart = fad.nFileSizeHigh;
      st.bytes += sz.QuadPart;
      ConsiderFileTime(st, fad.ftLastWriteTime);
    }
    return;
  }

  const std::wstring pattern = JoinPath(path, L"*");
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    if (IsDotOrDotDot(fd.cFileName) || ShouldSkipName(fd.cFileName)) continue;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
    const std::wstring child = JoinPath(path, fd.cFileName);
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      WalkAccumulate(child, true, st);
    } else {
      ULARGE_INTEGER sz{};
      sz.LowPart = fd.nFileSizeLow;
      sz.HighPart = fd.nFileSizeHigh;
      st.bytes += sz.QuadPart;
      ConsiderFileTime(st, fd.ftLastWriteTime);
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

std::wstring EnvPath(const wchar_t* name) {
  wchar_t buf[MAX_PATH * 4];
  DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH * 4);
  if (n == 0 || n >= MAX_PATH * 4) return {};
  return std::wstring(buf, n);
}

bool NeedsDeepScan(const std::wstring& name) {
  return _wcsicmp(name.c_str(), L"Program Files") == 0 ||
         _wcsicmp(name.c_str(), L"Program Files (x86)") == 0 ||
         _wcsicmp(name.c_str(), L"Users") == 0 ||
         _wcsicmp(name.c_str(), L"game") == 0 ||
         _wcsicmp(name.c_str(), L"SteamLibrary") == 0;
}

} // namespace

void RequestScanCancel() { g_scanCancel.store(true); }
void ResetScanCancel() { g_scanCancel.store(false); }
bool IsScanCancelRequested() { return g_scanCancel.load(); }

std::vector<DriveInfo> ListDrives() {
  std::vector<DriveInfo> drives;
  DWORD mask = GetLogicalDrives();
  for (int i = 0; i < 26; ++i) {
    if (((mask >> i) & 1) == 0) continue;
    wchar_t root[] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0'};
    UINT type = GetDriveTypeW(root);
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;

    ULARGE_INTEGER freeBytes{}, totalBytes{}, totalFree{};
    if (!GetDiskFreeSpaceExW(root, &freeBytes, &totalBytes, &totalFree)) continue;

    DriveInfo d;
    d.name = std::string(1, static_cast<char>('A' + i));
    d.totalGB = (double)totalBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
    d.freeGB = (double)freeBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
    d.usedGB = d.totalGB - d.freeGB;
    d.totalGB = std::round(d.totalGB * 100.0) / 100.0;
    d.freeGB = std::round(d.freeGB * 100.0) / 100.0;
    d.usedGB = std::round(d.usedGB * 100.0) / 100.0;
    drives.push_back(d);
  }
  return drives;
}

std::vector<ScanItem> ScanDrives(const std::vector<std::string>& driveLetters,
                                 double minGB,
                                 const ProgressCallback& onProgress) {
  auto emit = [&](ProgressInfo info) {
    if (onProgress) onProgress(info);
  };

  emit(ProgressInfo{"正在收集待扫描目录…", 0, 0, 0, std::nullopt, "collect"});

  std::vector<Target> targets;
  std::set<std::wstring> seen;

  auto addTarget = [&](Target t) {
    std::wstring key = t.path;
    for (auto& c : key) c = (wchar_t)towlower(c);
    if (seen.count(key)) return;
    seen.insert(key);
    targets.push_back(std::move(t));
  };

  for (const auto& letter : driveLetters) {
    if (letter.empty()) continue;
    wchar_t ch = (wchar_t)towupper(Utf8ToWide(letter)[0]);
    std::wstring root = std::wstring(1, ch) + L":\\";
    if (GetFileAttributesW(root.c_str()) == INVALID_FILE_ATTRIBUTES) continue;

    auto children = ListChildren(root);
    for (auto& c : children) addTarget(c);

    // Deep scan: keep children only (drop parent) to avoid double-counting.
    for (const auto& c : children) {
      if (!c.isDir) continue;
      const auto name = c.path.substr(c.path.find_last_of(L'\\') + 1);
      if (!NeedsDeepScan(name)) continue;
      auto grands = ListChildren(c.path);
      if (grands.empty()) continue;
      std::wstring parentKey = c.path;
      for (auto& x : parentKey) x = (wchar_t)towlower(x);
      targets.erase(std::remove_if(targets.begin(), targets.end(),
                                   [&](const Target& t) {
                                     std::wstring k = t.path;
                                     for (auto& x : k) x = (wchar_t)towlower(x);
                                     return k == parentKey;
                                   }),
                    targets.end());
      seen.erase(parentKey);
      for (auto& g : grands) addTarget(g);
    }
  }

  std::set<wchar_t> selectedDrives;
  for (const auto& letter : driveLetters) {
    if (!letter.empty()) selectedDrives.insert((wchar_t)towupper(Utf8ToWide(letter)[0]));
  }

  std::vector<std::wstring> extras;
  const auto localApp = EnvPath(L"LOCALAPPDATA");
  const auto programData = EnvPath(L"PROGRAMDATA");
  if (!programData.empty() && programData.size() >= 1) {
    // ProgramData Package Cache only when its drive is selected
    wchar_t pdDrive = (wchar_t)towupper(programData[0]);
    if (selectedDrives.count(pdDrive)) extras.push_back(JoinPath(programData, L"Package Cache"));
  }
  if (!localApp.empty() && localApp.size() >= 1) {
    wchar_t laDrive = (wchar_t)towupper(localApp[0]);
    if (selectedDrives.count(laDrive)) extras.push_back(JoinPath(localApp, L"Temp"));
  }
  if (selectedDrives.count(L'C')) {
    extras.push_back(L"C:\\Windows\\Temp");
    extras.push_back(L"C:\\Windows\\SoftwareDistribution\\Download");
  }

  for (const auto& p : extras) {
    DWORD attr = GetFileAttributesW(p.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) continue;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) continue;
    Target t;
    t.path = p;
    t.isDir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    addTarget(std::move(t));
  }

  const int total = (int)targets.size();
  std::deque<double> durationsMs;
  std::vector<ScanItem> findings;
  const auto started = std::chrono::steady_clock::now();

  bool cancelled = false;
  for (int i = 0; i < total; ++i) {
    if (IsScanCancelRequested()) {
      cancelled = true;
      break;
    }
    const auto& target = targets[i];
    const auto stepStart = std::chrono::steady_clock::now();
    const int current = i + 1;
    const int percent = total ? (int)std::round(((i + 1) * 100.0) / total) : 0;

    std::optional<int> eta;
    if (!durationsMs.empty()) {
      double sum = 0;
      for (double v : durationsMs) sum += v;
      double avg = sum / durationsMs.size();
      eta = (int)std::max(0.0, std::round((avg * (total - i)) / 1000.0));
    }

    emit(ProgressInfo{
        "正在扫描：" + WideToUtf8(target.path),
        current,
        total,
        percent,
        eta,
        "scan",
    });

    WalkStats st{};
    WalkAccumulate(target.path, target.isDir, st);
    const double sizeGB = std::round((st.bytes / (1024.0 * 1024.0 * 1024.0)) * 100.0) / 100.0;

    if (sizeGB >= minGB) {
      ScanItem item;
      item.path = WideToUtf8(target.path);
      item.sizeBytes = st.bytes;
      item.sizeGB = sizeGB;
      if (st.hasLatest) item.lastActivity = FileTimeToIso(st.latest);

      auto cls = ClassifyPath(item.path, item.sizeGB, item.lastActivity);
      item.category = cls.categoryId;
      item.reason = cls.reason;
      item.risk = cls.risk;
      findings.push_back(std::move(item));
    }

    const auto stepMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stepStart).count();
    durationsMs.push_back(stepMs);
    if (durationsMs.size() > 12) durationsMs.pop_front();
  }

  const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count();
  std::ostringstream doneMsg;
  const int doneCurrent = cancelled ? (int)findings.size() : total;
  if (cancelled) {
    doneMsg << "扫描已取消，已返回 " << findings.size() << " 项（耗时 " << elapsed << " 秒）";
    emit(ProgressInfo{doneMsg.str(), doneCurrent, total, total ? (int)std::round((doneCurrent * 100.0) / total) : 0, 0, "cancelled"});
  } else {
    doneMsg << "扫描完成，共 " << findings.size() << " 项（耗时 " << elapsed << " 秒）";
    emit(ProgressInfo{doneMsg.str(), total, total, 100, 0, "done"});
  }

  std::sort(findings.begin(), findings.end(), [](const ScanItem& a, const ScanItem& b) {
    return a.sizeGB > b.sizeGB;
  });
  return findings;
}
