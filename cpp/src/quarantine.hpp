#pragma once

#include "cleaner.hpp"
#include "common.hpp"

#include <optional>
#include <string>
#include <vector>

struct QuarantineItem {
  std::string id;
  std::string originalPath;
  std::string storedPath;
  double sizeGB = 0;
  std::string category;
  std::string quarantinedAt;
  int retainDays = 30;
  std::string expireAt;
};

struct QuarantineSummary {
  std::vector<QuarantineItem> items;
  double totalGB = 0;
  int count = 0;
};

/** Initialize quarantine root (created if missing). */
bool InitQuarantine(const std::string& rootDir, std::string* errorOut = nullptr);
std::string QuarantineRoot();

/**
 * Move path into quarantine. On success status=quarantined.
 * retainDays: 7 or 30 (default 30).
 */
DeleteResult QuarantinePath(const std::string& path,
                            double sizeGB,
                            const std::string& category,
                            int retainDays);

std::vector<DeleteResult> QuarantinePaths(const std::vector<std::string>& paths,
                                          const std::vector<ScanItem>& snapshot,
                                          int retainDays);

QuarantineSummary ListQuarantine();
DeleteResult RestoreQuarantineItem(const std::string& id);
DeleteResult DestroyQuarantineItem(const std::string& id);
int PurgeExpiredQuarantine(); // returns purged count
