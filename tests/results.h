#pragma once
#include <string>
#include <vector>
#include <cstdio>
#include <nlohmann/json.hpp>
struct Results {
  nlohmann::json arr = nlohmann::json::array(); int fails = 0;
  void check(const std::string& id, const std::string& name, bool ok, const nlohmann::json& detail = nullptr) {
    arr.push_back({{"id", id}, {"name", name}, {"pass", ok}, {"detail", detail}});
    if (!ok) fails++;
    std::printf("[%s] %s %s%s\n", ok ? "PASS" : "FAIL", id.c_str(), name.c_str(), ok || detail.is_null() ? "" : (" :: " + detail.dump().substr(0, 400)).c_str());
    std::fflush(stdout);
  }
};
void RunLogicTests(Results& r);
