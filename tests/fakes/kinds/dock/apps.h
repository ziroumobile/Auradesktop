// TEST FAKE of step 2's src/kinds/dock/apps.h (assumed AppEntry fields: name, target, icon data URL or empty).
#pragma once
#include <string>
#include <vector>
namespace dgn {
struct AppEntry { std::string name, target, icon; };
std::vector<AppEntry> ListAllApps();
}
