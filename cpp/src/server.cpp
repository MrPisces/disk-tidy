#include "server.hpp"
#include "scanner.hpp"
#include "cleaner.hpp"
#include "quarantine.hpp"
#include "logger.hpp"
#include "opener.hpp"
#include "rules.hpp"
#include "report.hpp"
#include "common.hpp"

#include <httplib.h>
#include <json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>

using json = nlohmann::json;

namespace {

struct ScanState {
  std::mutex mu;
  bool running = false;
  std::string progress;
  int current = 0;
  int total = 0;
  int percent = 0;
  std::optional<int> etaSeconds;
  std::string phase = "idle";
  std::vector<ScanItem> results;
  std::string startedAt;
  std::string finishedAt;
  std::string error;
};

ScanState g_scan;
ServerPaths g_paths;
CleanupReport g_lastReport;

struct CleanupState {
  std::mutex mu;
  bool running = false;
  bool cancelRequested = false;
  std::string mode;
  std::string progress;
  std::string currentPath;
  int current = 0;
  int total = 0;
  int percent = 0;
  std::string phase = "idle"; // idle/running/done/cancelled/error
  std::vector<DeleteResult> results;
  CleanupReport report;
  std::string error;
  int quarantineCount = 0;
  double quarantineGB = 0;
};

CleanupState g_cleanup;

json ReportToApiJson(const CleanupReport& r);

json CleanupStateToJson() {
  std::lock_guard<std::mutex> lock(g_cleanup.mu);
  json arr = json::array();
  for (const auto& r : g_cleanup.results) {
    arr.push_back({{"path", r.path},
                   {"status", r.status},
                   {"error", r.error.empty() ? nullptr : json(r.error)}});
  }
  json j;
  j["running"] = g_cleanup.running;
  j["mode"] = g_cleanup.mode;
  j["progress"] = g_cleanup.progress;
  j["currentPath"] = g_cleanup.currentPath;
  j["current"] = g_cleanup.current;
  j["total"] = g_cleanup.total;
  j["percent"] = g_cleanup.percent;
  j["phase"] = g_cleanup.phase;
  if (g_cleanup.error.empty()) j["error"] = nullptr;
  else j["error"] = g_cleanup.error;
  j["results"] = arr;
  j["quarantineRoot"] = QuarantineRoot();
  j["quarantine"] = {{"count", g_cleanup.quarantineCount}, {"totalGB", g_cleanup.quarantineGB}};
  if (!g_cleanup.report.id.empty()) j["report"] = ReportToApiJson(g_cleanup.report);
  else j["report"] = nullptr;
  return j;
}

std::string NowIsoLocal() {
  SYSTEMTIME st{};
  GetLocalTime(&st);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d",
           st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buf;
}

json ItemToJson(const ScanItem& item) {
  json j;
  j["path"] = item.path;
  j["sizeGB"] = item.sizeGB;
  j["sizeBytes"] = item.sizeBytes;
  if (item.lastActivity) j["lastActivity"] = *item.lastActivity;
  else j["lastActivity"] = nullptr;
  j["category"] = item.category;
  j["reason"] = item.reason;
  j["risk"] = item.risk;
  j["id"] = item.path;
  return j;
}

json QuarantineItemToJson(const QuarantineItem& item) {
  return json{{"id", item.id},
              {"originalPath", item.originalPath},
              {"storedPath", item.storedPath},
              {"sizeGB", item.sizeGB},
              {"category", item.category},
              {"quarantinedAt", item.quarantinedAt},
              {"retainDays", item.retainDays},
              {"expireAt", item.expireAt}};
}

json ReportToApiJson(const CleanupReport& r) {
  json j;
  j["id"] = r.id;
  j["createdAt"] = r.createdAt;
  j["expectedFreeGB"] = r.expectedFreeGB;
  j["actualFreedGB"] = r.actualFreedGB;
  j["driveLetters"] = r.driveLetters;
  j["freeBeforeGB"] = r.freeBeforeGB;
  j["freeAfterGB"] = r.freeAfterGB;
  j["summary"] = {{"deleted", r.deleted},
                  {"cleaned", r.cleaned},
                  {"quarantined", r.quarantined},
                  {"failed", r.failed},
                  {"missing", r.missing}};
  j["items"] = json::array();
  for (const auto& it : r.items) {
    j["items"].push_back({{"path", it.path},
                          {"sizeGB", it.sizeGB},
                          {"category", it.category},
                          {"status", it.status},
                          {"error", it.error.empty() ? nullptr : json(it.error)}});
  }
  return j;
}

json ScanStateToJson() {
  std::lock_guard<std::mutex> lock(g_scan.mu);
  json j;
  j["running"] = g_scan.running;
  j["progress"] = g_scan.progress;
  j["current"] = g_scan.current;
  j["total"] = g_scan.total;
  j["percent"] = g_scan.percent;
  if (g_scan.etaSeconds) j["etaSeconds"] = *g_scan.etaSeconds;
  else j["etaSeconds"] = nullptr;
  j["phase"] = g_scan.phase;
  j["startedAt"] = g_scan.startedAt;
  j["finishedAt"] = g_scan.finishedAt;
  if (g_scan.error.empty()) j["error"] = nullptr;
  else j["error"] = g_scan.error;
  j["ruleset"] = ActiveRulesetVersion();
  j["results"] = json::array();
  for (const auto& item : g_scan.results) j["results"].push_back(ItemToJson(item));
  return j;
}

std::string MimeType(const std::string& path) {
  auto ends = [&](const char* s) {
    const size_t n = strlen(s);
    return path.size() >= n && path.compare(path.size() - n, n, s) == 0;
  };
  if (ends(".html")) return "text/html; charset=utf-8";
  if (ends(".js")) return "application/javascript; charset=utf-8";
  if (ends(".css")) return "text/css; charset=utf-8";
  if (ends(".svg")) return "image/svg+xml";
  if (ends(".png")) return "image/png";
  if (ends(".ico")) return "image/x-icon";
  return "application/octet-stream";
}

bool ReadFileBinary(const std::string& path, std::string& out) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) return false;
  std::ostringstream ss;
  ss << ifs.rdbuf();
  out = ss.str();
  return true;
}

double FreeGBForDrive(const std::string& letter) {
  if (letter.empty()) return 0;
  std::wstring root = Utf8ToWide(letter.substr(0, 1) + ":\\");
  ULARGE_INTEGER freeBytes{}, total{}, totalFree{};
  if (!GetDiskFreeSpaceExW(root.c_str(), &freeBytes, &total, &totalFree)) return 0;
  return std::round((freeBytes.QuadPart / (1024.0 * 1024.0 * 1024.0)) * 100.0) / 100.0;
}

void RemoveSuccessfulFromScanResults(const std::vector<DeleteResult>& results) {
  std::lock_guard<std::mutex> lock(g_scan.mu);
  std::set<std::string> removed;
  for (const auto& r : results) {
    if (r.status == "deleted" || r.status == "cleaned" || r.status == "quarantined") {
      std::string key = r.path;
      for (auto& c : key) c = (char)tolower((unsigned char)c);
      removed.insert(key);
    }
  }
  g_scan.results.erase(std::remove_if(g_scan.results.begin(), g_scan.results.end(),
                                      [&](const ScanItem& item) {
                                        std::string key = item.path;
                                        for (auto& c : key) c = (char)tolower((unsigned char)c);
                                        return removed.count(key) > 0;
                                      }),
                       g_scan.results.end());
}

std::string ToLowerCopy(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

bool ParseMinGB(const json& body, double* out) {
  if (!out) return false;
  if (!body.contains("minGB")) {
    *out = 0.5;
    return true;
  }
  if (body["minGB"].is_number()) {
    *out = body["minGB"].get<double>();
  } else if (body["minGB"].is_string()) {
    try {
      *out = std::stod(body["minGB"].get<std::string>());
    } catch (...) {
      return false;
    }
  } else {
    return false;
  }
  if (*out <= 0) *out = 0.5;
  return true;
}

} // namespace

int RunHttpServer(const ServerPaths& paths, int port) {
  g_paths = paths;
  httplib::Server svr;

  svr.Get("/api/drives", [](const httplib::Request&, httplib::Response& res) {
    try {
      auto drives = ListDrives();
      json arr = json::array();
      for (const auto& d : drives) {
        arr.push_back({{"name", d.name}, {"usedGB", d.usedGB}, {"freeGB", d.freeGB}, {"totalGB", d.totalGB}});
      }
      Logger::Info("drives.list", "读取到 " + std::to_string(drives.size()) + " 个磁盘");
      res.set_content(json{{"drives", arr}}.dump(), "application/json; charset=utf-8");
    } catch (const std::exception& ex) {
      Logger::Error("drives.list", ex.what());
      res.status = 500;
      res.set_content(json{{"error", ex.what()}}.dump(), "application/json; charset=utf-8");
    }
  });

  svr.Get("/api/scan/status", [](const httplib::Request&, httplib::Response& res) {
    res.set_content(ScanStateToJson().dump(), "application/json; charset=utf-8");
  });

  svr.Get("/api/meta", [](const httplib::Request&, httplib::Response& res) {
    auto q = ListQuarantine();
    res.set_content(json{{"product", "DiskTidy"},
                         {"subtitle", "大文件夹风险清理"},
                         {"ruleset", ActiveRulesetVersion()},
                         {"hasUserRules", HasUserRuleset()},
                         {"elevated", IsRunningElevated()},
                         {"quarantine",
                          {{"count", q.count},
                           {"totalGB", q.totalGB},
                           {"root", QuarantineRoot()}}}}
                        .dump(),
                    "application/json; charset=utf-8");
  });

  svr.Get("/api/reports/latest", [](const httplib::Request&, httplib::Response& res) {
    if (g_lastReport.id.empty()) {
      auto list = ListRecentReports(g_paths.reportsDir, 1);
      if (!list.empty()) g_lastReport = list.front();
    }
    if (g_lastReport.id.empty()) {
      res.set_content(json{{"report", nullptr}}.dump(), "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"report", ReportToApiJson(g_lastReport)}}.dump(), "application/json; charset=utf-8");
  });

  svr.Get("/api/reports", [](const httplib::Request&, httplib::Response& res) {
    auto list = ListRecentReports(g_paths.reportsDir, 20);
    json arr = json::array();
    for (const auto& r : list) arr.push_back(ReportToApiJson(r));
    res.set_content(json{{"reports", arr}}.dump(), "application/json; charset=utf-8");
  });

  svr.Get("/api/rules/export", [](const httplib::Request&, httplib::Response& res) {
    std::string body, err;
    if (!ExportPrimaryRuleset(&body, &err)) {
      res.status = 500;
      res.set_content(json{{"error", err.empty() ? "导出失败" : err}}.dump(), "application/json; charset=utf-8");
      return;
    }
    res.set_header("Content-Disposition", "attachment; filename=\"disktidy-ruleset-v1.json\"");
    res.set_content(body, "application/json; charset=utf-8");
  });

  svr.Post("/api/rules/import", [](const httplib::Request& req, httplib::Response& res) {
    std::string err;
    if (!ImportUserRuleset(req.body, &err)) {
      res.status = 400;
      res.set_content(json{{"error", err.empty() ? "导入失败" : err}}.dump(), "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"ok", true},
                         {"ruleset", ActiveRulesetVersion()},
                         {"hasUserRules", HasUserRuleset()},
                         {"message", "用户规则已导入，下次扫描将生效"}}
                        .dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/rules/clear-user", [](const httplib::Request&, httplib::Response& res) {
    std::string err;
    if (!ClearUserRuleset(&err)) {
      res.status = 500;
      res.set_content(json{{"error", err.empty() ? "清除失败" : err}}.dump(), "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"ok", true},
                         {"ruleset", ActiveRulesetVersion()},
                         {"hasUserRules", false},
                         {"message", "已清除用户规则"}}
                        .dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/elevate", [](const httplib::Request&, httplib::Response& res) {
    if (IsRunningElevated()) {
      res.set_content(json{{"ok", true}, {"elevated", true}, {"message", "当前已是管理员权限"}}.dump(),
                      "application/json; charset=utf-8");
      return;
    }
    std::string err;
    if (!RelaunchElevated(&err)) {
      res.status = 400;
      res.set_content(json{{"error", err.empty() ? "提权失败" : err}}.dump(), "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"ok", true},
                         {"message", "已启动管理员实例，请关闭当前窗口后继续使用新窗口"}}
                        .dump(),
                    "application/json; charset=utf-8");
  });

  svr.Get("/api/quarantine", [](const httplib::Request&, httplib::Response& res) {
    auto sum = ListQuarantine();
    json arr = json::array();
    for (const auto& it : sum.items) arr.push_back(QuarantineItemToJson(it));
    res.set_content(json{{"items", arr}, {"count", sum.count}, {"totalGB", sum.totalGB}, {"root", QuarantineRoot()}}.dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/quarantine/restore", [](const httplib::Request& req, httplib::Response& res) {
    json body = json::parse(req.body, nullptr, false);
    if (body.is_discarded()) {
      res.status = 400;
      res.set_content(json{{"error", "无效 JSON"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    std::string id = body.value("id", "");
    if (id.empty()) {
      res.status = 400;
      res.set_content(json{{"error", "缺少隔离项 ID"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    auto r = RestoreQuarantineItem(id);
    if (r.status != "restored") {
      res.status = r.status == "missing" ? 404 : 500;
      res.set_content(json{{"error", r.error.empty() ? "恢复失败" : r.error},
                           {"result", {{"path", r.path}, {"status", r.status}}}}
                          .dump(),
                      "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"ok", true}, {"result", {{"path", r.path}, {"status", r.status}}}}.dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/quarantine/destroy", [](const httplib::Request& req, httplib::Response& res) {
    json body = json::parse(req.body, nullptr, false);
    if (body.is_discarded()) {
      res.status = 400;
      res.set_content(json{{"error", "无效 JSON"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    if (!body.value("confirmed", false)) {
      res.status = 400;
      res.set_content(json{{"error", "请先确认销毁"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    std::string id = body.value("id", "");
    if (id.empty()) {
      res.status = 400;
      res.set_content(json{{"error", "缺少隔离项 ID"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    auto r = DestroyQuarantineItem(id);
    if (r.status != "destroyed") {
      res.status = r.status == "missing" ? 404 : 500;
      res.set_content(json{{"error", r.error.empty() ? "销毁失败" : r.error}}.dump(),
                      "application/json; charset=utf-8");
      return;
    }
    res.set_content(json{{"ok", true}, {"result", {{"path", r.path}, {"status", r.status}}}}.dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/scan/cancel", [](const httplib::Request&, httplib::Response& res) {
    {
      std::lock_guard<std::mutex> lock(g_scan.mu);
      if (!g_scan.running) {
        res.set_content(json{{"ok", true}, {"message", "当前没有进行中的扫描"}}.dump(),
                        "application/json; charset=utf-8");
        return;
      }
    }
    RequestScanCancel();
    Logger::Info("scan.cancel", "用户请求取消扫描");
    res.set_content(json{{"ok", true}, {"message", "已请求取消扫描"}}.dump(),
                    "application/json; charset=utf-8");
  });

  svr.Post("/api/scan", [](const httplib::Request& req, httplib::Response& res) {
    json body = json::parse(req.body, nullptr, false);
    if (body.is_discarded()) {
      res.status = 400;
      res.set_content(json{{"error", "无效 JSON"}}.dump(), "application/json; charset=utf-8");
      return;
    }

    std::vector<std::string> drives;
    if (body.contains("drives") && body["drives"].is_array()) {
      for (const auto& d : body["drives"]) drives.push_back(d.get<std::string>());
    }
    double minGB = 0.5;
    if (!ParseMinGB(body, &minGB)) {
      res.status = 400;
      res.set_content(json{{"error", "无效的最小体积"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    if (drives.empty()) {
      Logger::Warn("scan.reject", "未选择磁盘");
      res.status = 400;
      res.set_content(json{{"error", "请至少选择一个磁盘"}}.dump(), "application/json; charset=utf-8");
      return;
    }

    {
      std::lock_guard<std::mutex> lock(g_scan.mu);
      if (g_scan.running) {
        Logger::Warn("scan.reject", "扫描正在进行中");
        res.status = 409;
        res.set_content(json{{"error", "扫描正在进行中"}}.dump(), "application/json; charset=utf-8");
        return;
      }
      ResetScanCancel();
      g_scan.running = true;
      g_scan.progress = "开始扫描…";
      g_scan.current = 0;
      g_scan.total = 0;
      g_scan.percent = 0;
      g_scan.etaSeconds = std::nullopt;
      g_scan.phase = "collect";
      g_scan.results.clear();
      g_scan.startedAt = NowIsoLocal();
      g_scan.finishedAt.clear();
      g_scan.error.clear();
    }

    Logger::Info("scan.start", "开始扫描");
    res.set_content(json{{"ok", true}, {"message", "扫描已开始"}}.dump(), "application/json; charset=utf-8");

    std::thread([drives, minGB]() {
      std::string lastPhase;
      int lastBucket = -1;
      std::string finalPhase = "done";
      try {
        auto results = ScanDrives(drives, minGB, [&](const ProgressInfo& info) {
          std::lock_guard<std::mutex> lock(g_scan.mu);
          g_scan.progress = info.message;
          g_scan.current = info.current;
          g_scan.total = info.total;
          g_scan.percent = info.percent;
          g_scan.etaSeconds = info.etaSeconds;
          g_scan.phase = info.phase;
          if (info.phase == "cancelled") finalPhase = "cancelled";
          const int bucket = (info.percent) / 25;
          if (info.phase != lastPhase || bucket != lastBucket) {
            lastPhase = info.phase;
            lastBucket = bucket;
            Logger::Info("scan.progress", info.message.empty() ? "扫描进行中" : info.message);
          }
        });
        std::lock_guard<std::mutex> lock(g_scan.mu);
        g_scan.results = std::move(results);
        if (finalPhase == "cancelled" || IsScanCancelRequested()) {
          g_scan.phase = "cancelled";
          if (g_scan.progress.find("取消") == std::string::npos) {
            g_scan.progress = "扫描已取消，已返回 " + std::to_string(g_scan.results.size()) + " 项";
          }
          Logger::Info("scan.cancelled", "扫描取消，共 " + std::to_string(g_scan.results.size()) + " 项");
        } else {
          g_scan.percent = 100;
          g_scan.etaSeconds = 0;
          g_scan.phase = "done";
          Logger::Info("scan.done", "扫描完成，共 " + std::to_string(g_scan.results.size()) + " 项");
        }
      } catch (const std::exception& ex) {
        std::lock_guard<std::mutex> lock(g_scan.mu);
        g_scan.error = ex.what();
        g_scan.progress = "扫描失败";
        g_scan.phase = "error";
        Logger::Error("scan.error", ex.what());
      }
      std::lock_guard<std::mutex> lock(g_scan.mu);
      g_scan.running = false;
      g_scan.finishedAt = NowIsoLocal();
    }).detach();
  });

  svr.Post("/api/open", [](const httplib::Request& req, httplib::Response& res) {
    json body = json::parse(req.body, nullptr, false);
    if (body.is_discarded()) {
      res.status = 400;
      res.set_content(json{{"error", "无效 JSON"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    std::string target = body.value("path", "");
    while (!target.empty() && (target.front() == ' ' || target.front() == '\t')) target.erase(target.begin());
    while (!target.empty() && (target.back() == ' ' || target.back() == '\t')) target.pop_back();
    if (target.empty()) {
      Logger::Warn("open.reject", "未提供路径");
      res.status = 400;
      res.set_content(json{{"error", "未提供路径"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    Logger::Info("open.request", "收到打开请求: " + target);
    std::string err;
    if (!OpenFolderForeground(target, &err)) {
      const int status = (err.find("不存在") != std::string::npos) ? 404 : 500;
      res.status = status;
      res.set_content(json{{"error", err.empty() ? "无法打开目录" : err}}.dump(),
                      "application/json; charset=utf-8");
      return;
    }
    Logger::Info("open.done", "已发起打开: " + target);
    res.set_content(json{{"ok", true}, {"path", target}}.dump(), "application/json; charset=utf-8");
  });

  svr.Get("/api/delete/status", [](const httplib::Request&, httplib::Response& res) {
    res.set_content(CleanupStateToJson().dump(), "application/json; charset=utf-8");
  });

  svr.Post("/api/delete/cancel", [](const httplib::Request&, httplib::Response& res) {
    {
      std::lock_guard<std::mutex> lock(g_cleanup.mu);
      if (!g_cleanup.running) {
        res.set_content(json{{"ok", true}, {"message", "当前没有进行中的清理"}}.dump(),
                        "application/json; charset=utf-8");
        return;
      }
      g_cleanup.cancelRequested = true;
      g_cleanup.progress = "正在取消…";
    }
    Logger::Info("delete.cancel", "用户请求取消清理");
    res.set_content(json{{"ok", true}, {"message", "已请求取消"}}.dump(), "application/json; charset=utf-8");
  });

  svr.Post("/api/delete", [](const httplib::Request& req, httplib::Response& res) {
    {
      std::lock_guard<std::mutex> clock(g_cleanup.mu);
      if (g_cleanup.running) {
        res.status = 409;
        res.set_content(json{{"error", "清理正在进行中"}}.dump(), "application/json; charset=utf-8");
        return;
      }
    }
    {
      std::lock_guard<std::mutex> slock(g_scan.mu);
      if (g_scan.running) {
        res.status = 409;
        res.set_content(json{{"error", "扫描进行中，请等待结束后再清理"}}.dump(),
                        "application/json; charset=utf-8");
        return;
      }
    }

    json body = json::parse(req.body, nullptr, false);
    if (body.is_discarded()) {
      res.status = 400;
      res.set_content(json{{"error", "无效 JSON"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    if (!body.value("confirmed", false)) {
      Logger::Warn("delete.reject", "缺少二次确认");
      res.status = 400;
      res.set_content(json{{"error", "请先二次确认后再清理"}}.dump(), "application/json; charset=utf-8");
      return;
    }

    std::string mode = body.value("mode", "quarantine");
    for (auto& c : mode) c = (char)tolower((unsigned char)c);
    if (mode != "quarantine" && mode != "permanent") mode = "quarantine";

    if (mode == "permanent") {
      bool permanentConfirmed = false;
      if (body.contains("permanentConfirmed")) {
        const auto& v = body["permanentConfirmed"];
        if (v.is_boolean()) permanentConfirmed = v.get<bool>();
        else if (v.is_number_integer()) permanentConfirmed = v.get<int>() != 0;
        else if (v.is_string()) {
          const auto s = v.get<std::string>();
          permanentConfirmed = (s == "1" || s == "true" || s == "True");
        }
      }
      if (!permanentConfirmed) {
        Logger::Warn("delete.reject", "永久删除缺少额外确认");
        res.status = 400;
        res.set_content(json{{"error", "永久删除需额外确认"}}.dump(), "application/json; charset=utf-8");
        return;
      }
    }

    int retainDays = body.value("retainDays", 30);
    if (retainDays != 7) retainDays = 30;

    std::vector<std::string> paths;
    if (body.contains("paths") && body["paths"].is_array()) {
      for (const auto& p : body["paths"]) paths.push_back(p.get<std::string>());
    }
    if (paths.empty()) {
      Logger::Warn("delete.reject", "未选择任何路径");
      res.status = 400;
      res.set_content(json{{"error", "未选择任何路径"}}.dump(), "application/json; charset=utf-8");
      return;
    }
    if (paths.size() > 50) {
      Logger::Warn("delete.reject", "超过单次清理上限");
      res.status = 400;
      res.set_content(json{{"error", "单次最多清理 50 项"}}.dump(), "application/json; charset=utf-8");
      return;
    }

    std::vector<std::string> driveLetters;
    if (body.contains("drives") && body["drives"].is_array()) {
      for (const auto& d : body["drives"]) driveLetters.push_back(d.get<std::string>());
    }

    std::vector<ScanItem> snapshot;
    {
      std::lock_guard<std::mutex> lock(g_scan.mu);
      snapshot = g_scan.results;
    }

    std::unordered_map<std::string, const ScanItem*> allowed;
    for (const auto& s : snapshot) allowed[ToLowerCopy(s.path)] = &s;

    for (const auto& p : paths) {
      auto it = allowed.find(ToLowerCopy(p));
      if (it == allowed.end()) {
        Logger::Warn("delete.reject", "路径不在最近扫描结果中: " + p);
        res.status = 400;
        res.set_content(json{{"error", "只能清理最近一次扫描结果中的路径：" + p}}.dump(),
                        "application/json; charset=utf-8");
        return;
      }
    }

    std::vector<double> freeBefore;
    for (const auto& d : driveLetters) freeBefore.push_back(FreeGBForDrive(d));

    {
      std::lock_guard<std::mutex> lock(g_cleanup.mu);
      g_cleanup.running = true;
      g_cleanup.cancelRequested = false;
      g_cleanup.mode = mode;
      g_cleanup.progress = mode == "quarantine" ? "开始移入隔离区…" : "开始永久删除…";
      g_cleanup.currentPath.clear();
      g_cleanup.current = 0;
      g_cleanup.total = (int)paths.size();
      g_cleanup.percent = 0;
      g_cleanup.phase = "running";
      g_cleanup.results.clear();
      g_cleanup.report = {};
      g_cleanup.error.clear();
      auto q = ListQuarantine();
      g_cleanup.quarantineCount = q.count;
      g_cleanup.quarantineGB = q.totalGB;
    }

    Logger::Info("delete.start",
                 (mode == "quarantine" ? "准备隔离 " : "准备永久删除 ") + std::to_string(paths.size()) + " 项");

    res.set_content(json{{"ok", true},
                         {"message", "清理已开始"},
                         {"quarantineRoot", QuarantineRoot()},
                         {"mode", mode},
                         {"total", paths.size()}}
                        .dump(),
                    "application/json; charset=utf-8");

    std::thread([paths, snapshot, driveLetters, freeBefore, mode, retainDays]() {
      std::vector<DeleteResult> results;
      results.reserve(paths.size());
      bool cancelled = false;

      std::unordered_map<std::string, const ScanItem*> map;
      for (const auto& s : snapshot) {
        map[ToLowerCopy(s.path)] = &s;
      }

      for (size_t i = 0; i < paths.size(); ++i) {
        {
          std::lock_guard<std::mutex> lock(g_cleanup.mu);
          if (g_cleanup.cancelRequested) {
            cancelled = true;
            break;
          }
          g_cleanup.current = (int)i + 1;
          g_cleanup.total = (int)paths.size();
          g_cleanup.percent = (int)std::round(((i + 1) * 100.0) / paths.size());
          g_cleanup.currentPath = paths[i];
          g_cleanup.progress = (mode == "quarantine" ? "正在隔离：" : "正在删除：") + paths[i];
        }

        DeleteResult one;
        if (mode == "quarantine") {
          double gb = 0;
          std::string cat;
          if (auto it = map.find(ToLowerCopy(paths[i])); it != map.end()) {
            gb = it->second->sizeGB;
            cat = it->second->category;
          }
          one = QuarantinePath(paths[i], gb, cat, retainDays);
        } else {
          auto batch = DeletePaths({paths[i]});
          one = batch.empty() ? DeleteResult{paths[i], "failed", "删除失败"} : batch.front();
        }
        results.push_back(one);

        {
          std::lock_guard<std::mutex> lock(g_cleanup.mu);
          g_cleanup.results = results;
        }
      }

      try {
        RemoveSuccessfulFromScanResults(results);

        std::vector<double> freeAfter;
        for (const auto& d : driveLetters) freeAfter.push_back(FreeGBForDrive(d));

        auto report = BuildAndSaveReport(results, snapshot, driveLetters, freeBefore, freeAfter, g_paths.reportsDir);
        g_lastReport = report;
        auto q = ListQuarantine();

        int failed = 0, okCount = 0;
        for (const auto& r : results) {
          if (r.status == "failed" || r.status == "partial") ++failed;
          if (r.status == "deleted" || r.status == "cleaned" || r.status == "quarantined") ++okCount;
        }

        {
          std::lock_guard<std::mutex> lock(g_cleanup.mu);
          g_cleanup.results = std::move(results);
          g_cleanup.report = std::move(report);
          g_cleanup.quarantineCount = q.count;
          g_cleanup.quarantineGB = q.totalGB;
          g_cleanup.percent = cancelled ? g_cleanup.percent : 100;
          if (cancelled) {
            g_cleanup.phase = "cancelled";
            g_cleanup.progress = "已取消，已处理 " + std::to_string(g_cleanup.results.size()) + " 项";
            Logger::Info("delete.cancelled", g_cleanup.progress);
          } else {
            g_cleanup.phase = "done";
            g_cleanup.progress = "清理完成";
            if (failed > 0) Logger::Warn("delete.done", "清理完成，失败 " + std::to_string(failed) + " 项");
            else Logger::Info("delete.done", "清理完成，成功处理 " + std::to_string(okCount) + " 项");
          }
          g_cleanup.running = false;
          g_cleanup.currentPath.clear();
        }
      } catch (const std::exception& ex) {
        Logger::Error("delete.error", ex.what());
        std::lock_guard<std::mutex> lock(g_cleanup.mu);
        g_cleanup.error = ex.what();
        g_cleanup.phase = "error";
        g_cleanup.progress = "清理失败";
        g_cleanup.running = false;
      }
    }).detach();
  });

  auto serveFile = [&](const std::string& rel, httplib::Response& res) {
    std::string full = g_paths.webRoot;
    if (!full.empty() && full.back() != '\\' && full.back() != '/') full.push_back('\\');
    full += rel;
    std::string body;
    if (!ReadFileBinary(full, body)) {
      res.status = 404;
      res.set_content("Not Found", "text/plain");
      return;
    }
    res.set_content(body, MimeType(rel));
  };

  svr.Get("/", [&](const httplib::Request&, httplib::Response& res) { serveFile("index.html", res); });
  svr.Get(R"(/(.+))", [&](const httplib::Request& req, httplib::Response& res) {
    std::string rel = req.matches[1];
    if (rel.find("..") != std::string::npos) {
      res.status = 400;
      res.set_content("Bad Request", "text/plain");
      return;
    }
    serveFile(rel, res);
  });

  Logger::Info("server.start", "DiskTidy 已启动: http://127.0.0.1:" + std::to_string(port));
  Logger::Info("server.meta", "规则包=" + ActiveRulesetVersion() + " 隔离区=" + QuarantineRoot() +
                                  " 日志=" + Logger::LogDir());

  if (!svr.listen("127.0.0.1", port)) {
    Logger::Error("server.port_in_use", "端口 " + std::to_string(port) + " 已被占用。请关闭旧进程后重试。");
    return 1;
  }
  return 0;
}
