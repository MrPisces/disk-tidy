#pragma once

#include <string>

struct ServerPaths {
  std::string webRoot;
  std::string rulesDir;
  std::string reportsDir;
  std::string quarantineDir;
};

int RunHttpServer(const ServerPaths& paths, int port);
