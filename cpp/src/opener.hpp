#pragma once

#include <string>

/** Open a folder in Explorer and try to bring it to the foreground. */
bool OpenFolderForeground(const std::string& folderUtf8, std::string* errorOut = nullptr);

bool IsRunningElevated();
/** Prompt UAC and relaunch this executable elevated. Does not exit the current process. */
bool RelaunchElevated(std::string* errorOut = nullptr);
