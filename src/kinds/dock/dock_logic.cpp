#include "dock_logic.h"
#include <algorithm>
#include <regex>
#include <set>
#include <windows.h>
namespace dgn::dock {
std::string LowerAscii(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
std::string BaseName(const std::string& p) { size_t i = p.find_last_of("\\/"); return i == std::string::npos ? p : p.substr(i + 1); }

std::vector<AppGroup> GroupWindows(const std::vector<RawWin>& wins) {
  static const std::regex skip("^(textinputhost|searchhost|startmenuexperiencehost|shellexperiencehost|lockapp)\\.exe$");
  std::vector<AppGroup> out; std::map<std::string, size_t> idx;
  for (auto& w : wins) {
    std::string base = LowerAscii(BaseName(w.exe));
    if (std::regex_match(base, skip)) continue;
    std::string key = (w.afh || base == "applicationframehost.exe") ? LowerAscii(w.exe) + "|" + w.title : LowerAscii(w.exe);
    auto it = idx.find(key);
    if (it == idx.end()) {
      AppGroup g; g.key = key; g.exe = w.exe; g.name = base.size() > 4 && base.compare(base.size() - 4, 4, ".exe") == 0 ? base.substr(0, base.size() - 4) : base; g.title = w.title;
      idx[key] = out.size(); out.push_back(std::move(g)); it = idx.find(key);
    }
    out[it->second].hwnds.push_back(w.h); out[it->second].wins.push_back({w.h, w.title});
    if (w.open) out[it->second].open = true;
  }
  return out;
}

static size_t Utf8Len(const std::string& s) { size_t n = 0; for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++; return n; }
std::string FriendlyName(const std::string& desc, const std::string& base, const std::string& title) {
  static const std::regex bad("helper|host|webview|frame|launcher|service", std::regex::icase);
  if (LowerAscii(base) == "applicationframehost" && !title.empty()) return title;
  if (!desc.empty() && !std::regex_search(desc, bad)) return desc;
  if (!title.empty() && Utf8Len(title) <= 40) return title;
  return !desc.empty() ? desc : base;
}

std::vector<std::string> ExtractAumids(const std::vector<uint8_t>& blob) {
  static const std::regex re("[A-Za-z0-9][A-Za-z0-9.\\-]*_[a-z0-9]{13}![A-Za-z0-9.\\-]+");
  std::string text;
  for (int off = 0; off < 2; off++) {
    for (size_t i = off; i + 1 < blob.size(); i += 2) { unsigned c = blob[i] | (blob[i + 1] << 8); text += c < 128 && c ? (char)c : '\x01'; }
    text += '\x01';
  }
  std::vector<std::string> out; std::set<std::string> seen;
  for (std::sregex_iterator it(text.begin(), text.end(), re), e; it != e; ++it) if (seen.insert(it->str()).second) out.push_back(it->str());
  return out;
}

int64_t BlobFind(const std::vector<uint8_t>& blob, const std::string& s) {
  int wn = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(wn, 0);
  if (wn) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), wn);
  std::vector<uint8_t> n; for (wchar_t c : w) { n.push_back((uint8_t)(c & 255)); n.push_back((uint8_t)(c >> 8)); }
  if (n.empty() || blob.size() < n.size()) return -1;
  auto it = std::search(blob.begin(), blob.end(), n.begin(), n.end());
  return it == blob.end() ? -1 : (int64_t)(it - blob.begin());
}
}
