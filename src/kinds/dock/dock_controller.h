// The Dock controller: port of everything the Dock does in D:\deskglass\src\main.js (+ winutil.js through DockOs).
// One instance per app. All work happens on the main thread, driven by tick() (a ~15 ms timer) and the bridge handlers.
#pragma once
#include "dock.h"
#include "dock_logic.h"
#include <array>
#include <set>
namespace dgn::dock {
constexpr int kDockH = 560;          // DIP: tall enough for window previews and Jump List menus above the bar
constexpr int kDockSideW = 720;      // DIP: wide enough for multi-window previews on left/right docks
constexpr int kDockMaxW = 3840;      // DIP
constexpr size_t kIconMax = 64;

class DockController {
 public:
  DockController(App& app, DockOs& os, std::function<int64_t()> nowMs);
  ~DockController();
  void start();                      // handlers, config listener, display listener, first layout, timers
  void tick();                       // run due timers + os.pump()

  // ---- state (public so selftest_step2 can look at it)
  struct Backer { int id = 0; bool shown = false; std::string sig; };
  struct DockWin {
    Window* w = nullptr; int64_t display = 0;
    bool pv = false, pvGrace = false, menuOpen = false, visible = false, dead = false, parked = false;
    bool fsPeek = false; int fsDwell = 0, fsLeave = 0, leaveTicks = 0;
    std::optional<bool> peek, shownState;
    std::vector<std::array<double, 4>> hit;     // page rects l,t,r,b in DIP
    Json gr = Json::object();                   // last glass-rects (DIP, window-relative)
    std::map<std::string, Backer> bk;
    int64_t hideTimer = 0, graceTimer = 0;
  };
  struct Card { int64_t id; double l, t, r, b; };
  struct PvCards { std::shared_ptr<DockWin> dw; bool hasBox = false; double bl = 0, bt = 0, br = 0, bb = 0; std::vector<Card> list; double scale = 1; };

  std::vector<std::shared_ptr<DockWin>> docks;
  std::set<int64_t> fsDisplays;
  std::vector<AppGroup> groups;                  // current running groups (ordered)
  std::map<std::string, std::vector<int64_t>> hwndByKey;
  std::map<std::string, std::vector<WinInfo>> winsByKey;
  Json running = Json::array();
  std::map<int64_t, std::string> thumbCache;
  std::optional<PvCards> pvCards;
  bool livePeek = false;
  Lru<std::string> icons{kIconMax};

  Rect dockRect(const Display& d) const;
  void layout();                                 // syncDocks
  void setDock(bool on);
  void pollRunning(bool force);
  void syncTaskbarPins(std::function<void()> done = nullptr);
  Json iconOf(const std::string& target);
  void pinItem(std::string name, std::string target, const std::string& exe = {});   // put it in the Dock and keep it there (also across taskbar sync and restarts)
  void unpinItem(const std::string& target);
  bool isPinned(const std::string& target);
  void checkFullscreen();
  void edgeStep(); void peekStep();
  void reconcileGlass();
  bool backerWanted(const DockWin& dw) const;
  std::set<int64_t> gameDisplays_; std::map<int64_t, HWND> gameWnd_;
  void stayAboveOwnFullscreen();
  void listenForFlashes();           // taskbar button flashing: a program asking for attention without sending a notification
  void onFlash(int64_t hwnd);
  void updateGlassRects(DockWin& dw, const Json& gr);
  std::shared_ptr<DockWin> find(const Window* w) const;
  bool knownHwnd(int64_t id) const;
  int64_t now() const { return nowMs_(); }

 private:
  struct Timer { int64_t id, due; std::function<void()> fn; };
  int64_t after(int ms, std::function<void()> fn);
  void cancel(int64_t id);
  void every(int ms, std::function<void()> fn);
  void registerHandlers();
  void setOneDock(DockWin& dw, bool on);
  void makeDock(const Display& d);
  void dropDock(const std::shared_ptr<DockWin>& dw);
  void relayoutSoon();
  void onCfg(const std::string& k, const Json& v);
  void finishPosAnim(int gen);
  void peekSet(DockWin& dw, bool on);
  void peekEnd(const char* why);
  void peekStart(int64_t id);
  void releaseThumbs();
  void refreshThumbs(std::shared_ptr<DockWin> dw, const std::string& key);
  void thumbsDone(uint64_t tok, std::shared_ptr<DockWin> dw, const std::string& key, ThumbResult r, int64_t t0);
  void refreshStorePins(std::function<void()> done);
  std::optional<std::vector<std::pair<std::string, std::string>>> readTaskbarPins();   // nullopt: folder unreadable
  void ensureStoreInfo();
  std::set<std::string> storeAsked_;
  std::string pinExe(const std::string& target);
  std::string identity(const std::string& target);                       // which program a pin starts (not which file names it)
  bool sameProgram(const std::string& a, const std::string& b);
  void onPinnedChanged(const Json& v);                                   // a reorder or removal made in the pages
  std::map<std::string, std::string> idCache_;
  std::map<std::string, std::string> alias_;   // identity of a merged twin -> identity of the pin that stands for it
  std::vector<std::string> lastPinned_; bool syncing_ = false;
  Json WithoutProgram(const Json& list, const std::string& target);
  void rememberRemoved(const std::string& target);
  void fetchDescs(const std::vector<std::string>& exes);
  void launchTarget(const std::string& target);
  void dockMenu(DockWin* from, const Json& info, const Json& pos);
  bool overHit(const DockWin& dw, POINT p) const;
  void edgeZone(const DockWin& dw, POINT p, bool& atEdge, bool& inDock, bool& nearEdge) const;
  double scaleOf(const DockWin& dw) const;
  bool displayOf(int64_t id, Display& out) const;
  bool cfgFalse(const char* k) const;
  void sendAll(const std::string& ch, const Json& payload);
  void updateBacker(DockWin& dw, const std::string& kind, const Json& rect);
  void hideBacker(Backer& b);

  App& app_; DockOs& os_; std::function<int64_t()> nowMs_;
  std::vector<Timer> timers_; int64_t timerSeq_ = 0;
  int cfgToken_ = 0;
  bool started_ = false, relayoutPending_ = false; int64_t relayoutTimer_ = 0, posAnimTimer_ = 0; std::string layoutSig_;
  // running
  std::map<std::string, int> runOrder_; int runSeq_ = 0; std::string runSig_;
  std::set<int64_t> flashing_; void* flashWnd_ = nullptr;
  std::map<std::string, std::string> descCache_; bool descBusy_ = false;
  std::map<std::string, std::string> resolvedPin_;
  // store pins
  struct StoreInfo { std::string name, icon, exe; };
  std::map<std::string, StoreInfo> storeInfo_;
  struct StoreAumid { std::string target, name; int64_t at; };
  std::vector<StoreAumid> storeAumids_;
  std::vector<uint8_t> tbBlob_; std::string storeBlobKey_; bool storeBusy_ = false, pinsBusy_ = false;
  // peek / preview
  int64_t dwellId_ = 0, dwellT_ = 0, peekAt_ = 0, peekTarget_ = 0, peekKeep_ = 0; int offCards_ = 0;
  std::shared_ptr<DockWin> peekSender_; int64_t peekTried_ = 0;
  // thumbnails
  bool thumbBusy_ = false; int64_t thumbAt_ = 0, relT_ = 0, thumbTimeout_ = 0, thumbRetry_ = 0; uint64_t thumbTok_ = 0;
  std::shared_ptr<DockWin> thumbAgainDw_; std::string thumbAgainKey_; bool thumbAgain_ = false;
  // edge
  bool wasDown_ = false, edgeFast_ = true;
  // context menu
  std::vector<std::function<void()>> menuClicks_;
};
}
