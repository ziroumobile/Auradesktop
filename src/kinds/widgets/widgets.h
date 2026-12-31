// STEP 4: the widgets window (clock, calendar, todo, countdown) and the wallpaper glass behind it.
#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "../../core/api.h"
#include "../../wallpaper/wallpaper.h"
#include "logic.h"
#include "store.h"

namespace dgn {
void RegisterWidgets(App& app);             // DGN_REGISTER'ed; creates the window, the timers and the dg handlers

namespace wd {
struct Deps {                               // seams for the self-test
  std::function<std::optional<LiveInfo>()> live;   // default: WallpaperService::Live()
  std::function<int64_t()> now;                    // ms, default GetTickCount64
  WallpaperService* wall = nullptr;                // default: the singleton
  bool startWatch = true;                          // WM_SETTINGCHANGE listener window
};

class Controller {
 public:
  Controller(App& app, Deps d = {});
  void Start();
  // ---- the pieces (public so the self-test can drive them)
  void RefreshMode(const char* why);        // re-evaluate widgetsModeFor(live, theme); on a change tell the page and (de)create backers
  void UpdateActive();                      // the 1.5 s coverage check
  void Layout();                            // place the window on the target display
  void SyncBackers();                       // one native glass backer per reported card, only in backer mode while in view
  void BackersBelow();                      // widgetsToBottom: window and backers back under every normal window
  void Tick(int64_t nowMs);                 // the 50 ms housekeeping tick (deferred mode refresh)
  void OnWatch();                           // the 30 s wallpaper watch
  // ---- state
  const std::string& mode() const { return mode_; }
  bool active() const { return active_; }
  int flips() const { return flips_; }
  double contentH() const { return contentH_; }
  Window* window() const { return win_; }
  const std::vector<int>& backerIds() const { return ids_; }
  const std::vector<Card>& cards() const { return cards_; }
  std::vector<Backer> plan() const;
  bool visible() const { return visible_; }

 private:
  void Hello();                             // (re)send widgets:active and widgets:mode to the page
  void OnCfg(const std::string& k, const Json& v);
  void Handlers();
  bool Cfg(const char* k, bool def) const;
  std::string CfgS(const char* k, const char* def) const;
  Display Target() const;
  PxRect FullWinRect() const;
  PxRect WinRect() const;
  App& app_; Deps d_; WallpaperService* wall_;
  Window* win_ = nullptr; std::string mode_ = "file"; bool active_ = true, visible_ = false; int flips_ = 0; double contentH_ = 0;
  std::vector<Card> cards_; std::vector<int> ids_; std::string layoutSig_;
  bool liquid_ = false;   // liquid glass panes are up under the cards: no blur backers then
  int64_t modeDue_ = 0; bool tickReg_ = false;
  bool dragging_ = false; POINT dragCur0_{}; Rect dragWin0_{};
  bool cropped_ = false; PxRect cropDip_{};
  void EndDrag();
  void StepDrag();
};
Controller* Active();                        // the instance RegisterWidgets made (tests / integration)
}  // namespace wd
}  // namespace dgn
