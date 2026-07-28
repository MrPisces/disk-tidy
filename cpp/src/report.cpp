#include "report.hpp"
#include "logger.hpp"

#include <json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::string NewReportId() {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d-%lu",
           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
           GetTickCount());
  return buf;
}

json ReportToJson(const CleanupReport& r) {
  json j;
  j["id"] = r.id;
  j["createdAt"] = r.createdAt;
  j["expectedFreeGB"] = r.expectedFreeGB;
  j["actualFreedGB"] = r.actualFreedGB;
  j["driveLetters"] = r.driveLetters;
  j["freeBeforeGB"] = r.freeBeforeGB;
  j["freeAfterGB"] = r.freeAfterGB;
  j["summary"] = {
      {"deleted", r.deleted},
      {"cleaned", r.cleaned},
      {"quarantined", r.quarantined},
      {"failed", r.failed},
      {"missing", r.missing},
  };
  j["items"] = json::array();
  for (const auto& it : r.items) {
    j["items"].push_back({
        {"path", it.path},
        {"sizeGB", it.sizeGB},
        {"category", it.category},
        {"status", it.status},
        {"error", it.error.empty() ? nullptr : json(it.error)},
    });
  }
  return j;
}

CleanupReport JsonToReport(const json& j) {
  CleanupReport r;
  r.id = j.value("id", "");
  r.createdAt = j.value("createdAt", "");
  r.expectedFreeGB = j.value("expectedFreeGB", 0.0);
  r.actualFreedGB = j.value("actualFreedGB", 0.0);
  if (j.contains("driveLetters")) r.driveLetters = j["driveLetters"].get<std::vector<std::string>>();
  if (j.contains("freeBeforeGB")) r.freeBeforeGB = j["freeBeforeGB"].get<std::vector<double>>();
  if (j.contains("freeAfterGB")) r.freeAfterGB = j["freeAfterGB"].get<std::vector<double>>();
  if (j.contains("summary")) {
    r.deleted = j["summary"].value("deleted", 0);
    r.cleaned = j["summary"].value("cleaned", 0);
    r.quarantined = j["summary"].value("quarantined", 0);
    r.failed = j["summary"].value("failed", 0);
    r.missing = j["summary"].value("missing", 0);
  }
  if (j.contains("items")) {
    for (const auto& it : j["items"]) {
      ReportItem item;
      item.path = it.value("path", "");
      item.sizeGB = it.value("sizeGB", 0.0);
      item.category = it.value("category", "");
      item.status = it.value("status", "");
      if (it.contains("error") && !it["error"].is_null()) item.error = it["error"].get<std::string>();
      r.items.push_back(item);
    }
  }
  return r;
}

} // namespace

CleanupReport BuildAndSaveReport(const std::vector<DeleteResult>& results,
                                 const std::vector<ScanItem>& beforeItems,
                                 const std::vector<std::string>& driveLetters,
                                 const std::vector<double>& freeBefore,
                                 const std::vector<double>& freeAfter,
                                 const std::string& reportsDir) {
  CleanupReport r;
  r.id = NewReportId();
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char ts[64];
  snprintf(ts, sizeof(ts), "%04d-%02d-%02dT%02d:%02d:%02d",
           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  r.createdAt = ts;
  r.driveLetters = driveLetters;
  r.freeBeforeGB = freeBefore;
  r.freeAfterGB = freeAfter;

  std::unordered_map<std::string, const ScanItem*> byPath;
  for (const auto& item : beforeItems) {
    std::string key = item.path;
    for (auto& c : key) c = (char)tolower((unsigned char)c);
    byPath[key] = &item;
  }

  for (const auto& dr : results) {
    ReportItem it;
    it.path = dr.path;
    it.status = dr.status;
    it.error = dr.error;
    std::string key = dr.path;
    for (auto& c : key) c = (char)tolower((unsigned char)c);
    if (auto f = byPath.find(key); f != byPath.end()) {
      it.sizeGB = f->second->sizeGB;
      it.category = f->second->category;
    }
    if (dr.status == "deleted") {
      ++r.deleted;
      r.expectedFreeGB += it.sizeGB;
    } else if (dr.status == "cleaned") {
      ++r.cleaned;
      r.expectedFreeGB += it.sizeGB;
    } else if (dr.status == "quarantined") {
      ++r.quarantined;
      r.expectedFreeGB += it.sizeGB;
    } else if (dr.status == "missing") {
      ++r.missing;
    } else {
      ++r.failed;
    }
    r.items.push_back(it);
  }

  r.expectedFreeGB = std::round(r.expectedFreeGB * 100.0) / 100.0;
  double freed = 0;
  const size_t n = std::min(freeBefore.size(), freeAfter.size());
  for (size_t i = 0; i < n; ++i) freed += (freeAfter[i] - freeBefore[i]);
  r.actualFreedGB = std::round(freed * 100.0) / 100.0;

  std::error_code ec;
  fs::create_directories(reportsDir, ec);
  const std::string file = reportsDir + "\\report-" + r.id + ".json";
  std::ofstream ofs(file, std::ios::binary);
  if (ofs) {
    const auto body = ReportToJson(r).dump(2);
    ofs.write(body.data(), (std::streamsize)body.size());
  }

  Logger::Info("report.saved", "清理报告已保存: " + r.id + " expected=" + std::to_string(r.expectedFreeGB) +
                                   "GB actual=" + std::to_string(r.actualFreedGB) + "GB");
  return r;
}

std::vector<CleanupReport> ListRecentReports(const std::string& reportsDir, int limit) {
  std::vector<std::pair<std::string, CleanupReport>> rows;
  std::error_code ec;
  if (!fs::exists(reportsDir, ec)) return {};
  for (auto it = fs::directory_iterator(reportsDir, ec); it != fs::directory_iterator(); ++it) {
    if (!it->is_regular_file()) continue;
    const auto name = it->path().filename().string();
    if (name.rfind("report-", 0) != 0 || name.size() < 12) continue;
    std::ifstream ifs(it->path());
    if (!ifs) continue;
    try {
      json j;
      ifs >> j;
      rows.push_back({name, JsonToReport(j)});
    } catch (...) {
    }
  }
  std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<CleanupReport> out;
  for (int i = 0; i < (int)rows.size() && i < limit; ++i) out.push_back(rows[i].second);
  return out;
}

CleanupReport LoadReport(const std::string& reportsDir, const std::string& id) {
  const std::string file = reportsDir + "\\report-" + id + ".json";
  std::ifstream ifs(file);
  if (!ifs) return {};
  try {
    json j;
    ifs >> j;
    return JsonToReport(j);
  } catch (...) {
    return {};
  }
}
