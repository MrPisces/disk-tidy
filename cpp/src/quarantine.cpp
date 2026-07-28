#include "quarantine.hpp"
#include "cleaner.hpp"
#include "common.hpp"
#include "logger.hpp"

#include <json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::string g_root;
std::mutex g_qmu;

std::string NowIso() {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buf;
}

std::string NewId() {
  char buf[64];
  snprintf(buf, sizeof(buf), "%lu-%lu", (unsigned long)GetTickCount(), (unsigned long)GetCurrentProcessId());
  return buf;
}

std::string MetaPathFor(const std::string& id) { return g_root + "\\" + id + ".json"; }
std::string StoreDirFor(const std::string& id) { return g_root + "\\" + id; }

std::string AddDaysIso(const std::string& iso, int days) {
  if (iso.size() < 10) return iso;
  SYSTEMTIME st{};
  st.wYear = (WORD)std::stoi(iso.substr(0, 4));
  st.wMonth = (WORD)std::stoi(iso.substr(5, 2));
  st.wDay = (WORD)std::stoi(iso.substr(8, 2));
  st.wHour = 12;
  FILETIME ft{};
  if (!SystemTimeToFileTime(&st, &ft)) return iso;
  ULARGE_INTEGER u{};
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  u.QuadPart += (ULONGLONG)days * 24ULL * 60ULL * 60ULL * 10000000ULL;
  ft.dwLowDateTime = u.LowPart;
  ft.dwHighDateTime = u.HighPart;
  SYSTEMTIME out{};
  FileTimeToSystemTime(&ft, &out);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT12:00:00", out.wYear, out.wMonth, out.wDay);
  return buf;
}

bool SaveMeta(const QuarantineItem& item) {
  json j = {{"id", item.id},
            {"originalPath", item.originalPath},
            {"storedPath", item.storedPath},
            {"sizeGB", item.sizeGB},
            {"category", item.category},
            {"quarantinedAt", item.quarantinedAt},
            {"retainDays", item.retainDays},
            {"expireAt", item.expireAt}};
  std::ofstream ofs(MetaPathFor(item.id), std::ios::binary);
  if (!ofs) return false;
  auto s = j.dump(2);
  ofs.write(s.data(), (std::streamsize)s.size());
  return true;
}

std::optional<QuarantineItem> LoadMeta(const std::string& id) {
  std::ifstream ifs(MetaPathFor(id));
  if (!ifs) return std::nullopt;
  try {
    json j;
    ifs >> j;
    QuarantineItem item;
    item.id = j.value("id", id);
    item.originalPath = j.value("originalPath", "");
    item.storedPath = j.value("storedPath", "");
    item.sizeGB = j.value("sizeGB", 0.0);
    item.category = j.value("category", "");
    item.quarantinedAt = j.value("quarantinedAt", "");
    item.retainDays = j.value("retainDays", 30);
    item.expireAt = j.value("expireAt", "");
    return item;
  } catch (...) {
    return std::nullopt;
  }
}

bool IsExpired(const QuarantineItem& item) {
  if (item.expireAt.size() < 10) return false;
  return item.expireAt.substr(0, 10) <= NowIso().substr(0, 10);
}

} // namespace

bool InitQuarantine(const std::string& rootDir, std::string* errorOut) {
  std::lock_guard<std::mutex> lock(g_qmu);
  g_root = rootDir;
  std::error_code ec;
  fs::create_directories(g_root, ec);
  if (ec) {
    if (errorOut) *errorOut = "无法创建隔离区: " + rootDir;
    return false;
  }
  Logger::Info("quarantine.init", "隔离区: " + g_root);
  return true;
}

std::string QuarantineRoot() { return g_root; }

DeleteResult QuarantinePath(const std::string& path,
                            double sizeGB,
                            const std::string& category,
                            int retainDays) {
  DeleteResult r;
  r.path = path;

  if (CleanerIsBlockedPath(path)) {
    r.status = "failed";
    r.error = "拒绝隔离受保护路径：" + path;
    return r;
  }

  DWORD attrCheck = GetFileAttributesW(Utf8ToWide(path).c_str());
  if (attrCheck != INVALID_FILE_ATTRIBUTES && (attrCheck & FILE_ATTRIBUTE_REPARSE_POINT)) {
    r.status = "failed";
    r.error = "拒绝隔离重解析点/联接：" + path;
    return r;
  }

  // Temp: keep product rule — clear contents, do not move the folder away
  if (CleanerIsTempPath(path)) {
    auto cleaned = DeletePaths({path});
    return cleaned.empty() ? DeleteResult{path, "failed", "Temp 清理失败"} : cleaned.front();
  }

  if (g_root.empty()) {
    r.status = "failed";
    r.error = "隔离区未初始化";
    return r;
  }

  std::string lower = path;
  for (auto& c : lower) c = (char)tolower((unsigned char)c);
  std::string qroot = g_root;
  for (auto& c : qroot) c = (char)tolower((unsigned char)c);
  if (!qroot.empty() && lower.rfind(qroot, 0) == 0) {
    r.status = "failed";
    r.error = "不能隔离隔离区自身";
    return r;
  }

  if (attrCheck == INVALID_FILE_ATTRIBUTES) {
    r.status = "missing";
    return r;
  }

  int days = (retainDays == 7) ? 7 : 30;
  QuarantineItem item;
  item.id = NewId();
  item.originalPath = path;
  item.sizeGB = sizeGB;
  item.category = category;
  item.quarantinedAt = NowIso();
  item.retainDays = days;
  item.expireAt = AddDaysIso(item.quarantinedAt, days);

  std::error_code ec;
  fs::path src(path);
  fs::path dstDir(StoreDirFor(item.id));
  fs::create_directories(dstDir, ec);
  fs::path dst = dstDir / src.filename();

  fs::rename(src, dst, ec);
  if (ec) {
    ec.clear();
    fs::copy(src, dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) {
      fs::remove_all(dstDir, ec);
      r.status = "failed";
      r.error = "移入隔离区失败（磁盘空间不足或权限不足）：" + path;
      return r;
    }
    ec.clear();
    fs::remove_all(src, ec);
    if (ec) {
      fs::remove_all(dstDir, ec);
      r.status = "failed";
      r.error = "已复制到隔离区但无法移除原路径（可能被占用）：" + path;
      return r;
    }
  }

  item.storedPath = dst.string();
  if (!SaveMeta(item)) {
    fs::rename(dst, src, ec);
    r.status = "failed";
    r.error = "隔离元数据写入失败";
    return r;
  }

  r.status = "quarantined";
  Logger::Info("quarantine.item", "已隔离: " + path + " -> " + item.id);
  return r;
}

std::vector<DeleteResult> QuarantinePaths(const std::vector<std::string>& paths,
                                          const std::vector<ScanItem>& snapshot,
                                          int retainDays) {
  std::unordered_map<std::string, const ScanItem*> map;
  for (const auto& s : snapshot) {
    std::string k = s.path;
    for (auto& c : k) c = (char)tolower((unsigned char)c);
    map[k] = &s;
  }
  std::vector<DeleteResult> out;
  for (const auto& p : paths) {
    std::string k = p;
    for (auto& c : k) c = (char)tolower((unsigned char)c);
    double gb = 0;
    std::string cat;
    if (auto it = map.find(k); it != map.end()) {
      gb = it->second->sizeGB;
      cat = it->second->category;
    }
    out.push_back(QuarantinePath(p, gb, cat, retainDays));
  }
  return out;
}

QuarantineSummary ListQuarantine() {
  QuarantineSummary sum;
  if (g_root.empty()) return sum;
  std::error_code ec;
  for (auto it = fs::directory_iterator(g_root, ec); it != fs::directory_iterator(); ++it) {
    if (!it->is_regular_file()) continue;
    auto name = it->path().filename().string();
    if (name.size() < 6 || name.substr(name.size() - 5) != ".json") continue;
    auto id = name.substr(0, name.size() - 5);
    auto meta = LoadMeta(id);
    if (!meta) continue;
    sum.items.push_back(*meta);
    sum.totalGB += meta->sizeGB;
    sum.count++;
  }
  sum.totalGB = std::round(sum.totalGB * 100.0) / 100.0;
  std::sort(sum.items.begin(), sum.items.end(),
            [](const QuarantineItem& a, const QuarantineItem& b) { return a.quarantinedAt > b.quarantinedAt; });
  return sum;
}

DeleteResult RestoreQuarantineItem(const std::string& id) {
  DeleteResult r;
  r.path = id;
  auto meta = LoadMeta(id);
  if (!meta) {
    r.status = "missing";
    r.error = "隔离项不存在";
    return r;
  }
  r.path = meta->originalPath;
  std::error_code ec;
  fs::path src(meta->storedPath);
  fs::path dst(meta->originalPath);
  if (!fs::exists(src, ec)) {
    r.status = "missing";
    r.error = "隔离区中的文件已丢失";
    return r;
  }
  if (fs::exists(dst, ec)) {
    r.status = "failed";
    r.error = "原路径已存在，无法恢复：" + meta->originalPath;
    return r;
  }
  fs::create_directories(dst.parent_path(), ec);
  fs::rename(src, dst, ec);
  if (ec) {
    ec.clear();
    fs::copy(src, dst, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) {
      r.status = "failed";
      r.error = "恢复失败：" + meta->originalPath;
      return r;
    }
    fs::remove_all(src, ec);
  }
  fs::remove(MetaPathFor(id), ec);
  fs::remove_all(StoreDirFor(id), ec);
  r.status = "restored";
  Logger::Info("quarantine.restore", "已恢复: " + meta->originalPath);
  return r;
}

DeleteResult DestroyQuarantineItem(const std::string& id) {
  DeleteResult r;
  r.path = id;
  auto meta = LoadMeta(id);
  if (!meta) {
    r.status = "missing";
    r.error = "隔离项不存在";
    return r;
  }
  r.path = meta->originalPath;
  std::error_code ec;
  fs::remove_all(meta->storedPath, ec);
  fs::remove_all(StoreDirFor(id), ec);
  fs::remove(MetaPathFor(id), ec);
  r.status = "destroyed";
  Logger::Info("quarantine.destroy", "已销毁隔离项: " + id);
  return r;
}

int PurgeExpiredQuarantine() {
  int n = 0;
  auto sum = ListQuarantine();
  for (const auto& item : sum.items) {
    if (IsExpired(item)) {
      auto r = DestroyQuarantineItem(item.id);
      if (r.status == "destroyed") ++n;
    }
  }
  if (n) Logger::Info("quarantine.purge", "已清理过期隔离项 " + std::to_string(n) + " 个");
  return n;
}
