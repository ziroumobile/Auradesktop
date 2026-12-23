// Step 6: version scheme. The Electron repo has package.json "version": "0.1.0" and no bump script (the v4.xx scheme
// belongs to the NAS project, tools\bump-version.js there). The native app keeps the same MAJOR.MINOR as Electron's
// package.json (packaging\VERSION, "0.1") and uses the git commit count as the build number: "0.1.<count>".
#pragma once
#include <string>
#include <cstdlib>
namespace dgn {
inline std::string DeriveVersion(const std::string& majorMinor, int build) { return majorMinor + "." + std::to_string(build < 0 ? 0 : build); }
// "0.1.57" -> {0,1,57,0}; false on bad input
inline bool ParseVersion(const std::string& v, int out[4]) {
  out[0] = out[1] = out[2] = out[3] = 0; size_t p = 0; int i = 0;
  while (i < 4 && p <= v.size()) {
    size_t e = v.find('.', p); std::string part = v.substr(p, e == std::string::npos ? std::string::npos : e - p);
    if (part.empty() || part.find_first_not_of("0123456789") != std::string::npos) return false;
    out[i++] = std::atoi(part.c_str()); if (e == std::string::npos) break; p = e + 1;
  }
  return i >= 2;
}
}  // namespace dgn
