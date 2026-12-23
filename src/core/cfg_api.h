// Config helpers used by main / selftest only.
#pragma once
#include "api.h"
namespace dgn {
Json ConfigDefaults(const std::string& sysRoot);
void ConfigInit(Config& c, const std::string& path, const std::string& sysRoot);
bool ConfigFileExists(Config& c);
bool ConfigLoad(Config& c);
int ConfigImport(Config& c, const std::string& electronPath);
}
