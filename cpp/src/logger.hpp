#pragma once

#include <string>

namespace Logger {

void Info(const std::string& action, const std::string& message = {}, const std::string& dataJson = {});
void Warn(const std::string& action, const std::string& message = {}, const std::string& dataJson = {});
void Error(const std::string& action, const std::string& message = {}, const std::string& dataJson = {});
std::string LogDir();

} // namespace Logger
