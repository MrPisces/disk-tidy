#pragma once

#include "common.hpp"

#include <string>
#include <vector>

ClassifyResult ClassifyPath(const std::string& path, double sizeGB, const std::optional<std::string>& lastActivity);

/** Load default + optional personal/user rulesets. Call once at startup. */
bool InitRulesEngine(const std::string& rulesDir, std::string* errorOut = nullptr);
bool ReloadRulesEngine(std::string* errorOut = nullptr);

std::string ActiveRulesetVersion();
std::string RulesDirectory();
bool HasUserRuleset();

/** Export the primary packaged ruleset JSON (ruleset-v1.json). */
bool ExportPrimaryRuleset(std::string* jsonOut, std::string* errorOut = nullptr);

/**
 * Import a user overlay ruleset. Validates JSON, writes ruleset-user.json, reloads.
 * Overlay is applied after the primary pack (and optional personal pack).
 */
bool ImportUserRuleset(const std::string& jsonBody, std::string* errorOut = nullptr);

/** Remove user overlay and reload. */
bool ClearUserRuleset(std::string* errorOut = nullptr);
