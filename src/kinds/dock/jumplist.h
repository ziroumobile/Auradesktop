#pragma once
#include <string>
#include <vector>

namespace dgn {

struct JumpItem {
  std::string title;
  std::string target;
  std::string args;
  std::string workDir;
  bool isTask = false;
};

// Reads Windows' native Jump List (CustomDestinations + AutomaticDestinations) for an app.
std::vector<JumpItem> ReadJumpList(const std::string& aumid, const std::string& exePath, int maxTasks = 6, int maxRecent = 5);

// Launches a JumpItem via ShellExecuteW (supports exe + args, files, folders, URLs).
bool LaunchJumpItem(const JumpItem& item);

}  // namespace dgn
