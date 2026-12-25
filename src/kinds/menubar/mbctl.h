// The menu bar windows: one per display, sizes, panel growth, appbar reservation, tuck / peek, glass backers.
#pragma once
#include "env.h"
#include <map>

namespace dgn::s3 {
// 2-check hysteresis of main.js barMax: tucks at once, un-tucks only after two checks in a row say "not maximised" (~1.4 s at the 700 ms poll)
struct Hysteresis {
  bool m = false; int n = 0;
  bool update(bool raw) { if (raw) { m = true; n = 0; } else if (m && ++n >= 2) { m = false; n = 0; } return m; }
};
// The per-monitor decision: the front-most real main window on that monitor (the control panel included at its true z position) is maximised.
bool RawMaxOnMonitor(const std::vector<Platform::ZWin>& zl, HMONITOR mon, const SettingsWin& st);

class MenubarController {
 public:
  struct Bar {
    std::shared_ptr<IWin> w; int64_t disp = 0; bool primary = false;
    bool tall = false; int tallH = MB_WIN;         // dip (height for top/bottom, width for left/right)
    bool wasDown = false; HWND lastFg = nullptr;
    Hysteresis hy; bool max = false, fs = false, fsGlass = false, cond = false, peeked = false;
    int dwell = 0, pendUnpeek = 0, rebound = 0;
    int sentTuck = -1;                              // last mbtuck sent (-1 never)
    std::map<std::string, int> bk;                  // glass backers by kind: bar, panel
    std::map<std::string, Json> gr;                 // last rectangles the page reported
    std::map<std::string, std::string> sig;
  };
  MenubarController(IEnv& env, IBus& bus);
  ~MenubarController();
  void start();                                     // handlers + timers + first layout
  void layout();                                    // displays changed / settings changed
  void checkTuck();                                 // 700 ms: tuck decision, fullscreen, visibility
  void edgeTick();                                  // 70 ms: top edge reveal, delayed re-bounds
  void reconcileGlass();                            // 1 s
  void onCfg(const std::string& key);
  void onExpand(IWin& from, const Json& args);
  void onGlassRects(IWin& from, const Json& args);
  void resend(IWin& from);                          // the page asked for state: tell it the tuck
  Bar* barOf(int64_t displayId);
  Bar* barOfWin(IWin& w);
  std::vector<int64_t> barIds() const;
  bool anyShown() const { for (auto& [id, b] : bars_) if (b.w && b.w->shown()) return true; return false; }
  bool primaryCond() const { for (auto& [id, b] : bars_) if (b.primary) return b.cond; return false; }
  bool wantTuck(const Bar& b) const { return b.cond && !b.peeked; }
  Rect barRect(const Display& d, const Bar& b) const;
  int hzOf(const Bar& b) const;                      // window thickness in dip
  std::string posOf() const;                         // "top" | "bottom" | "left" | "right"
 private:
  void applyVisibility(Bar& b);
  void reserve(Bar& b, const Display& d);
  void sendTuck(Bar& b, bool force = false);
  void updateGlass(Bar& b, const std::string& kind, bool reassert);
  void dropBar(int64_t id);
  const Display* dispOf(int64_t id);
  IEnv& env_; IBus& bus_;
  std::map<int64_t, Bar> bars_;
  std::vector<Display> disp_;
  std::vector<int> timers_;
};
}  // namespace dgn::s3
