#pragma once
#include <string>
#include <vector>

namespace dgn {
struct AppEntry { std::string name, target, icon; };
std::vector<AppEntry> ListAllApps();
}  // namespace dgn
