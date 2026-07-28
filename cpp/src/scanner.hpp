#pragma once

#include "common.hpp"

#include <functional>
#include <mutex>
#include <vector>

using ProgressCallback = std::function<void(const ProgressInfo&)>;

std::vector<DriveInfo> ListDrives();
void RequestScanCancel();
void ResetScanCancel();
bool IsScanCancelRequested();
std::vector<ScanItem> ScanDrives(const std::vector<std::string>& driveLetters,
                                 double minGB,
                                 const ProgressCallback& onProgress);
