#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct DriveInfo {
  std::string name; // e.g. "C"
  double usedGB = 0;
  double freeGB = 0;
  double totalGB = 0;
};

struct ScanItem {
  std::string path;
  double sizeGB = 0;
  uint64_t sizeBytes = 0;
  std::optional<std::string> lastActivity; // ISO-8601 UTC-ish local
  std::string category; // safe/media/personal/review/keep
  std::string reason;
  std::string risk; // low/medium/high
};

struct ProgressInfo {
  std::string message;
  int current = 0;
  int total = 0;
  int percent = 0;
  std::optional<int> etaSeconds;
  std::string phase; // idle/collect/scan/done/cancelled/error
};

struct DeleteResult {
  std::string path;
  std::string status; // deleted/cleaned/quarantined/restored/destroyed/failed/missing/partial
  std::string error;
};

enum class Category { Safe, Media, Personal, Review, Keep };

struct ClassifyResult {
  Category category = Category::Review;
  std::string categoryId;
  std::string reason;
  std::string risk;
};

std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
std::string FileTimeToIso(const FILETIME& ft);
std::optional<int> DaysSinceIso(const std::optional<std::string>& iso);
