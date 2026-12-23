// The shell logic of main.js: which overlay windows exist per display and where, when they show / hide, fullscreen and maximised
// handling, live-glass backers, taskbar hiding, capture exclusion, config side effects, crash recovery, the tray menu model.
#pragma once
#include <set>
#include "internal.h"
#include "registry.h"

namespace dgn {
class Shell {
 public:
  explicit Shell(App& app);
  void start();                         // register the core channels, build the always-on windows, start the timers
  void stop();                          // before quit: backers, windows, appbars, taskbar
  void quit();

  // window set
  void buildAlwaysOn(); void destroyAlwaysOn();
  void layout(); void relayoutSoon();
  void applyVisibility(); void setDock(bool on);
  void checkFullscreen();
  void reserveBar(bool peek = false);
  void widgetsToBottom();
  void syncHidden(const char* why);
  void onCfg(const std::string& k, const Json& v);
  void onProcessFailed(Window& w, int kind);

  // taskbar
  void applyTaskbarVisibility(); void restoreTaskbarOnQuit(); bool prepareHandover();

  // tray
  std::vector<TrayItem> trayModel() const;
  void onTrayCommand(const std::string& id);

  // state (self-test reads these)
  Window* dockOn(int64_t displayId); Window* barOn(int64_t displayId); Window* island() { return island_; } Window* widgets() { return widgets_; }
  std::set<int64_t> fsDisplays; bool fsHidden = false, maxHidden = false, mbPeeked = false, quitting = false;
  CrashPolicy crash; int rebuilds = 0; bool rebuilding_ = false;
  std::function<void()> rebuildTray;                // set by the app: refresh the tray menu
  std::map<std::string, std::string> note;          // last operations, for the self-test
  int affCount = 0;

 private:
  App& a_;
  std::map<int64_t, Window*> docks_, bars_;
  Window *island_ = nullptr, *widgets_ = nullptr;
  std::map<Window*, bool> shownState_; std::map<Window*, std::string> overlayState_;
  struct Bk { int id; bool shown = false; std::string sig; int aff = 0; };
  std::map<Window*, std::map<std::string, Bk>> bk_; std::map<Window*, Json> gr_;
  std::map<int64_t, bool> barMax_;
  int layoutTimer_ = 0; std::string layoutSig_; std::map<Window*, int> hideTimer_;
  int tbHideTimer_ = 0; bool tbDogRunning_ = false; uint32_t tbDogPid_ = 0;
  std::vector<int> timers_;

  Window* make(const std::string& kind, const Display& d, const Rect& r, const std::string& page, const WindowOpts& o);
  void registerChannels();
  Display target() const;
  const Display* displayById(const std::vector<Display>& v, int64_t id) const;
  void syncDocks(const std::vector<Display>& ds, const Display& tgt);
  void syncBars(const std::vector<Display>& ds, const Display& tgt);
  void setOneDock(Window* w, bool on);
  void barShown(Window* w);
  void reserveFor(Window* w, const Display& d);
  Rect barRect(const Display& d, Window* w) const;
  void placeNow(Window* w, const Rect& r, const Display& d);
  std::vector<Window*> allDocks() const; std::vector<Window*> allBars() const;
  void mbSend(const std::string& ch, const Json& v);
  // glass
  bool backerWanted(Window* w);
  void updateBacker(Window* w, const std::string& kind, const Json* rect);
  void updateBackers(Window* w);
  void dropBackers(Window* w);
  void reconcileBackers();
  void hideBacker(Bk& b);
  // misc
  void quitFlagCheck();
  bool shotToolNow();
};
Shell* TheShell();
void SetTheShell(Shell* s);
void SpawnTaskbarWatchdog(uint32_t parentPid, int state);     // platform/watchdog.cpp
bool DefaultAutostartGet(); void DefaultAutostartSet(bool on);
}  // namespace dgn
