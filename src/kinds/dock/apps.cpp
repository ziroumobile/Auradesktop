#include "apps.h"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <filesystem>
#include <set>

namespace fs = std::filesystem;
namespace dgn {
namespace {
std::string ToU8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
std::string LowerA(std::string s) {
  for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
  return s;
}
void ScanDir(const fs::path& dir, std::set<std::string>& seen, std::vector<AppEntry>& out) {
  std::error_code ec;
  if (!fs::exists(dir, ec)) return;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) { ec.clear(); continue; }
    if (!it->is_regular_file(ec)) continue;
    auto p = it->path();
    std::string ext = LowerA(ToU8(p.extension().wstring()));
    if (ext != ".lnk") continue;
    std::string name = ToU8(p.stem().wstring());
    if (name.empty()) continue;
    std::string lname = LowerA(name);
    if (lname.find("uninstall") != std::string::npos || lname.find("解除安裝") != std::string::npos) continue;
    if (!seen.insert(lname).second) continue;
    out.push_back({name, ToU8(p.wstring()), ""});
  }
}
}  // namespace

std::vector<AppEntry> ListAllApps() {
  std::vector<AppEntry> out;
  std::set<std::string> seen;
  for (const KNOWNFOLDERID& id : {FOLDERID_CommonPrograms, FOLDERID_Programs}) {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
      ScanDir(fs::path(p), seen, out);
      CoTaskMemFree(p);
    }
  }
  std::sort(out.begin(), out.end(), [](const AppEntry& a, const AppEntry& b) {
    return LowerA(a.name) < LowerA(b.name);
  });
  return out;
}
}  // namespace dgn
