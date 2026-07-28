#include "rules.hpp"
#include "logger.hpp"

#include <json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <regex>
#include <sstream>
#include <vector>

using json = nlohmann::json;

namespace {

struct CompiledRule {
  std::string id;
  std::string category;
  std::string risk;
  std::string reason;
  std::wregex re;
};

struct Heuristics {
  double staleLargeSafeGB = 1;
  int staleLargeSafeDays = 730;
  double staleHugeMediaGB = 5;
  int staleHugeMediaDays = 730;
  double staleReviewGB = 2;
  int staleReviewDays = 365;
  int recentKeepDays = 90;
  std::string staleLargeSafeReason = "超过 2 年未写入的较大目录";
  std::string staleHugeMediaReason = "超过 2 年未写入的大体积内容";
  std::string staleReviewReason = "约 1 年以上未写入，建议人工确认";
  std::string recentKeepReason = "近 3 个月仍有写入，建议保留";
  std::string defaultReviewReason = "体积较大，建议人工确认";
};

std::mutex g_mu;
std::vector<CompiledRule> g_keep;
std::vector<CompiledRule> g_personal;
std::vector<CompiledRule> g_safe;
std::vector<CompiledRule> g_media;
Heuristics g_h;
std::string g_version = "builtin";
std::string g_rulesDir;
bool g_hasUser = false;
bool g_ready = false;

ClassifyResult Make(const std::string& cat, const std::string& reason, const std::string& risk) {
  Category c = Category::Review;
  if (cat == "keep") c = Category::Keep;
  else if (cat == "personal") c = Category::Personal;
  else if (cat == "safe") c = Category::Safe;
  else if (cat == "media") c = Category::Media;
  else if (cat == "review") c = Category::Review;
  return ClassifyResult{c, cat, reason, risk};
}

bool Match(const std::wstring& path, const std::vector<CompiledRule>& rules, CompiledRule* hit) {
  for (const auto& r : rules) {
    if (std::regex_search(path, r.re)) {
      if (hit) *hit = r;
      return true;
    }
  }
  return false;
}

bool LoadOneFile(const std::string& path, bool isPersonal) {
  std::ifstream ifs(path);
  if (!ifs) return false;
  json j;
  try {
    ifs >> j;
  } catch (...) {
    return false;
  }

  if (!isPersonal && j.contains("ruleset")) {
    g_version = j["ruleset"].get<std::string>();
  }

  if (j.contains("heuristics") && !isPersonal) {
    const auto& h = j["heuristics"];
    auto read = [&](const char* key, auto& dstGB, auto& dstDays, std::string& reason) {
      if (!h.contains(key)) return;
      const auto& o = h[key];
      if (o.contains("minSizeGB")) dstGB = o["minSizeGB"].get<double>();
      if (o.contains("minAgeDays")) dstDays = o["minAgeDays"].get<int>();
      if (o.contains("maxAgeDays")) dstDays = o["maxAgeDays"].get<int>();
      if (o.contains("reason")) reason = o["reason"].get<std::string>();
    };
    if (h.contains("staleLargeSafe")) {
      read("staleLargeSafe", g_h.staleLargeSafeGB, g_h.staleLargeSafeDays, g_h.staleLargeSafeReason);
    }
    if (h.contains("staleHugeMedia")) {
      read("staleHugeMedia", g_h.staleHugeMediaGB, g_h.staleHugeMediaDays, g_h.staleHugeMediaReason);
    }
    if (h.contains("staleReview")) {
      read("staleReview", g_h.staleReviewGB, g_h.staleReviewDays, g_h.staleReviewReason);
    }
    if (h.contains("recentKeep")) {
      double dummy = 0;
      read("recentKeep", dummy, g_h.recentKeepDays, g_h.recentKeepReason);
    }
    if (h.contains("defaultReview") && h["defaultReview"].contains("reason")) {
      g_h.defaultReviewReason = h["defaultReview"]["reason"].get<std::string>();
    }
  }

  if (!j.contains("rules") || !j["rules"].is_array()) return true;
  for (const auto& rule : j["rules"]) {
    CompiledRule cr;
    cr.id = rule.value("id", "");
    cr.category = rule.value("category", "review");
    cr.risk = rule.value("risk", "medium");
    cr.reason = rule.value("reason", "匹配规则");
    if (!rule.contains("match") || !rule["match"].contains("pattern")) continue;
    const std::string pat = rule["match"]["pattern"].get<std::string>();
    try {
      cr.re = std::wregex(Utf8ToWide(pat), std::regex::icase);
    } catch (...) {
      Logger::Warn("rules.bad_regex", cr.id + ": " + pat);
      continue;
    }
    if (cr.category == "keep") g_keep.push_back(cr);
    else if (cr.category == "personal") g_personal.push_back(cr);
    else if (cr.category == "safe") g_safe.push_back(cr);
    else if (cr.category == "media") g_media.push_back(cr);
  }
  return true;
}

} // namespace

static bool LoadRulesUnlocked(std::string* errorOut) {
  g_keep.clear();
  g_personal.clear();
  g_safe.clear();
  g_media.clear();
  g_ready = false;
  g_hasUser = false;
  g_version = "builtin";

  const std::string mainPath = g_rulesDir + "\\ruleset-v1.json";
  if (!LoadOneFile(mainPath, false)) {
    if (errorOut) *errorOut = "无法加载规则包: " + mainPath;
    Logger::Error("rules.load", "failed to load " + mainPath);
    return false;
  }

  const char* personalEnv = std::getenv("DISKTIDY_PERSONAL_RULES");
  if (personalEnv && (std::string(personalEnv) == "1" || std::string(personalEnv) == "true")) {
    const std::string personalPath = g_rulesDir + "\\ruleset-personal.json";
    if (LoadOneFile(personalPath, true)) {
      Logger::Info("rules.personal", "已启用个人扩展规则包");
    }
  }

  const std::string userPath = g_rulesDir + "\\ruleset-user.json";
  std::ifstream ufs(userPath);
  if (ufs) {
    ufs.close();
    if (LoadOneFile(userPath, true)) {
      g_hasUser = true;
      Logger::Info("rules.user", "已加载用户导入规则包");
    } else {
      Logger::Warn("rules.user", "用户规则包存在但加载失败");
    }
  }

  g_ready = true;
  Logger::Info("rules.ready", "规则包已加载: " + g_version + (g_hasUser ? " (+user)" : ""));
  return true;
}

bool InitRulesEngine(const std::string& rulesDir, std::string* errorOut) {
  std::lock_guard<std::mutex> lock(g_mu);
  g_rulesDir = rulesDir;
  return LoadRulesUnlocked(errorOut);
}

bool ReloadRulesEngine(std::string* errorOut) {
  std::lock_guard<std::mutex> lock(g_mu);
  if (g_rulesDir.empty()) {
    if (errorOut) *errorOut = "规则目录未初始化";
    return false;
  }
  return LoadRulesUnlocked(errorOut);
}

std::string ActiveRulesetVersion() {
  return g_version;
}

std::string RulesDirectory() {
  return g_rulesDir;
}

bool HasUserRuleset() {
  return g_hasUser;
}

bool ExportPrimaryRuleset(std::string* jsonOut, std::string* errorOut) {
  if (!jsonOut) return false;
  const std::string path = g_rulesDir + "\\ruleset-v1.json";
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) {
    if (errorOut) *errorOut = "找不到主规则包文件";
    return false;
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  *jsonOut = ss.str();
  return true;
}

bool ImportUserRuleset(const std::string& jsonBody, std::string* errorOut) {
  json j;
  try {
    j = json::parse(jsonBody);
  } catch (...) {
    if (errorOut) *errorOut = "规则 JSON 无法解析";
    return false;
  }
  if (!j.contains("rules") || !j["rules"].is_array()) {
    if (errorOut) *errorOut = "规则包缺少 rules 数组";
    return false;
  }
  if (j["rules"].empty()) {
    if (errorOut) *errorOut = "规则包 rules 不能为空";
    return false;
  }
  for (const auto& rule : j["rules"]) {
    if (!rule.contains("match") || !rule["match"].contains("pattern")) {
      if (errorOut) *errorOut = "存在缺少 match.pattern 的规则";
      return false;
    }
    const std::string cat = rule.value("category", "");
    if (cat != "keep" && cat != "personal" && cat != "safe" && cat != "media" && cat != "review") {
      if (errorOut) *errorOut = "不支持的 category: " + cat;
      return false;
    }
  }

  if (g_rulesDir.empty()) {
    if (errorOut) *errorOut = "规则目录未初始化";
    return false;
  }

  // Normalize metadata for user overlay
  if (!j.contains("ruleset")) j["ruleset"] = "user-import";
  if (!j.contains("name")) j["name"] = "DiskTidy User Rules";
  j["enabledByDefault"] = true;

  const std::string outPath = g_rulesDir + "\\ruleset-user.json";
  {
    std::ofstream ofs(outPath, std::ios::binary);
    if (!ofs) {
      if (errorOut) *errorOut = "无法写入用户规则包";
      return false;
    }
    const auto body = j.dump(2);
    ofs.write(body.data(), (std::streamsize)body.size());
  }

  std::string reloadErr;
  if (!ReloadRulesEngine(&reloadErr)) {
    if (errorOut) *errorOut = reloadErr.empty() ? "规则已写入但重新加载失败" : reloadErr;
    return false;
  }
  Logger::Info("rules.import", "已导入用户规则包");
  return true;
}

bool ClearUserRuleset(std::string* errorOut) {
  if (g_rulesDir.empty()) {
    if (errorOut) *errorOut = "规则目录未初始化";
    return false;
  }
  const std::string path = g_rulesDir + "\\ruleset-user.json";
  std::error_code ec;
  std::filesystem::remove(path, ec);
  std::string reloadErr;
  if (!ReloadRulesEngine(&reloadErr)) {
    if (errorOut) *errorOut = reloadErr.empty() ? "清除后重新加载失败" : reloadErr;
    return false;
  }
  Logger::Info("rules.clear_user", "已清除用户规则包");
  return true;
}

ClassifyResult ClassifyPath(const std::string& path, double sizeGB, const std::optional<std::string>& lastActivity) {
  const auto age = DaysSinceIso(lastActivity);
  const std::wstring wpath = Utf8ToWide(path);
  CompiledRule hit;

  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_ready) {
      if (Match(wpath, g_keep, &hit)) return Make(hit.category, hit.reason, hit.risk);
      if (Match(wpath, g_personal, &hit)) return Make(hit.category, hit.reason, hit.risk);
      if (Match(wpath, g_safe, &hit)) return Make(hit.category, hit.reason, hit.risk);
      if (Match(wpath, g_media, &hit)) return Make(hit.category, hit.reason, hit.risk);

      // Heuristics must not override keep/personal (already checked)
      if (sizeGB >= g_h.staleHugeMediaGB && age && *age >= g_h.staleHugeMediaDays) {
        return Make("media", g_h.staleHugeMediaReason, "medium");
      }
      if (sizeGB >= g_h.staleLargeSafeGB && age && *age >= g_h.staleLargeSafeDays) {
        return Make("safe", g_h.staleLargeSafeReason, "low");
      }
      if (sizeGB >= g_h.staleReviewGB && age && *age >= g_h.staleReviewDays) {
        return Make("review", g_h.staleReviewReason, "medium");
      }
      if (age && *age < g_h.recentKeepDays) {
        return Make("keep", g_h.recentKeepReason, "high");
      }
      return Make("review", g_h.defaultReviewReason, "medium");
    }
  }

  // Fallback if rules failed to load
  if (age && *age < 90) return Make("keep", "近 3 个月仍有写入，建议保留", "high");
  return Make("review", "体积较大，建议人工确认", "medium");
}
