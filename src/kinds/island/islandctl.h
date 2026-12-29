// The Dynamic Island window: placement on the target display, visibility, click-outside-to-close watcher.
#pragma once
#include "../menubar/env.h"
#include "../menubar/services.h"

namespace dgn::s3 {
constexpr int ISLAND_W = 560, ISLAND_W_COLLAPSED = 320, ISLAND_H = 240, ISLAND_H_COLLAPSED = 48;   // dip (tight when collapsed, room when open)
class IslandController {
 public:
  IslandController(IEnv& env, IBus& bus, Services& svc);
  ~IslandController();
  void start();
  void layout();
  void checkVisible();                           // 700 ms: showIsland / fullscreen on the target display
  void onCfg(const std::string& key);
  void onState(bool on);                         // island:state from the page
  void watchTick();                              // 30 ms while open: a click outside closes it
  bool isOpen() const { return open_; }
  std::shared_ptr<IWin> win() const { return wins_.empty() ? nullptr : wins_[0]; }
  Rect rectFor(const Display& d) const;
 private:
  std::vector<Display> wantedDisplays() const;
  IEnv& env_; IBus& bus_; Services& svc_;
  std::vector<std::shared_ptr<IWin>> wins_; bool open_ = false, wasDown_ = false; int watch_ = 0;
  std::shared_ptr<IWin> bar_;   // the search bar alone, for a screen whose island is off or hidden
  int barT_ = 0; ULONGLONG barClosedAt_ = 0;
  std::vector<std::shared_ptr<IWin>> everyWindow() const { auto v = wins_; if (bar_) v.push_back(bar_); return v; }
  int shrinkT_ = 0; std::vector<int> timers_;
};
}
