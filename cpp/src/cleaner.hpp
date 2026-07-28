#pragma once

#include "common.hpp"

#include <vector>

std::vector<DeleteResult> DeletePaths(const std::vector<std::string>& paths);
bool CleanerIsBlockedPath(const std::string& utf8Path);
bool CleanerIsTempPath(const std::string& utf8Path);
