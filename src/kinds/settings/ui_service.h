// Shared state of step 5: the channel table (config UI, launchpad, settings window) and the list of live pages that get pushed events.
#pragma once
#include <algorithm>
#include "deps.h"
#include "pagehost.h"
namespace dgn {
struct UiService {
  App* app = nullptr; Channels ch; bool cfgHooked = false;
  std::vector<PageHost*> pages;                       // settings + launchpad pages alive right now
  static UiService& I() { static UiService s; return s; }
  void add(PageHost* p) { pages.push_back(p); }
  void remove(PageHost* p) { pages.erase(std::remove(pages.begin(), pages.end(), p), pages.end()); }
  void pushAll(const std::string& chn, const Json& args) { for (auto* p : pages) p->send(chn, args); }
};
inline void R(const Reply& r, const Json& v) { if (r) r(v); }   // send-style channels have no reply
}
