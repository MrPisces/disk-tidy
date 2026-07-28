#pragma once

#include "cleaner.hpp"
#include "common.hpp"

#include <string>
#include <vector>

struct ReportItem {
  std::string path;
  double sizeGB = 0;
  std::string category;
  std::string status;
  std::string error;
};

struct CleanupReport {
  std::string id;
  std::string createdAt;
  std::vector<ReportItem> items;
  double expectedFreeGB = 0;
  double actualFreedGB = 0;
  std::vector<std::string> driveLetters;
  std::vector<double> freeBeforeGB;
  std::vector<double> freeAfterGB;
  int deleted = 0;
  int cleaned = 0;
  int quarantined = 0;
  int failed = 0;
  int missing = 0;
};

CleanupReport BuildAndSaveReport(const std::vector<DeleteResult>& results,
                                 const std::vector<ScanItem>& beforeItems,
                                 const std::vector<std::string>& driveLetters,
                                 const std::vector<double>& freeBefore,
                                 const std::vector<double>& freeAfter,
                                 const std::string& reportsDir);

std::vector<CleanupReport> ListRecentReports(const std::string& reportsDir, int limit = 20);
CleanupReport LoadReport(const std::string& reportsDir, const std::string& id);
