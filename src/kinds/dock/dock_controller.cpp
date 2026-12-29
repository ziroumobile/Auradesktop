#include <cstring>
#include "dock_controller.h"
#include "../launchpad/startpanel.h"
#include "jumplist.h"
#include "../../platform/game.h"
#include "../menubar/mbctl.h"
#include "../../core/registry.h"
#include "../../core/internal.h"
#include <algorithm>
#include <cmath>
#include <regex>
#include <mutex>
#include <thread>
#include <UIAutomation.h>
namespace dgn::dock {
using std::string; using std::shared_ptr;

static Json Arg(const Json& a, size_t i) { if (a.is_array()) return i < a.size() ? a[i] : Json(); return i == 0 ? a : Json(); }
static string Str(const Json& j) { return j.is_string() ? j.get<string>() : string(); }
static double Num(const Json& j, double d = 0) { return j.is_number() ? j.get<double>() : d; }
static Json Get(const Json& o, const char* k) { return o.is_object() && o.contains(k) ? o[k] : Json(); }
static bool EndsWithI(const string& s, const char* suf) { size_t n = strlen(suf); return s.size() >= n && LowerAscii(s.substr(s.size() - n)) == suf; }
static string Trim(string s) { size_t a = s.find_first_not_of(" \t\r\n"); if (a == string::npos) return ""; size_t b = s.find_last_not_of(" \t\r\n"); return s.substr(a, b - a + 1); }
static int Lround(double v) { return (int)std::lround(v); }
static Json WithoutTarget(const Json& list, const string& lower);
static std::vector<string> Targets(const Json& list);
static string IdentityDir(const string& id);
static string TwinName(const string& t);

DockController::DockController(App& app, DockOs& os, std::function<int64_t()> nowMs) : app_(app), os_(os), nowMs_(std::move(nowMs)) {}
DockController::~DockController() { if (flashWnd_) DestroyWindow((HWND)flashWnd_); }

// Windows tells "shell hook" windows when a taskbar button starts to flash. That works with the taskbar hidden too.
static LRESULT CALLBACK FlashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  static const UINT shellMsg = RegisterWindowMessageW(L"SHELLHOOK");
  if (m == shellMsg && wp == HSHELL_FLASH) {
    if (auto* c = (DockController*)GetWindowLongPtrW(h, GWLP_USERDATA)) try { c->onFlash((int64_t)(intptr_t)lp); } catch (...) {}
    return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}
void DockController::listenForFlashes() {
  WNDCLASSW wc{}; wc.lpfnWndProc = FlashProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"AuradesktopFlashListener";
  RegisterClassW(&wc);
  HWND h = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);   // never shown; a message-only window would get nothing
  if (!h) return;
  SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
  ChangeWindowMessageFilterEx(h, RegisterWindowMessageW(L"SHELLHOOK"), MSGFLT_ALLOW, nullptr);   // we may run elevated
  if (!RegisterShellHookWindow(h)) Log::d("[dock] shell hook not registered: %lu", GetLastError());
  flashWnd_ = h;
}
void DockController::onFlash(int64_t hwnd) {
  if ((HWND)(intptr_t)hwnd == GetForegroundWindow()) return;
  if (flashing_.insert(hwnd).second) pollRunning(false);
}

// ---------------------------------------------------------------- scheduler
int64_t DockController::after(int ms, std::function<void()> fn) { int64_t id = ++timerSeq_; timers_.push_back({id, now() + ms, std::move(fn)}); return id; }
void DockController::cancel(int64_t id) { if (!id) return; timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.id == id; }), timers_.end()); }
void DockController::every(int ms, std::function<void()> fn) { after(ms, [this, ms, fn] { try { fn(); } catch (...) {} every(ms, fn); }); }
static int64_t g_menuOpenAt = 0;
static bool g_menuWasL = false, g_menuWasR = false, g_menuWasM = false;
void DockController::tick() {
  os_.pump();
  int64_t n = now();
  // Fast 15ms outside-click dismissal while a Dock context menu is open (never misses quick clicks or right-clicks)
  bool anyMenu = false;
  for (auto& d : docks) if (!d->dead && d->menuOpen) { anyMenu = true; break; }
  if (anyMenu) {
    SHORT sl = GetAsyncKeyState(VK_LBUTTON), sr = GetAsyncKeyState(VK_RBUTTON), sm = GetAsyncKeyState(VK_MBUTTON);
    bool lDown = (sl & 0x8000) != 0, rDown = (sr & 0x8000) != 0, mDown = (sm & 0x8000) != 0;
    bool clicked = (lDown && !g_menuWasL) || (rDown && !g_menuWasR) || (mDown && !g_menuWasM)
                || ((sl & 1) != 0) || ((sr & 1) != 0) || ((sm & 1) != 0);
    g_menuWasL = lDown; g_menuWasR = rDown; g_menuWasM = mDown;
    if (clicked && n - g_menuOpenAt > 150) {
      POINT p = os_.cursor();
      for (auto& d : std::vector<shared_ptr<DockWin>>(docks)) {
        if (!d->dead && d->menuOpen && !overHit(*d, p)) {
          d->menuOpen = false;
          if (d->w && d->w->alive()) d->w->send("pv:dismiss", Json::array());
        }
      }
    }
  } else {
    g_menuWasL = g_menuWasR = g_menuWasM = false;
  }
  for (;;) {
    auto it = std::min_element(timers_.begin(), timers_.end(), [](const Timer& a, const Timer& b) { return a.due < b.due; });
    if (it == timers_.end() || it->due > n) break;
    auto fn = std::move(it->fn); timers_.erase(it);
    try { fn(); } catch (...) {}
  }
}

// ---------------------------------------------------------------- helpers
bool DockController::cfgFalse(const char* k) const { Json v = app_.cfg.get(k); return v.is_boolean() && !v.get<bool>(); }
bool DockController::displayOf(int64_t id, Display& out) const { for (auto& d : app_.wm.displays()) if (d.id == id) { out = d; return true; } return false; }
double DockController::scaleOf(const DockWin& dw) const { Display d; return displayOf(dw.display, d) && d.scale > 0 ? d.scale : 1.0; }
std::shared_ptr<DockController::DockWin> DockController::find(const Window* w) const { for (auto& d : docks) if (d->w == w) return d; return nullptr; }
void DockController::sendAll(const string& ch, const Json& payload) { for (auto& d : docks) if (!d->dead && d->w->alive()) d->w->send(ch, payload); }
bool DockController::knownHwnd(int64_t id) const { for (auto& kv : winsByKey) for (auto& w : kv.second) if (w.h == id) return true; return false; }
bool DockController::overHit(const DockWin& dw, POINT p) const {
  Rect wb = dw.w->boundsPx(); double sc = scaleOf(dw), x = (p.x - wb.x) / sc, y = (p.y - wb.y) / sc;
  for (auto& r : dw.hit) if (x >= r[0] && x <= r[2] && y >= r[1] && y <= r[3]) return true;
  return false;
}

// ---------------------------------------------------------------- windows (one dock per display)
static bool g_posAnim = false;
static string g_posOverride;
static string g_lastPos;
static int g_posGen = 0;
static string NormDockPos(const string& p) { return (p == "left" || p == "right") ? p : "bottom"; }
Rect DockController::dockRect(const Display& d) const {
  // Cover the full workArea persistently (empty area is click-through via hitRects) so switching dockPos
  // never resizes the HWND or recreates the DirectComposition swapchain (zero flicker).
  return d.workArea;
}
void DockController::makeDock(const Display& d) {
  Window* w = app_.wm.create("dock", d.id, dockRect(d), "dock.html");
  if (!w) return;
  auto dw = std::make_shared<DockWin>(); dw->w = w; dw->display = d.id; docks.push_back(dw);
  os_.acceptDrops(w->hwnd(), [this](std::vector<DropItem> items) { for (auto& i : items) pinItem(i.name, i.target); });
  w->setIgnoreMouse(true);
  if (!cfgFalse("showDock") && !fsDisplays.count(d.id)) { w->show(true); dw->visible = true; }
  Display dd = d; std::weak_ptr<DockWin> wk = dw;
  after(250, [this, wk, dd] { auto s = wk.lock(); if (s && !s->dead && !s->parked && s->w->alive()) s->w->setBoundsPx(dockRect(dd)); });
}
void DockController::dropDock(const shared_ptr<DockWin>& dw) {
  dw->dead = true; cancel(dw->hideTimer); cancel(dw->graceTimer);
  for (auto& kv : dw->bk) if (kv.second.id) app_.glass.destroy(kv.second.id);
  dw->bk.clear();
  if (pvCards && pvCards->dw == dw) pvCards.reset();
  if (peekSender_ == dw) peekSender_.reset();
  if (dw->w && dw->w->alive()) { os_.stopDrops(dw->w->hwnd()); app_.wm.destroy(dw->w); }
  docks.erase(std::remove(docks.begin(), docks.end(), dw), docks.end());
}
void DockController::layout() {
  if (g_lastPos.empty()) g_lastPos = NormDockPos(Str(app_.cfg.get("dockPos")));
  if (g_posAnim) return;
  Display target = app_.wm.targetDisplay(); auto ds = app_.wm.displays();
  {
    Json ddCfg = app_.cfg.get("dockDisplay");
    if (ddCfg.is_number_integer()) {
      int64_t wantId = ddCfg.get<int64_t>();
      for (auto& d : ds) if (d.id == wantId) { target = d; break; }
    }
  }
  std::set<int64_t> want{target.id};
  if (!cfgFalse("dockAll")) for (auto& d : ds) want.insert(d.id);
  for (auto& d : std::vector<shared_ptr<DockWin>>(docks)) if (d->dead || !d->w->alive() || !want.count(d->display)) dropDock(d);
  for (auto& id : want) {
    Display d; if (id == target.id) d = target; else if (!displayOf(id, d)) continue;
    shared_ptr<DockWin> have; for (auto& x : docks) if (x->display == id) have = x;
    if (!have) { makeDock(d); continue; }
    if (!have->parked) have->w->setBoundsPx(dockRect(d));
    std::weak_ptr<DockWin> wk = have; Display dd = d;
    after(250, [this, wk, dd] { if (g_posAnim) return; auto s = wk.lock(); if (s && !s->dead && !s->parked && s->w->alive()) s->w->setBoundsPx(dockRect(dd)); }); // a window moved across displays of different scale needs its bounds set again
  }
  reconcileGlass();
}
void DockController::relayoutSoon() { cancel(relayoutTimer_); relayoutTimer_ = after(400, [this] { layout(); }); }

// The dock slides away / back instead of popping.
void DockController::setDock(bool on) { for (auto& d : std::vector<shared_ptr<DockWin>>(docks)) if (!d->dead) setOneDock(*d, on && (!fsDisplays.count(d->display) || d->fsPeek || d->menuOpen || d->pv)); }
void DockController::setOneDock(DockWin& dw, bool on) {
  if (dw.shownState && *dw.shownState == on) return;
  dw.shownState = on; cancel(dw.hideTimer);
  if (on) { dw.w->show(true); dw.visible = true; dw.w->send("overlay", "in"); }
  else {
    Log::d("dock hidden: fullscreen / maximised on display %lld", fsDisplays.empty() ? 0LL : (long long)*fsDisplays.begin());
    dw.w->send("overlay", "out");
    std::weak_ptr<DockWin> wk; for (auto& d : docks) if (d.get() == &dw) wk = d;
    dw.hideTimer = after(450, [wk] { auto s = wk.lock(); if (s && !s->dead && !(s->shownState && *s->shownState)) { s->w->hide(); s->visible = false; } });
  }
  reconcileGlass();
}

void DockController::edgeZone(const DockWin& dw, POINT p, bool& atEdge, bool& inDock, bool& nearEdge) const {
  atEdge = inDock = nearEdge = false;
  Display d; if (!displayOf(dw.display, d)) return;
  double sf = d.scale > 0 ? d.scale : 1.0; const Rect& b = d.bounds;
  bool inScreen = p.x >= b.x && p.x < b.x + b.w && p.y >= b.y && p.y < b.y + b.h;
  double dockSize = std::max(24.0, std::min(50.0, Num(app_.cfg.get("dockSize"), 42))), bottom = Num(app_.cfg.get("dockBottom"), 6);
  int zone = Lround((dockSize * 1.8 + 44 + bottom) * sf);    // visible dock plus magnified icons
  int edgeTol = 6 + (int)std::ceil(3 * sf);
  string pos = Str(app_.cfg.get("dockPos"));
  if (pos == "left") {
    atEdge = inScreen && p.x < b.x + edgeTol; inDock = inScreen && p.x < b.x + zone; nearEdge = inScreen && p.x < b.x + Lround(120 * sf);
  } else if (pos == "right") {
    atEdge = inScreen && p.x >= b.x + b.w - edgeTol; inDock = inScreen && p.x >= b.x + b.w - zone; nearEdge = inScreen && p.x >= b.x + b.w - Lround(120 * sf);
  } else {
    atEdge = inScreen && p.y >= b.y + b.h - edgeTol; inDock = inScreen && p.y >= b.y + b.h - zone; nearEdge = inScreen && p.y >= b.y + b.h - Lround(120 * sf);
  }
}

static bool ShotToolActive(App& app) {
  Platform::Fg f;
  return app.plat.foregroundInfo(f) && IsShotToolExe(f.exe);
}
void DockController::checkFullscreen() {
  if (ShotToolActive(app_)) return;                              // screenshot overlay active: never fight its z-order or show/hide Dock
  for (auto& d : docks) if (d->pv || d->menuOpen) return;        // preview card or context menu is open: keep Dock visible until dismissed
  if (GetHooks().startPanelVisible && GetHooks().startPanelVisible()) return;  // Start Panel is open: never hide Dock underneath it
  POINT p = os_.cursor();
  std::set<int64_t> now_;                                        // displays whose Dock steps aside: fullscreen, or (dockShowMax off) a maximised window
  Json sf = app_.cfg.get("dockShowFs");
  bool showFs = sf.is_boolean() && sf.get<bool>(), hideMax = cfgFalse("dockShowMax");
  std::vector<Platform::ZWin> zl; if (hideMax) zl = app_.plat.zWindows();
  for (auto& d : docks) {
    if (d->dead) continue;
    bool away = !showFs && app_.plat.fullscreenOn(d->display);
    Display disp;
    if (!away && hideMax && displayOf(d->display, disp) && disp.mon) away = s3::RawMaxOnMonitor(zl, disp.mon, s3::SettingsWin{});
    // the game stays "there" while the keyboard is on another monitor
    HWND fg = GetForegroundWindow(); HWND& g = gameWnd_[d->display];
    if (displayOf(d->display, disp) && disp.mon) {
      if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) == disp.mon) g = GameWindowOn(fg, disp.mon) ? fg : nullptr;
      else if (!GameWindowOn(g, disp.mon)) g = nullptr;
    } else g = nullptr;
    const bool game = !showFs && g;
    if (game) {
      away = true; gameDisplays_.insert(d->display);
    } else gameDisplays_.erase(d->display);
    if (away) now_.insert(d->display);
  }
  for (auto& d : docks) {
    if (d->dead) continue;
    bool isFs = now_.count(d->display) > 0;
    if (isFs && !fsDisplays.count(d->display) && d->visible) {
      bool atEdge = false, inDock = false, nearEdge = false;
      edgeZone(*d, p, atEdge, inDock, nearEdge);
      if (inDock || overHit(*d, p) || d->menuOpen || d->pv) { d->fsPeek = true; d->fsLeave = 0; }
    } else if (!isFs && d->fsPeek) {
      d->fsPeek = false; d->fsDwell = 0; d->fsLeave = 0;
    }
  }
  if (now_ == fsDisplays) return;
  fsDisplays = now_;
  setDock(!cfgFalse("showDock"));
}

// ---------------------------------------------------------------- config
void DockController::onCfg(const string& k, const Json& v) {
  if (k == "showDock") setDock(!(v.is_boolean() && !v.get<bool>()));
  else if (k == "display" || k == "dockDisplay" || k == "dockAll") layout();
  else if (k == "dockPos") {
    string nextPos = NormDockPos(Str(v));
    string oldPos = g_lastPos.empty() ? "bottom" : g_lastPos;
    g_lastPos = nextPos;
    cancel(posAnimTimer_); posAnimTimer_ = 0;
    int gen = ++g_posGen;
    g_posOverride.clear();
    if (oldPos == nextPos || cfgFalse("showDock") || !cfgFalse("dockAutoHide") || docks.empty()) {
      g_posAnim = false;
      layout();
      sendAll("overlay", "pos:set:" + nextPos);
      reconcileGlass();
      return;
    }
    g_posAnim = true;
    reconcileGlass();
    bool sentAny = false;
    for (auto& d : docks) {
      if (d->dead || !d->w || !d->w->alive()) continue;
      Display disp; if (!displayOf(d->display, disp)) continue;
      if (d->parked) {
        d->parked = false; d->peek = true;
        d->w->setBoundsPx(disp.workArea);
      }
      if (!d->visible) { d->w->show(true); d->visible = true; }
      Json payload = {
        {"type", "pos-anim"},
        {"gen", gen},
        {"from", oldPos},
        {"to", nextPos}
      };
      d->w->send("overlay", payload);
      sentAny = true;
    }
    if (!sentAny) {
      g_posAnim = false;
      layout();
      sendAll("overlay", "pos:set:" + nextPos);
      return;
    }
    posAnimTimer_ = after(1450, [this, gen] { finishPosAnim(gen); });
  }
  else if (k == "dockRunning" || k == "dockBadges") pollRunning(true);
  else if (k == "dockPreview") { if (v.is_boolean() && !v.get<bool>()) sendAll("pv:dismiss", Json::array()); }
  else if (k == "uiTheme" || k == "dockMaterial" || k == "dockRadius") reconcileGlass();
  else if (k == "dockAutoHide") {
    bool ah = !(v.is_boolean() && !v.get<bool>());
    for (auto& d : docks) { d->peek.reset(); if (!ah && !d->dead) peekSet(*d, true); }
  }
  else if (k == "dockShowFs" || k == "dockShowMax") checkFullscreen();
  else if (k == "dockFromTaskbar") syncTaskbarPins();
  else if (k == "pinned") onPinnedChanged(v);
}
void DockController::finishPosAnim(int gen) {
  if (gen != g_posGen) return;
  cancel(posAnimTimer_); posAnimTimer_ = 0;
  if (!g_posAnim) return;
  g_posAnim = false;
  g_posOverride.clear();
  reconcileGlass();
  after(60, [this, gen] { if (gen == g_posGen && !g_posAnim) reconcileGlass(); });
}
static std::vector<string> Targets(const Json& list) {
  std::vector<string> out; if (list.is_array()) for (auto& p : list) out.push_back(Str(Get(p, "target")));
  return out;
}
void DockController::onPinnedChanged(const Json& v) {
  std::vector<string> was = std::move(lastPinned_), is = Targets(v);
  lastPinned_ = is;
  if (syncing_ || was.empty()) return;
  std::vector<string> gone;
  for (auto& t : was) if (std::find(is.begin(), is.end(), t) == is.end()) gone.push_back(t);
  if (gone.empty()) {   // same programs in a new order: from now on the Dock's own order wins over the taskbar's
    if (is.size() == was.size() && is != was) app_.cfg.set("dockOrdered", true);
    return;
  }
  if (gone.size() != 1 || is.size() + 1 != was.size()) return;   // a whole list being replaced is not "the user removed this"
  Json added = app_.cfg.get("dockAdded");
  if (added.is_array()) { Json a = WithoutProgram(added, gone[0]); if (a != added) app_.cfg.set("dockAdded", a); }
  rememberRemoved(gone[0]);
}
Json DockController::WithoutProgram(const Json& list, const string& target) {
  Json out = Json::array(); if (!list.is_array()) return out;
  for (auto& p : list) if (!sameProgram(p.is_string() ? p.get<string>() : Str(Get(p, "target")), target)) out.push_back(p);
  return out;
}
// Windows still lists it (we never delete taskbar files): record the removal so the sync does not bring it back
void DockController::rememberRemoved(const string& target) {
  std::vector<string> listed;
  for (auto& s : storeAumids_) if (sameProgram(s.target, target)) listed.push_back(s.target);
  if (auto base = readTaskbarPins()) for (auto& e : *base) if (sameProgram(e.second, target)) listed.push_back(e.second);
  if (listed.empty()) return;
  Json r = app_.cfg.get("dockRemoved"); if (!r.is_array()) r = Json::array();
  Json before = r;
  for (auto& t : listed) { r = WithoutTarget(r, LowerAscii(t)); r.push_back(LowerAscii(t)); }
  if (r != before) app_.cfg.set("dockRemoved", r);
}

// ---------------------------------------------------------------- which program a pin is
// Arguments that only say where the start came from do not make a different program; --app-id and friends do.
static string IdentityArgs(const string& a) {
  static const std::regex origin("--source-shortcut-location=\\S*|--from-startmenu|--processstart\\s+(\"[^\"]*\"|\\S+)");
  return Trim(std::regex_replace(LowerAscii(a), origin, ""));
}
std::string DockController::identity(const string& t) {
  auto it = idCache_.find(t); if (it != idCache_.end()) return it->second;
  string lt = LowerAscii(t), id;
  if (lt.rfind("shell:appsfolder\\", 0) == 0) id = "app:" + lt.substr(17);
  else if (EndsWithI(t, ".lnk")) {
    ShortcutInfo l = os_.readShortcut(t);
    if (!l.ok) return "file:" + lt;   // not cached: it may be readable next time
    string aumid = LowerAscii(l.aumid);
    if (!l.target.empty()) id = "exe:" + LowerAscii(l.target) + "|" + IdentityArgs(l.args);
    else if (aumid.find('!') != string::npos) id = "app:" + aumid;
    else if (aumid.find("windows.explorer") != string::npos) id = "exe:" + LowerAscii(os_.sysRoot()) + "\\explorer.exe|";
    else id = "file:" + lt;
  } else id = "exe:" + lt + "|";
  return idCache_.emplace(t, id).first->second;
}
// the folder of an "exe:" identity, with its trailing backslash
static string IdentityDir(const string& id) {
  if (id.rfind("exe:", 0) != 0) return {};
  string p = id.substr(4, id.find('|') - 4); size_t s = p.find_last_of('\\');
  return s == string::npos ? string() : p.substr(0, s + 1);
}
static string TwinName(const string& t) {   // "name (2).lnk" -> "name"
  static const std::regex copy(" \\(\\d+\\)$");
  if (!EndsWithI(t, ".lnk")) return {};
  string b = LowerAscii(BaseName(t)); b.resize(b.size() - 4);
  return std::regex_replace(b, copy, "");
}
bool DockController::sameProgram(const string& a, const string& b) {
  if (LowerAscii(a) == LowerAscii(b)) return true;
  if (a.empty() || b.empty()) return false;
  string x = identity(a), y = identity(b);
  auto canon = [this](const string& id) { auto i = alias_.find(id); return i == alias_.end() ? id : i->second; };
  if (canon(x) == canon(y)) return true;
  // a launcher that updates itself leaves "Game.lnk" -> Game\1.2\game.exe next to "Game (2).lnk" -> Game\Launcher.exe
  string n = TwinName(a), dx = IdentityDir(x), dy = IdentityDir(y);
  if (n.empty() || n != TwinName(b) || std::count(dx.begin(), dx.end(), '\\') < 2 || std::count(dy.begin(), dy.end(), '\\') < 2) return false;
  return dx.rfind(dy, 0) == 0 || dy.rfind(dx, 0) == 0;
}

// ---------------------------------------------------------------- running apps
std::string DockController::pinExe(const string& t) {
  auto si = storeInfo_.find(t); if (si != storeInfo_.end()) return si->second.exe;
  auto it = resolvedPin_.find(t);
  if (it == resolvedPin_.end()) {
    string p = t;
    if (EndsWithI(p, ".lnk")) {
      ShortcutInfo l = os_.readShortcut(p);
      if (l.ok) { if (!l.target.empty()) p = l.target; else if (LowerAscii(l.aumid).find("windows.explorer") != string::npos) p = os_.sysRoot() + "\\explorer.exe"; }
    }
    it = resolvedPin_.emplace(t, LowerAscii(p)).first;
  }
  return it->second;
}
void DockController::fetchDescs(const std::vector<string>& exes) {
  if (descBusy_ || exes.empty()) return; descBusy_ = true;
  os_.descriptions(exes, [this, exes](std::map<string, string> m) {
    for (auto& e : exes) { auto i = m.find(e); descCache_[e] = Trim(i == m.end() ? "" : i->second); }
    descBusy_ = false; pollRunning(true);
  });
}
// ---------------------------------------------------------------- unread marks on the real taskbar
// A program's own overlay badge (Discord's red number) is neither a notification nor in the window title. The Windows 11 taskbar
// exposes it to UI Automation as the button's help text ("Unread messages"). Read on a worker thread: UIA calls can be slow.
namespace {
struct TbMark { string appId; int count = 0; };
std::mutex g_tbMutex; std::vector<TbMark> g_tbMarks;
void TaskbarWatch() {
  if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
  IUIAutomation* uia = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), (void**)&uia)) || !uia) return;
  VARIANT v; VariantInit(&v); v.vt = VT_BSTR; v.bstrVal = SysAllocString(L"Taskbar.TaskListButtonAutomationPeer");
  IUIAutomationCondition* cond = nullptr; uia->CreatePropertyCondition(UIA_ClassNamePropertyId, v, &cond); VariantClear(&v);
  auto utf8 = [](BSTR b) { string s; if (b) { int n = WideCharToMultiByte(CP_UTF8, 0, b, -1, nullptr, 0, nullptr, nullptr); if (n > 1) { s.resize(n - 1); WideCharToMultiByte(CP_UTF8, 0, b, -1, s.data(), n, nullptr, nullptr); } SysFreeString(b); } return s; };
  while (cond) {
    std::vector<TbMark> found;
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);    // the primary one lists every pinned and running program
    IUIAutomationElement* root = nullptr; IUIAutomationElementArray* all = nullptr;
    if (tb && SUCCEEDED(uia->ElementFromHandle(tb, &root)) && root && SUCCEEDED(root->FindAll(TreeScope_Descendants, cond, &all)) && all) {
      int n = 0; all->get_Length(&n);
      for (int i = 0; i < n; i++) {
        IUIAutomationElement* e = nullptr; if (FAILED(all->GetElement(i, &e)) || !e) continue;
        BSTR help = nullptr, id = nullptr; e->get_CurrentHelpText(&help); e->get_CurrentAutomationId(&id);
        string h = utf8(help), a = utf8(id);
        if (!h.empty() && !a.empty()) {
          TbMark m; for (char& c : a) c = (char)tolower((unsigned char)c); m.appId = a;
          size_t d = h.find_first_of("0123456789"); if (d != string::npos) m.count = std::min(999, atoi(h.c_str() + d));
          found.push_back(m);
        }
        e->Release();
      }
    }
    if (all) all->Release(); if (root) root->Release();
    { std::lock_guard<std::mutex> l(g_tbMutex); g_tbMarks.swap(found); }
    Sleep(1500);
  }
}
}  // namespace

static int BadgeFromTitle(const string& t) {
  if (t.empty()) return 0;
  size_t i = 0;
  while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) i++;
  if (i >= t.size()) return 0;
  size_t closeLen = 0;
  char closeAscii = 0;
  if (t[i] == '(') { i++; closeAscii = ')'; }
  else if (t[i] == '[') { i++; closeAscii = ']'; }
  else if (i + 3 <= t.size() && (unsigned char)t[i] == 0xEF && (unsigned char)t[i + 1] == 0xBC && (unsigned char)t[i + 2] == 0x88) { i += 3; closeLen = 3; } // '（'
  else return 0;
  int val = 0; size_t digits = 0;
  while (i < t.size() && t[i] >= '0' && t[i] <= '9') { val = val * 10 + (t[i] - '0'); digits++; i++; if (val > 999) val = 999; }
  if (!digits) return 0;
  if (i < t.size() && t[i] == '+') i++;
  if (closeAscii) { if (i >= t.size() || t[i] != closeAscii) return 0; }
  else if (closeLen == 3) {
    if (i + 3 > t.size() || (unsigned char)t[i] != 0xEF || (unsigned char)t[i + 1] != 0xBC || (unsigned char)t[i + 2] != 0x89) return 0; // '）'
  }
  return val;
}

static string BaseExeNoExt(const string& exe) {
  size_t s = exe.find_last_of("\\/");
  string b = (s == string::npos) ? exe : exe.substr(s + 1);
  if (EndsWithI(b, ".exe")) b.resize(b.size() - 4);
  return LowerAscii(b);
}

struct WpnRow { int64_t id = 0; };
static std::map<string, int64_t> g_wpnOld;   // per program, the newest toast that was already over an hour old
static Json g_trayBadges = Json::object();   // pinned programs without a window (closed to the tray): target -> count
static const std::map<string, std::vector<int64_t>>& CachedWpnToastIds(int64_t nowMs) {
  static std::map<string, std::vector<int64_t>> cache;
  static int64_t lastMs = 0;
  static HMODULE mod = nullptr;
  static bool tried = false;
  using OpenV2Fn = int(*)(const char*, void**, int, const char*);
  using CloseFn = int(*)(void*);
  using PrepFn = int(*)(void*, const char*, int, void**, const char**);
  using StepFn = int(*)(void*);
  using ColTextFn = const unsigned char*(*)(void*, int);
  using ColInt64Fn = int64_t(*)(void*, int);
  using FinFn = int(*)(void*);
  using BusyFn = int(*)(void*, int);
  static OpenV2Fn fnOpen = nullptr; static CloseFn fnClose = nullptr; static PrepFn fnPrep = nullptr;
  static StepFn fnStep = nullptr; static ColTextFn fnText = nullptr; static ColInt64Fn fnInt64 = nullptr;
  static FinFn fnFin = nullptr; static BusyFn fnBusy = nullptr;
  if (nowMs - lastMs < 2000) return cache;
  lastMs = nowMs;
  if (!tried) {
    tried = true;
    mod = LoadLibraryW(L"winsqlite3.dll");
    if (mod) {
      fnOpen = (OpenV2Fn)GetProcAddress(mod, "sqlite3_open_v2");
      fnClose = (CloseFn)GetProcAddress(mod, "sqlite3_close");
      fnPrep = (PrepFn)GetProcAddress(mod, "sqlite3_prepare_v2");
      fnStep = (StepFn)GetProcAddress(mod, "sqlite3_step");
      fnText = (ColTextFn)GetProcAddress(mod, "sqlite3_column_text");
      fnInt64 = (ColInt64Fn)GetProcAddress(mod, "sqlite3_column_int64");
      fnFin = (FinFn)GetProcAddress(mod, "sqlite3_finalize");
      fnBusy = (BusyFn)GetProcAddress(mod, "sqlite3_busy_timeout");
    }
  }
  if (!fnOpen || !fnClose || !fnPrep || !fnStep || !fnText || !fnInt64 || !fnFin) return cache;
  wchar_t la[MAX_PATH]{};
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
  if (!n || n >= MAX_PATH) return cache;
  std::wstring wp = std::wstring(la) + L"\\Microsoft\\Windows\\Notifications\\wpndatabase.db";
  if (GetFileAttributesW(wp.c_str()) == INVALID_FILE_ATTRIBUTES) return cache;
  int u8n = WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (u8n <= 1) return cache;
  string u8(u8n - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1, u8.data(), u8n, nullptr, nullptr);
  void* db = nullptr;
  if (fnOpen(u8.c_str(), &db, 1 /*SQLITE_OPEN_READONLY*/, nullptr) != 0 || !db) {
    if (db) fnClose(db);
    return cache;
  }
  if (fnBusy) fnBusy(db, 30);
  FILETIME ft{}; GetSystemTimeAsFileTime(&ft);
  int64_t nowFt = ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
  const char* sql = "SELECT h.PrimaryId, n.Id, n.ExpiryTime, n.ArrivalTime FROM Notification n JOIN NotificationHandler h ON n.HandlerId = h.RecordId WHERE n.Type = 'toast'";
  void* st = nullptr;
  std::map<string, std::vector<int64_t>> next;
  if (fnPrep(db, sql, -1, &st, nullptr) == 0 && st) {
    while (fnStep(st) == 100 /*SQLITE_ROW*/) {
      const unsigned char* tx = fnText(st, 0);
      int64_t id = fnInt64(st, 1);
      int64_t exp = fnInt64(st, 2);
      if (tx && id > 0 && (exp == 0 || exp > nowFt)) {
        const string pid = LowerAscii((const char*)tx); next[pid].push_back(id);
        if (fnInt64(st, 3) < nowFt - 36000000000LL && id > g_wpnOld[pid]) g_wpnOld[pid] = id;
      }
    }
    fnFin(st);
  }
  fnClose(db);
  cache.swap(next);
  return cache;
}

static int WpnBadgeFor(const std::map<string, std::vector<int64_t>>& wpn, const string& exe, const string& name, bool isFocused, const string& appKey) {
  static std::map<string, int64_t> seenMaxId;
  static std::map<string, uint64_t> focusSince;
  static bool initialized = false;
  if (!initialized) {
    initialized = true;
    // On startup, toasts over an hour old count as seen so they do not stick on icons; recent ones are still unread.
    for (auto& [pid, mx] : g_wpnOld) seenMaxId["pid:" + pid] = mx;
  }
  if (wpn.empty()) return 0;
  uint64_t nowMs = GetTickCount64();
  bool clearNow = false;
  if (isFocused) {
    auto it = focusSince.find(appKey);
    if (it == focusSince.end()) focusSince[appKey] = nowMs;
    else if (nowMs - it->second >= 600) clearNow = true;  // a moment in front counts as read (not a mere alt-tab pass)
  } else {
    focusSince.erase(appKey);
  }
  string base = BaseExeNoExt(exe);
  string nm = LowerAscii(name);
  int count = 0;
  int64_t appSeen = seenMaxId.count(appKey) ? seenMaxId[appKey] : 0;
  int64_t maxMatchId = appSeen;
  for (auto& [pid, ids] : wpn) {
    bool match = (base.size() >= 3 && pid.find(base) != string::npos) || (nm.size() >= 3 && pid.find(nm) != string::npos);
    if (!match) continue;
    int64_t pidSeen = seenMaxId.count("pid:" + pid) ? seenMaxId["pid:" + pid] : 0;
    int64_t thr = std::max(appSeen, pidSeen);
    for (int64_t id : ids) {
      if (id > maxMatchId) maxMatchId = id;
      if (id > thr) count++;
    }
    if (clearNow) {
      int64_t mx = pidSeen; for (int64_t id : ids) if (id > mx) mx = id;
      seenMaxId["pid:" + pid] = mx;
    }
  }
  if (clearNow) {
    seenMaxId[appKey] = maxMatchId;
    return 0;
  }
  return count > 999 ? 999 : count;
}

void DockController::pollRunning(bool force) {
  if (force) runSig_.clear();
  std::vector<AppGroup> list = cfgFalse("dockRunning") ? std::vector<AppGroup>{} : GroupWindows(os_.enumWindows());
  for (auto& g : list) if (!runOrder_.count(g.key)) runOrder_[g.key] = ++runSeq_;
  for (auto it = runOrder_.begin(); it != runOrder_.end();) { bool has = std::any_of(list.begin(), list.end(), [&](const AppGroup& g) { return g.key == it->first; }); it = has ? std::next(it) : runOrder_.erase(it); }
  std::stable_sort(list.begin(), list.end(), [&](const AppGroup& a, const AppGroup& b) { return runOrder_[a.key] < runOrder_[b.key]; });
  hwndByKey.clear(); winsByKey.clear();
  for (auto& g : list) { hwndByKey[g.key] = g.hwnds; winsByKey[g.key] = g.wins; }
  std::vector<string> need; for (auto& g : list) if (!descCache_.count(g.exe) && std::find(need.begin(), need.end(), g.exe) == need.end() && need.size() < 40) need.push_back(g.exe);
  bool showBadges = !cfgFalse("dockBadges");
  static const std::map<string, std::vector<int64_t>> emptyWpn;
  const auto& wpn = showBadges ? CachedWpnToastIds(now()) : emptyWpn;
  HWND fg = GetForegroundWindow();
  HWND fgRoot = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
  groups = list;
  running = Json::array();
  for (auto& g : list) {
    auto d = descCache_.find(g.exe);
    string fname = FriendlyName(d == descCache_.end() ? "" : d->second, g.name, g.title);
    bool isFocused = false;
    if (fg) {
      for (int64_t hw : g.hwnds) {
        if ((HWND)hw == fg || (HWND)hw == fgRoot) { isFocused = true; break; }
      }
    }
    int badge = 0;
    if (showBadges) {
      badge = BadgeFromTitle(g.title);
      for (auto& w : g.wins) badge = std::max(badge, BadgeFromTitle(w.title));
      badge = std::max(badge, WpnBadgeFor(wpn, g.exe, fname, isFocused, g.key));
    }
    bool dot = false;     // the program marks its taskbar button as unread; follows the taskbar, so it goes away once read
    if (showBadges) {
      string base = BaseExeNoExt(g.exe), nm = LowerAscii(fname);
      std::lock_guard<std::mutex> l(g_tbMutex);
      for (auto& m : g_tbMarks) {
        if (!((base.size() >= 3 && m.appId.find(base) != string::npos) || (nm.size() >= 3 && m.appId.find(nm) != string::npos))) continue;
        badge = std::max(badge, m.count); dot = true;
      }
    }
    bool flash = false;   // lasts until the program is brought to the front
    for (int64_t hw : g.hwnds) if (flashing_.count(hw)) { if (isFocused) flashing_.erase(hw); else flash = showBadges; }
    running.push_back({{"key", g.key}, {"exe", g.exe}, {"name", fname}, {"title", g.title}, {"n", g.hwnds.size()}, {"open", isFocused}, {"badge", badge}, {"flash", flash}, {"dot", dot}});
  }
  Json pins = Json::object(); Json pinned = app_.cfg.get("pinned");
  if (pinned.is_array()) for (auto& p : pinned) if (p.is_object() && p.contains("target")) pins[Str(p["target"])] = pinExe(Str(p["target"]));
  Json tray = Json::object();
  if (showBadges && pinned.is_array()) for (auto& p : pinned) {
    if (!p.is_object() || !p.contains("target")) continue;
    const string target = Str(p["target"]), exe = pinExe(target);
    string base = BaseExeNoExt(exe);
    if (base == "update" || base == "launcher" || base == "app" || base == "start" || base == "setup") base.clear();   // says nothing about the program
    bool open = false; for (auto& g : list) if (!base.empty() && BaseExeNoExt(g.exe) == base) open = true;
    if (open) continue;                                                      // it has a window: counted above
    const int n = WpnBadgeFor(wpn, base, Str(Get(p, "name")), false, "pin:" + target);
    if (n > 0) tray[target] = n;
  }
  g_trayBadges = tray;
  string sig = Json::array({running, pins, tray}).dump();
  if (sig != runSig_) { runSig_ = sig; sendAll("running", Json{{"running", running}, {"pins", pins}, {"tray", tray}}); }
  fetchDescs(need);
}

// ---------------------------------------------------------------- icons
Json DockController::iconOf(const string& target) {
  if (const string* c = icons.touch(target)) return c->empty() ? Json(nullptr) : Json(*c);
  string url;
  auto si = storeInfo_.find(target);
  if (si != storeInfo_.end() && !si->second.icon.empty()) { url = os_.pngFileDataUrl(si->second.icon); if (!url.empty()) { icons.put(target, url); return url; } }
  string src = target; int idx = 0;
  if (EndsWithI(src, ".lnk")) {
    ShortcutInfo l = os_.readShortcut(src);
    string tgt = !l.target.empty() ? l.target : (LowerAscii(l.aumid).find("windows.explorer") != string::npos ? os_.sysRoot() + "\\explorer.exe" : string());
    if (!l.icon.empty() && os_.fileExists(l.icon)) { src = l.icon; idx = l.iconIndex; }       // the icon the shortcut names, with its index
    else if (!tgt.empty() && os_.fileExists(tgt)) src = tgt;                                    // otherwise the program's own icon
  }
  url = os_.iconDataUrl(src, idx);
  icons.put(target, url);
  return url.empty() ? Json(nullptr) : Json(url);
}

// ---------------------------------------------------------------- taskbar pins
void DockController::refreshStorePins(std::function<void()> done) {
  if (storeBusy_) { done(); return; }
  tbBlob_ = os_.taskbandBlob();
  if (tbBlob_.empty()) { done(); return; }
  string key(tbBlob_.begin(), tbBlob_.end());
  if (key == storeBlobKey_) { done(); return; }
  storeBlobKey_ = key; storeAumids_.clear();
  auto ids = ExtractAumids(tbBlob_);
  if (ids.empty()) { done(); return; }
  storeBusy_ = true;
  os_.queryStoreApps(ids, [this, done](std::vector<StoreApp> list) {
    for (auto& s : list) {
      string target = string("shell:AppsFolder\\") + s.id, name = s.name.empty() ? s.id : s.name;
      storeInfo_[target] = {name, s.icon, LowerAscii(s.exe)};
      storeAumids_.push_back({target, name, BlobFind(tbBlob_, s.id)});
    }
    storeBusy_ = false; done();
  });
}
std::optional<std::vector<std::pair<string, string>>> DockController::readTaskbarPins() {   // (name, target)
  auto files = os_.taskbarPinFiles(); if (!files) return std::nullopt;
  std::map<string, int> known; Json pinned = app_.cfg.get("pinned");
  if (pinned.is_array()) { int i = 0; for (auto& p : pinned) known[LowerAscii(Str(Get(p, "target")))] = i++; }
  std::vector<std::pair<string, string>> list;
  for (auto& f : *files) { string b = BaseName(f); if (EndsWithI(b, ".lnk")) list.push_back({b.substr(0, b.size() - 4), f}); }
  auto kn = [&](const std::pair<string, string>& x) { auto i = known.find(LowerAscii(x.second)); return i == known.end() ? 1000000 : i->second; };
  std::sort(list.begin(), list.end(), [&](auto& a, auto& b) { int ka = kn(a), kb = kn(b); if (ka != kb) return ka < kb; return LowerAscii(a.first) < LowerAscii(b.first); });
  if (!tbBlob_.empty()) {   // interleave Store apps at the position Windows keeps them in the taskbar's own pin list
    struct E { std::pair<string, string> x; int64_t at; }; std::vector<E> all;
    for (auto& x : list) { int64_t a = BlobFind(tbBlob_, x.first + ".lnk"); all.push_back({x, a < 0 ? 1000000000 : a}); }
    for (auto& s : storeAumids_) all.push_back({{s.name, s.target}, s.at < 0 ? 1000000000 : s.at});
    std::stable_sort(all.begin(), all.end(), [](const E& a, const E& b) { return a.at < b.at; });
    std::vector<std::pair<string, string>> out; for (auto& e : all) out.push_back(e.x); return out;
  }
  return list;
}
void DockController::syncTaskbarPins(std::function<void()> done) {
  if (cfgFalse("dockFromTaskbar") || pinsBusy_) { if (done) done(); return; }
  pinsBusy_ = true;
  refreshStorePins([this, done] {
    pinsBusy_ = false;
    auto base = readTaskbarPins();
    if (base) {   // the taskbar's list, minus what was removed in the Dock, plus what was added in the Dock
      Json removed = app_.cfg.get("dockRemoved"), added = app_.cfg.get("dockAdded"), cur = app_.cfg.get("pinned");
      // a shortcut the user unpinned in Windows is forgotten, so pinning it there again shows it again
      if (removed.is_array() && !base->empty()) {
        Json keep = Json::array();
        for (auto& r : removed) {
          string t = Str(r);
          if (!EndsWithI(t, ".lnk") || std::any_of(base->begin(), base->end(), [&](auto& e) { return LowerAscii(e.second) == t; })) keep.push_back(r);
        }
        if (keep != removed) { app_.cfg.set("dockRemoved", keep); removed = keep; }
      }
      Json arr = Json::array();
      auto push = [&](const string& name, const string& target) {
        if (target.empty()) return;
        if (removed.is_array()) for (auto& r : removed) if (sameProgram(Str(r), target)) return;
        for (auto& p : arr) {
          string have = Str(p["target"]);
          if (!sameProgram(have, target)) continue;
          // remember that both start the same program, so the dropped one's exe also counts as this pin
          string group = identity(have), other = identity(target);
          if (auto g = alias_.find(group); g != alias_.end()) group = g->second;
          if (other != group) alias_[other] = group;
          string dn = IdentityDir(identity(target)), dh = IdentityDir(identity(have));   // of two copies keep the one outside the version folder
          if (!dn.empty() && dn.size() < dh.size() && !TwinName(target).empty()) p = {{"name", name}, {"target", target}};
          return;
        }
        arr.push_back({{"name", name}, {"target", target}});
      };
      for (auto& e : *base) push(e.first, e.second);
      if (added.is_array()) for (auto& a : added) push(Str(Get(a, "name")), Str(Get(a, "target")));
      Json ordered = app_.cfg.get("dockOrdered");
      if (ordered.is_boolean() && ordered.get<bool>() && cur.is_array()) {   // the user's order stays; new pins go after it
        std::vector<std::pair<size_t, Json>> v;
        for (auto& p : arr) {
          size_t i = 0; while (i < cur.size() && !sameProgram(Str(Get(cur[i], "target")), Str(p["target"]))) i++;
          v.push_back({i, p});
        }
        std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first < b.first; });
        arr = Json::array(); for (auto& e : v) arr.push_back(e.second);
      }
      if ((!arr.empty() || !base->empty()) && arr != cur) { syncing_ = true; app_.cfg.set("pinned", arr); syncing_ = false; }
      ensureStoreInfo();
    }
    if (done) done();
  });
}

// ---------------------------------------------------------------- pins made in the Dock
static Json WithoutTarget(const Json& list, const string& lower) {   // dockAdded / pinned entries, or dockRemoved strings
  Json out = Json::array(); if (!list.is_array()) return out;
  for (auto& p : list) if (LowerAscii(p.is_string() ? p.get<string>() : Str(Get(p, "target"))) != lower) out.push_back(p);
  return out;
}
bool DockController::isPinned(const string& target) {
  Json cur = app_.cfg.get("pinned");
  if (cur.is_array()) for (auto& p : cur) if (sameProgram(Str(Get(p, "target")), target)) return true;
  return false;
}
// Store apps need their logo and running exe (the taskbar blob only covers the ones pinned in Windows)
void DockController::ensureStoreInfo() {
  std::vector<string> ids; Json cur = app_.cfg.get("pinned");
  if (cur.is_array()) for (auto& p : cur) {
    string t = Str(Get(p, "target"));
    if (t.rfind("shell:AppsFolder\\", 0) != 0 || t.find('!') == string::npos) continue;
    auto si = storeInfo_.find(t); if (si != storeInfo_.end() && !si->second.icon.empty()) continue;
    if (storeAsked_.insert(t).second) ids.push_back(t.substr(17));
  }
  if (ids.empty()) return;
  os_.queryStoreApps(ids, [this](std::vector<StoreApp> list) {
    for (auto& s : list) storeInfo_["shell:AppsFolder\\" + s.id] = {s.name.empty() ? s.id : s.name, s.icon, LowerAscii(s.exe)};
    pollRunning(true);
  });
}
void DockController::pinItem(string name, string target, const string& exe) {
  if (target.empty()) return;
  if (EndsWithI(target, ".lnk")) {   // a Store app's shortcut has no target path: pin the app itself
    ShortcutInfo l = os_.readShortcut(target);
    if (l.ok && l.target.empty() && l.aumid.find('!') != string::npos) target = "shell:AppsFolder\\" + l.aumid;
  }
  string lt = LowerAscii(target);
  Json removed = app_.cfg.get("dockRemoved");
  if (removed.is_array()) { Json r = WithoutProgram(removed, target); if (r != removed) app_.cfg.set("dockRemoved", r); }
  if (!exe.empty() && !storeInfo_.count(target)) storeInfo_[target] = {name, "", LowerAscii(exe)};
  if (!isPinned(target)) {
    Json item = {{"name", name}, {"target", target}};
    Json added = WithoutTarget(app_.cfg.get("dockAdded"), lt); added.push_back(item); app_.cfg.set("dockAdded", added);
    Json cur = app_.cfg.get("pinned"); if (!cur.is_array()) cur = Json::array();
    cur.push_back(item); app_.cfg.set("pinned", cur);
  }
  ensureStoreInfo();
  pollRunning(false);
}
void DockController::unpinItem(const string& target) {
  if (target.empty()) return;
  Json added = app_.cfg.get("dockAdded");
  if (added.is_array()) app_.cfg.set("dockAdded", WithoutProgram(added, target));
  syncing_ = true; app_.cfg.set("pinned", WithoutProgram(app_.cfg.get("pinned"), target)); syncing_ = false;
  rememberRemoved(target);   // "Remove from Dock" only: the taskbar's own shortcut stays where it is
  pollRunning(false);
}

void DockController::launchTarget(const string& t) { if (!t.empty()) os_.launch(t); }

// ---------------------------------------------------------------- context menu (drawn by the page; the actions stay here)
namespace {
struct DockMenuText {
  const char* open, *openNew, *switchTo, *closeWin, *closeAll, *forceQuit;
  const char* pinDock, *unpinDock, *pinTb, *unpinTb, *emptyTrash;
  const char* openLp, *settings;
};
const DockMenuText& MenuStrings(const std::string& lang) {
  static const DockMenuText zhTW = {"開啟", "開新視窗", "切換到此程式", "關閉視窗", "關閉所有視窗", "強制結束程式", "保留在 Dock", "從 Dock 移除", "釘選至工作列", "從工作列移除", "清空垃圾桶", "開啟啟動台", "Auradesktop 設定…"};
  static const DockMenuText zhCN = {"打开", "打开新窗口", "切换到此程序", "关闭窗口", "关闭所有窗口", "强制结束程序", "保留在 Dock", "从 Dock 移除", "固定到任务栏", "从任务栏取消固定", "清空回收站", "打开启动台", "Auradesktop 设置…"};
  static const DockMenuText ja   = {"開く", "新規ウィンドウ", "このアプリに切替", "ウィンドウを閉じる", "すべて閉じる", "強制終了", "Dock に残す", "Dock から削除", "タスクバーにピン留め", "タスクバーからピン留め解除", "ごみ箱を空にする", "ランチパッドを開く", "Auradesktop 設定…"};
  static const DockMenuText ko   = {"열기", "새 창 열기", "이 앱으로 전환", "창 닫기", "모든 창 닫기", "강제 종료", "Dock에 유지", "Dock에서 제거", "작업 표시줄에 고정", "작업 표시줄에서 고정 해제", "휴지통 비우기", "런치패드 열기", "Auradesktop 설정…"};
  static const DockMenuText en   = {"Open", "New Window", "Switch to App", "Close Window", "Close All Windows", "Force Quit", "Keep in Dock", "Remove from Dock", "Pin to Taskbar", "Unpin from Taskbar", "Empty Recycle Bin", "Open Launchpad", "Auradesktop Settings…"};
  if (lang == "zh-CN") return zhCN;
  if (lang == "ja") return ja;
  if (lang == "ko") return ko;
  if (lang == "en") return en;
  return zhTW;
}
}  // namespace

void DockController::dockMenu(DockWin* from, const Json& info, const Json& pos) {
  struct Item { string label; bool sep = false, enabled = true, danger = false; std::function<void()> click; bool raw = false; };
  std::vector<Item> t; string kind = Str(Get(info, "kind")), name = Str(Get(info, "name")), key = Str(Get(info, "key")), target = Str(Get(info, "target")), exe = Str(Get(info, "exe"));
  const auto& tx = MenuStrings(app_.cfg.getStr("language", "en"));
  if (kind == "extra") {
    string ex = Str(Get(info, "extra"));
    t = {{name, false, false, false, nullptr}, {"", true, true, false, nullptr}, {tx.open, false, true, false, [this, ex] { if (ex == "dl") os_.openDownloads(); else if (ex == "trash") os_.openRecycleBin(); }}};
    if (ex == "trash") {
      t.push_back({"", true, true, false, nullptr});
      t.push_back({tx.emptyTrash, false, true, true, [this] { os_.emptyRecycleBin(); }});
    }
  }
  else if (kind == "lp") t = {{tx.openLp, false, true, false, [] { if (hooks().launchpad) hooks().launchpad(true); }}, {"", true, true, false, nullptr}, {tx.settings, false, true, false, [] { if (hooks().openSettings) hooks().openSettings(); }}};
  else {
    bool run = !key.empty();
    auto hw = [this, key] { auto i = hwndByKey.find(key); return i == hwndByKey.end() ? std::vector<int64_t>{} : i->second; };
    t.push_back({name, false, false, false, nullptr}); t.push_back({"", true, true, false, nullptr});
    string aumid;   // a running Store app is pinned (and opened) by its app id: its exe under WindowsApps cannot be started directly
    if (target.empty()) for (int64_t h : hw()) { aumid = os_.aumidOfWindow(h); if (aumid.find('!') != string::npos) break; aumid.clear(); }
    string launchT = !target.empty() ? target : !aumid.empty() ? "shell:AppsFolder\\" + aumid : exe;
    // Windows native Jump List items ordered 3 (top: recent) -> 2 (middle: tasks) -> 1 (bottom: core actions)
    std::string jlExe = exe;
    std::string jlAumid = aumid;
    if (!target.empty() && EndsWithI(target, ".lnk")) {
      ShortcutInfo sc = os_.readShortcut(target);
      if (sc.ok) {
        if (jlExe.empty() && !sc.target.empty()) jlExe = sc.target;
        if (jlAumid.empty() && !sc.aumid.empty()) jlAumid = sc.aumid;
      }
    } else if (jlExe.empty() && !target.empty() && EndsWithI(target, ".exe")) {
      jlExe = target;
    }
    if (jlAumid.empty()) {
      for (int64_t h : hw()) {
        string wa = os_.aumidOfWindow(h);
        if (!wa.empty()) { jlAumid = wa; break; }
      }
    }
    auto jl = ReadJumpList(jlAumid, jlExe, 10, 6);
    std::vector<JumpItem> jlRecent, jlTasks;
    for (const auto& ji : jl) (ji.isTask ? jlTasks : jlRecent).push_back(ji);
    if (!jlRecent.empty()) {
      for (const auto& ji : jlRecent) t.push_back({ji.title, false, true, false, [ji] { LaunchJumpItem(ji); }, true});
      t.push_back({"", true, true, false, nullptr});
    }
    if (!jlTasks.empty()) {
      for (const auto& ji : jlTasks) t.push_back({ji.title, false, true, false, [ji] { LaunchJumpItem(ji); }, true});
      t.push_back({"", true, true, false, nullptr});
    }
    // 1 (bottom): core actions
    if (run) t.push_back({tx.switchTo, false, true, false, [this, hw] { os_.activate(hw(), false); }});
    t.push_back({run ? tx.openNew : tx.open, false, true, false, [this, launchT] { launchTarget(launchT); }});
    if (run) {
      t.push_back({tx.forceQuit, false, true, false, [this, hw] { os_.forceClose(hw()); after(300, [this] { pollRunning(true); }); }});
      t.push_back({hw().size() > 1 ? string(tx.closeAll) + " (" + std::to_string(hw().size()) + ")" : tx.closeWin, false, true, false, [this, hw] { os_.closeWindows(hw()); after(500, [this] { pollRunning(true); }); }});
    }
    t.push_back({"", true, true, false, nullptr});
    if (!launchT.empty()) {
      if (isPinned(launchT)) t.push_back({tx.unpinDock, false, true, true, [this, launchT] { unpinItem(launchT); }});
      else { string x = aumid.empty() ? string() : exe; t.push_back({tx.pinDock, false, true, false, [this, launchT, name, x] { pinItem(name, launchT, x); }}); }
    }
  }
  menuClicks_.clear(); Json items = Json::array();
  for (auto& it : t) { menuClicks_.push_back(it.click); items.push_back({{"label", it.label}, {"sep", it.sep}, {"off", !it.enabled}, {"danger", it.danger}, {"raw", it.raw}}); }
  if (from) {
    from->menuOpen = true;
    from->leaveTicks = 0;
    if (fsDisplays.count(from->display)) { from->fsPeek = true; from->fsLeave = 0; }
    g_menuOpenAt = now();
    // Clear any latched low-bit click flags from opening the menu
    g_menuWasL = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    g_menuWasR = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    g_menuWasM = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
    from->w->sendArgs("dock:menu:show", {items, pos});
  }
}

// ---------------------------------------------------------------- Aero peek / preview card
void DockController::peekSet(DockWin& dw, bool on) {
  if (dw.peek && *dw.peek == on) return;
  dw.peek = on;
  cancel(dw.hideTimer); dw.hideTimer = 0;
  if (on) {
    if (dw.parked && dw.w && dw.w->alive()) {
      Display d;
      dw.parked = false;
      if (displayOf(dw.display, d)) dw.w->setBoundsPx(dockRect(d));
    }
    // a full screen window of our own (the player) is topmost too and may sit above: come back to the front
    if (dw.w && dw.w->alive()) SetWindowPos(dw.w->hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    dw.w->send("peek", true);
  } else {
    Log::d("dock tucked (click elsewhere)");
    dw.w->send("peek", false);
    if (!cfgFalse("dockAutoHide") && dw.w && dw.w->alive()) {
      std::weak_ptr<DockWin> wk = find(dw.w);
      dw.hideTimer = after(280, [this, wk] {
        auto s = wk.lock();
        if (!s || s->dead || !s->w || !s->w->alive()) return;
        s->hideTimer = 0;
        if ((s->peek && *s->peek) || s->pv || s->menuOpen) return;
        if (!s->parked) {
          // Move off-screen with identical size: WebView2 GPU swapchain stays warm (zero flicker/lag), zero pixels over desktop!
          SetWindowPos(s->w->hwnd(), nullptr, -16000, -16000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
          s->parked = true;
          Log::d("[dock] parked off-screen while tucked");
        }
        reconcileGlass();
      });
    }
  }
}
void DockController::peekEnd(const char* why) {
  if (livePeek) { livePeek = false; os_.peekLive(false, 0, 0); reconcileGlass(); Log::d("peek end %s", why ? why : ""); }
  if (peekSender_ && !peekSender_->dead && peekSender_->w->alive()) {
    POINT p = os_.cursor(); bool inBox = false;
    if (pvCards && pvCards->hasBox) inBox = p.x >= pvCards->bl && p.x <= pvCards->br && p.y >= pvCards->bt && p.y <= pvCards->bb;
    peekSender_->w->sendArgs("pv:peeking", {false, inBox});
  }
}
void DockController::peekStart(int64_t id) {
  if (!livePeek && peekTried_ != id) { peekTried_ = id; Log::d("peek try %lld known=%d cards=%d", (long long)id, (int)knownHwnd(id), (int)pvCards.has_value()); }
  if (cfgFalse("dockPreview") || !knownHwnd(id) || !pvCards) return;
  peekTried_ = 0; auto dw = pvCards->dw; peekKeep_ = (int64_t)(intptr_t)dw->w->hwnd(); peekTarget_ = id; peekSender_ = dw;
  app_.plat.keepThroughPeek(dw->w->hwnd());   // ensure WebView2 child HWNDs stay visible alongside DGNativeBacker during Aero Peek
  if (os_.peekLive(true, id, peekKeep_)) {
    if (!livePeek) Log::d("peek start %lld", (long long)id);
    livePeek = true; peekAt_ = now();
    reconcileGlass();
    dw->w->sendArgs("pv:peeking", {true});
    return;
  }
  Log::d("peek live failed %lld", (long long)id);    // (Electron then showed a screenshot window; DWM's call is the same here and has no fallback yet)
}
void DockController::peekStep() {            // every 40 ms: dwell on a card -> big peek; leaving the cards ends it
  if (!pvCards) { dwellId_ = 0; return; }
  POINT p = os_.cursor(); const Card* hit = nullptr;
  for (auto& c : pvCards->list) if (p.x >= c.l - 2 && p.x <= c.r + 2 && p.y >= c.t - 2 && p.y <= c.b + 2) { hit = &c; break; }
  if (!hit) { dwellId_ = 0; if (livePeek) { if (++offCards_ >= 3) peekEnd("pointer left cards"); } return; }
  offCards_ = 0;
  if (hit->id != dwellId_) { dwellId_ = hit->id; dwellT_ = now(); if (livePeek) peekStart(hit->id); return; }   // already peeking: follow the pointer at once
  if (!livePeek && now() - dwellT_ >= 250) return peekStart(hit->id);
  if (livePeek && now() - peekAt_ >= 150) { peekAt_ = now(); os_.peekLive(true, peekTarget_, peekKeep_); }          // DWM drops it on some z-order changes
}

// ---------------------------------------------------------------- thumbnails
void DockController::releaseThumbs() {
  cancel(relT_);
  relT_ = after(2500, [this] { for (auto& d : docks) if (d->pv) return; thumbCache.clear(); });
}
void DockController::refreshThumbs(shared_ptr<DockWin> dw, const string& key) {
  if (thumbBusy_ || now() - thumbAt_ < 1200) {
    thumbAgain_ = true; thumbAgainDw_ = dw; thumbAgainKey_ = key;
    if (!thumbBusy_) { cancel(thumbRetry_); thumbRetry_ = after((int)std::max<int64_t>(0, 1250 - (now() - thumbAt_)), [this] { if (thumbAgain_ && !thumbBusy_) { thumbAgain_ = false; auto d = thumbAgainDw_; refreshThumbs(d, thumbAgainKey_); } }); }
    return;
  }
  thumbAt_ = now(); thumbBusy_ = true; uint64_t tok = ++thumbTok_; int64_t t0 = now();
  std::vector<int64_t> hw; auto i = winsByKey.find(key); if (i != winsByKey.end()) for (auto& w : i->second) hw.push_back(w.h);
  thumbTimeout_ = after(6000, [this, tok] {      // a hung capture must not block every later refresh
    if (tok != thumbTok_ || !thumbBusy_) return;
    Log::d("thumbs failed: capture timed out"); thumbBusy_ = false; ++thumbTok_;
    if (thumbAgain_) { thumbAgain_ = false; auto d = thumbAgainDw_; refreshThumbs(d, thumbAgainKey_); }
  });
  os_.captureThumbs(hw, [this, tok, dw, key, t0](ThumbResult r) { thumbsDone(tok, dw, key, std::move(r), t0); });
}
void DockController::thumbsDone(uint64_t tok, shared_ptr<DockWin> dw, const string& key, ThumbResult r, int64_t t0) {
  if (tok != thumbTok_ || !thumbBusy_) return;   // late answer of a capture that already timed out
  cancel(thumbTimeout_);
  for (auto& kv : r.thumbs) thumbCache[kv.first] = kv.second;
  for (auto it = thumbCache.begin(); it != thumbCache.end();) { if (!r.thumbs.count(it->first) && !knownHwnd(it->first)) it = thumbCache.erase(it); else ++it; }   // a minimised window keeps its last picture; closed ones go
  auto wi = winsByKey.find(key); std::vector<WinInfo> wins = wi == winsByKey.end() ? std::vector<WinInfo>{} : wi->second;
  int miss = 0, notListed = 0; for (auto& w : wins) if (!thumbCache.count(w.h)) { miss++; if (!r.thumbs.count(w.h)) notListed++; }
  if (miss) Log::d("thumbs missing for %d/%d windows of %s (not in the capture list: %d, capture list %d)", miss, (int)wins.size(), key.c_str(), notListed, r.listed);
  if (dw && !dw->dead && dw->w->alive()) {
    Json l = Json::array(); for (auto& w : wins) { auto c = thumbCache.find(w.h); l.push_back({{"id", w.h}, {"thumb", c == thumbCache.end() ? Json(nullptr) : Json(c->second)}}); }
    dw->w->sendArgs("pv:thumbs", {key, l});
  }
  if (now() - t0 > 300) Log::d("thumbs %lldms", (long long)(now() - t0));
  thumbBusy_ = false;
  if (thumbAgain_) { thumbAgain_ = false; auto d = thumbAgainDw_; refreshThumbs(d, thumbAgainKey_); }
}

// ---------------------------------------------------------------- edge poll (auto-hide, click-outside dismissal)
void DockController::edgeStep() {
  if (ShotToolActive(app_)) { edgeFast_ = false; return; }       // never raise/peek Dock above a screenshot overlay
  edgeFast_ = false;
  bool down = os_.leftDown(), click = down && !wasDown_; wasDown_ = down;
  POINT p = os_.cursor();           // physical pixels: with several displays at different scales the DIP numbers do not line up at a screen's edge
  bool autoHide = !cfgFalse("dockAutoHide");
  bool showDock = !cfgFalse("showDock");
  for (auto& dwp : std::vector<shared_ptr<DockWin>>(docks)) {
    DockWin& dw = *dwp; if (dw.dead) continue;
    bool atEdge = false, inDock = false, nearEdge = false;
    edgeZone(dw, p, atEdge, inDock, nearEdge);
    // in a game the hidden cursor means the mouse is steering (aiming), a visible one means a menu: the Dock only works in menus
    bool captured = false;
    if (gameDisplays_.count(dw.display)) { CURSORINFO ci{sizeof(ci)}; captured = GetCursorInfo(&ci) && !(ci.flags & CURSOR_SHOWING); }
    if (captured && dw.fsPeek) { dw.fsPeek = false; dw.fsDwell = 0; dw.fsLeave = 0; setOneDock(dw, false); }
    if (showDock && fsDisplays.count(dw.display)) {
      if (nearEdge || dw.fsPeek) edgeFast_ = true;
      if (!dw.fsPeek) {
        dw.fsDwell = atEdge && !captured ? dw.fsDwell + 1 : 0;
        if (dw.fsDwell >= 2) {
          dw.fsPeek = true; dw.fsDwell = 0; dw.fsLeave = 0;
          setOneDock(dw, true);
          peekSet(dw, true);
        }
      } else {
        if (inDock || overHit(dw, p) || dw.pv || dw.menuOpen || atEdge) dw.fsLeave = 0;
        else if (++dw.fsLeave >= 5) {
          dw.fsPeek = false; dw.fsLeave = 0;
          setOneDock(dw, false);
        }
      }
    }
    if (!dw.visible || !dw.w->ready()) continue;   // a peek sent before the page has loaded is lost, and parking it then stops the first paint
    if (dw.pv || (dw.peek && *dw.peek)) edgeFast_ = true;
    bool outside = click && !overHit(dw, p);
    if (outside && dw.menuOpen) { dw.menuOpen = false; dw.w->eval(L"window.dispatchEvent(new Event('blur'))"); }
    if (!autoHide) { peekSet(dw, true); if (outside && dw.pv) dw.w->send("pv:dismiss", Json::array()); continue; }
    if (nearEdge) edgeFast_ = true;
    if (outside && dw.pv) dw.w->send("pv:dismiss", Json::array());
    if (atEdge) { dw.leaveTicks = 0; peekSet(dw, true); }
    else if (dw.peek && *dw.peek) {
      if (click && !inDock && !overHit(dw, p)) {
        dw.leaveTicks = 0; peekSet(dw, false); dw.w->send("pv:dismiss", Json::array());
        if (dw.fsPeek) { dw.fsPeek = false; dw.fsLeave = 0; setOneDock(dw, false); }
      } else if (!inDock && !overHit(dw, p) && !dw.pv && !dw.menuOpen) {
        if (++dw.leaveTicks >= 12) { dw.leaveTicks = 0; peekSet(dw, false); } // ~480ms after pointer leaves Dock
      } else {
        dw.leaveTicks = 0;
      }
    } else {
      dw.leaveTicks = 0;
      if (!dw.peek && !dw.pv && !dw.menuOpen) peekSet(dw, false);
    }
  }
}

// ---------------------------------------------------------------- glass backers
bool DockController::backerWanted(const DockWin& dw) const {
  if (g_posAnim) return false;
  if (dw.dead || !dw.w->alive() || !dw.visible || dw.parked || !dw.w->visible()) return false;
  if (dw.shownState && !*dw.shownState) return false;
  if (fsDisplays.count(dw.display) && !dw.fsPeek) return false;
  Json th = app_.cfg.get("uiTheme");
  return th.is_string() && th.get<string>() == "gaussian";
}
void DockController::hideBacker(Backer& b) { if (b.shown) { app_.glass.show(b.id, false); b.shown = false; } }
void DockController::updateBacker(DockWin& dw, const string& kind, const Json& rect) {
  auto it = dw.bk.find(kind);
  if (!rect.is_object() || !backerWanted(dw)) { if (it != dw.bk.end()) hideBacker(it->second); return; }
  Rect wb = dw.w->boundsPx(); double sc = scaleOf(dw);
  double l = Num(Get(rect, "l")), t = Num(Get(rect, "t")), w = Num(Get(rect, "w")), h = Num(Get(rect, "h")), r = Num(Get(rect, "r"));
  double dipW = std::max(8, Lround(w));
  Rect pr{wb.x + Lround(l * sc), wb.y + Lround(t * sc), std::max(Lround(8 * sc), Lround(w * sc)), std::max(Lround(8 * sc), Lround(h * sc))};
  int rad = std::max(0, Lround(r * (pr.w / dipW)));
  if (it == dw.bk.end()) { Backer b; b.id = app_.glass.create(kind); it = dw.bk.emplace(kind, b).first; }
  Backer& b = it->second;
  string sig = std::to_string(pr.x) + "," + std::to_string(pr.y) + "," + std::to_string(pr.w) + "," + std::to_string(pr.h) + "," + std::to_string(rad);
  HWND ref = dw.w->hwnd();
  bool fresh = !b.shown;
  if (b.sig != sig || fresh) { b.sig = sig; app_.glass.place(b.id, pr, rad, ref); }
  if (fresh) { app_.glass.show(b.id, true); b.shown = true; }
}
void DockController::updateGlassRects(DockWin& dw, const Json& gr) {
  dw.gr = gr.is_object() ? gr : Json::object();
  for (const char* k : {"dock", "pv", "bar", "panel"}) updateBacker(dw, k, Get(dw.gr, k));
}
// once a second (and at every state change): theme switched, window hidden / fullscreen, z-order disturbed
void DockController::reconcileGlass() {
  if (ShotToolActive(app_)) return;                              // never raise glass backers above a screenshot overlay
  for (auto& dwp : docks) {
    DockWin& dw = *dwp; if (dw.dead) continue;
    bool any = false; for (const char* k : {"dock", "pv", "bar", "panel"}) if (Get(dw.gr, k).is_object()) any = true;
    if (dw.bk.empty() && !(backerWanted(dw) && any)) continue;
    if (!backerWanted(dw)) { for (auto& kv : dw.bk) hideBacker(kv.second); continue; }
    for (const char* k : {"dock", "pv", "bar", "panel"}) updateBacker(dw, k, Get(dw.gr, k));
    for (auto& kv : dw.bk) if (kv.second.shown) {   // directly under the owner again (it may have been raised / lowered)
      int x, y, w, h, r; if (sscanf_s(kv.second.sig.c_str(), "%d,%d,%d,%d,%d", &x, &y, &w, &h, &r) == 5) app_.glass.place(kv.second.id, Rect{x, y, w, h}, r, dw.w->hwnd());
    }
  }
}

// The full screen player is a topmost window of our own and lands above the dock whenever it is activated: go back over it.
void DockController::stayAboveOwnFullscreen() {
  HWND sw = GetHooks().settingsHwnd ? GetHooks().settingsHwnd() : nullptr;
  if (!sw || !(GetWindowLongW(sw, GWL_EXSTYLE) & WS_EX_TOPMOST)) return;
  bool raised = false;
  for (auto& d : docks) {
    if (d->dead || !d->w || !d->w->alive()) continue;
    HWND h = d->w->hwnd();
    for (HWND p = GetWindow(h, GW_HWNDPREV); p; p = GetWindow(p, GW_HWNDPREV))
      if (p == sw) { SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); raised = true; break; }
  }
  if (raised) reconcileGlass();
}

// ---------------------------------------------------------------- start / handlers
void DockController::start() {
  if (started_) return; started_ = true;
  registerHandlers();
  listenForFlashes();
  static std::once_flag tbOnce; std::call_once(tbOnce, [] { std::thread(TaskbarWatch).detach(); });
  cfgToken_ = app_.cfg.onChange([this](const string& k, const Json& v) { onCfg(k, v); });
  app_.wm.onDisplaysChanged([this] { relayoutSoon(); });
  layout();
  pollRunning(false); every(600, [this] { pollRunning(false); });
  // older builds switched the taskbar sync off on any drag, so new Windows pins stopped showing: switch it back once, keeping the order
  Json migrated = app_.cfg.get("dockSyncMigrated");
  lastPinned_ = Targets(app_.cfg.get("pinned"));
  if (!(migrated.is_boolean() && migrated.get<bool>())) {
    if (cfgFalse("dockFromTaskbar")) { app_.cfg.set("dockOrdered", true); app_.cfg.set("dockFromTaskbar", true); }
    app_.cfg.set("dockSyncMigrated", true);
  }
  syncTaskbarPins(); ensureStoreInfo(); every(5000, [this] { syncTaskbarPins(); });
  every(700, [this] { checkFullscreen(); });
  every(1000, [this] { reconcileGlass(); });
  every(100, [this] { os_.noteForeground(); stayAboveOwnFullscreen(); static HWND last = nullptr; const HWND fg = GetForegroundWindow(); if (fg != last) { last = fg; checkFullscreen();
      for (auto& d : docks) if (!d->dead && gameDisplays_.count(d->display) && gameWnd_[d->display] == fg) { d->fsPeek = false; d->fsDwell = 0; d->fsLeave = 0; setOneDock(*d, false); } } });   // at once on switching back to a game
  every(40, [this] { peekStep(); });
  struct Loop { static void Run(DockController* c) { try { c->edgeStep(); } catch (...) {} c->after(c->edgeFast_ ? 40 : 100, [c] { Run(c); }); } };   // 40 ms near the dock edge / with a card open, 100 ms far
  Loop::Run(this);
  every(3000, [this] {   // safety net: taskbar size / auto-hide changes do not always raise an event
    Display d = app_.wm.targetDisplay();
    string sig = std::to_string(d.id) + "," + std::to_string(d.bounds.x) + "," + std::to_string(d.bounds.y) + "," + std::to_string(d.bounds.w) + "," + std::to_string(d.bounds.h) + "," +
      std::to_string(d.workArea.x) + "," + std::to_string(d.workArea.y) + "," + std::to_string(d.workArea.w) + "," + std::to_string(d.workArea.h) + "," + std::to_string(d.scale);
    if (!layoutSig_.empty() && sig != layoutSig_) relayoutSoon();
    layoutSig_ = sig;
  });
}

static std::vector<std::array<double, 4>> ParseRects(const Json& a) {
  std::vector<std::array<double, 4>> out; Json src = Arg(a, 0);
  if (src.is_string()) {                  // "l,t,r,b;l,t,r,b" (compact form some shims use)
    string s = src.get<string>(); size_t i = 0;
    while (i <= s.size()) { size_t j = s.find(';', i); if (j == string::npos) j = s.size(); double v[4]; if (sscanf_s(s.substr(i, j - i).c_str(), "%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3]) == 4) out.push_back({v[0], v[1], v[2], v[3]}); i = j + 1; }
  } else if (src.is_array()) for (auto& r : src) if (r.is_array() && r.size() >= 4) out.push_back({Num(r[0]), Num(r[1]), Num(r[2]), Num(r[3])});
  return out;
}
static Json ParseGlass(const Json& a) {
  Json src = Arg(a, 0);
  if (src.is_object()) return src;
  Json out = Json::object();
  if (src.is_string()) {                  // "dock=l,t,w,h,r|pv=-|..." (compact form)
    string s = src.get<string>(); size_t i = 0;
    while (i < s.size()) {
      size_t j = s.find('|', i); if (j == string::npos) j = s.size(); string part = s.substr(i, j - i); i = j + 1; size_t eq = part.find('='); if (eq == string::npos) continue;
      double v[5]; if (sscanf_s(part.c_str() + eq + 1, "%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4]) == 5) out[part.substr(0, eq)] = {{"l", v[0]}, {"t", v[1]}, {"w", v[2]}, {"h", v[3]}, {"r", v[4]}};
    }
  }
  return out;
}

void DockController::registerHandlers() {
  auto& b = app_.bridge;
  b.onSend("hit-rects", [this](Window& w, const Json& a) {
    auto d = find(&w); auto rs = ParseRects(a); std::vector<Rect> fw;
    for (auto& r : rs) fw.push_back(Rect{(int)std::lround(r[0]), (int)std::lround(r[1]), (int)std::lround(r[2] - r[0]), (int)std::lround(r[3] - r[1])});
    if (d) d->hit = rs;
    w.setHitRects(fw);
  });
  b.onSend("glass-rects", [this](Window& w, const Json& a) { if (auto d = find(&w)) updateGlassRects(*d, ParseGlass(a)); });
  b.on("running", [this](Window&, const Json&, Reply r) {
    Json pins = Json::object(); Json pinned = app_.cfg.get("pinned");
    if (pinned.is_array()) for (auto& p : pinned) pins[Str(Get(p, "target"))] = pinExe(Str(Get(p, "target")));
    r(Json{{"running", running}, {"pins", pins}, {"tray", g_trayBadges}});
  });
  b.on("icon", [this](Window&, const Json& a, Reply r) { r(iconOf(Str(Arg(a, 0)))); });
  b.onSend("launch", [this](Window&, const Json& a) { launchTarget(Str(Arg(a, 0))); });
  b.onSend("activate", [this](Window&, const Json& a) { auto i = hwndByKey.find(Str(Arg(a, 0))); os_.activate(i == hwndByKey.end() ? std::vector<int64_t>{} : i->second, true); });
  b.on("pin", [this](Window&, const Json& a, Reply r) { Json item = Arg(a, 0); pinItem(Str(Get(item, "name")), Str(Get(item, "target"))); r(true); });
  b.on("unpin", [this](Window&, const Json& a, Reply r) { unpinItem(Str(Arg(a, 0))); r(true); });
  b.onSend("dock:extra", [this](Window&, const Json& a) { string k = Str(Arg(a, 0)); if (k == "dl") os_.openDownloads(); else if (k == "trash") os_.openRecycleBin(); else if (k == "start") ToggleStartPanel(); else if (k.rfind("pos-done:", 0) == 0) finishPosAnim(atoi(k.c_str() + 9)); });
  b.onSend("dock:menu", [this](Window& w, const Json& a) { dockMenu(find(&w).get(), Arg(a, 0), Arg(a, 1)); });
  b.onSend("dock:menu:do", [this](Window&, const Json& a) {
    int i = (int)Num(Arg(a, 0), -1); std::function<void()> f; if (i >= 0 && i < (int)menuClicks_.size()) f = menuClicks_[i];
    menuClicks_.clear(); if (f) try { f(); } catch (...) {}
  });
  // preview card
  b.on("pv:windows", [this](Window& w, const Json& a, Reply r) {
    string key = Str(Arg(a, 0)); Json f = Arg(a, 1); bool force = f.is_boolean() && f.get<bool>();
    if (cfgFalse("dockPreview") && !force) { r(Json::array()); return; }   // a click on an icon with several windows asks for the card explicitly (force)
    auto i = winsByKey.find(key); std::vector<WinInfo> wins = i == winsByKey.end() ? std::vector<WinInfo>{} : i->second;
    if (!wins.empty()) refreshThumbs(find(&w), key);
    Json l = Json::array(); for (auto& x : wins) { auto c = thumbCache.find(x.h); l.push_back({{"id", x.h}, {"title", x.title}, {"thumb", c == thumbCache.end() ? Json(nullptr) : Json(c->second)}}); }
    r(l);
  });
  b.onSend("pv:activate", [this](Window&, const Json& a) { int64_t id = (int64_t)Num(Arg(a, 0)); if (knownHwnd(id)) os_.activate({id}, false); });
  b.onSend("pv:close", [this](Window&, const Json& a) { int64_t id = (int64_t)Num(Arg(a, 0)); if (knownHwnd(id)) { os_.closeWindows({id}); after(600, [this] { pollRunning(true); }); } });
  b.onSend("pv:state", [this](Window& w, const Json& a) {
    Json o = Arg(a, 0); bool on = o.is_boolean() ? o.get<bool>() : false; auto dw = find(&w);
    if (dw) {
      if (dw->pv && !on) { dw->pvGrace = true; cancel(dw->graceTimer); std::weak_ptr<DockWin> wk = dw; dw->graceTimer = after(600, [wk] { if (auto s = wk.lock()) s->pvGrace = false; }); }
      dw->pv = on; w.flags.pv = on; if (!on && now() - g_menuOpenAt > 250) dw->menuOpen = false;
    }
    if (!on) { if (pvCards && pvCards->dw == dw) pvCards.reset(); peekEnd("card closed"); releaseThumbs(); }
  });
  b.onSend("pv:cards", [this](Window& w, const Json& a) {
    auto dw = find(&w); if (!dw) return;
    Json cards = Arg(a, 0), box = Arg(a, 1); Rect wb = w.boundsPx(); double sc = scaleOf(*dw);
    if (cards.is_array() && !cards.empty()) {
      PvCards pc; pc.dw = dw; pc.scale = sc;
      if (box.is_object()) { pc.hasBox = true; pc.bl = wb.x + Num(Get(box, "l")) * sc; pc.bt = wb.y + Num(Get(box, "t")) * sc; pc.br = wb.x + Num(Get(box, "r")) * sc; pc.bb = wb.y + Num(Get(box, "b")) * sc; }
      for (auto& c : cards) pc.list.push_back({(int64_t)Num(Get(c, "id")), wb.x + Num(Get(c, "l")) * sc, wb.y + Num(Get(c, "t")) * sc, wb.x + Num(Get(c, "r")) * sc, wb.y + Num(Get(c, "b")) * sc});
      pvCards = std::move(pc);
    } else { pvCards.reset(); peekEnd("no cards"); }
  });
  b.on("pv:inside", [this](Window&, const Json&, Reply r) {   // the page's hover events are unreliable around the card (click-through switching, DWM peek), so it asks before closing it
    if (livePeek) { r(true); return; }
    if (!pvCards || !pvCards->hasBox) { r(false); return; }
    POINT p = os_.cursor(); double m = Lround(4 * pvCards->scale);
    r(p.x >= pvCards->bl - m && p.x <= pvCards->br + m && p.y >= pvCards->bt - m && p.y <= pvCards->bb + m);
  });
}

// ---------------------------------------------------------------- registration
DockController* g_ctl = nullptr;
Hooks& hooks() { static Hooks h; return h; }
std::vector<std::pair<int64_t, std::string>> WindowTitles() {
  std::vector<std::pair<int64_t, std::string>> o; if (!g_ctl) return o;
  for (auto& kv : g_ctl->winsByKey) for (auto& w : kv.second) o.push_back({w.h, w.title});
  return o;
}
}
namespace dgn {
void RegisterDock(App& app) {
  static std::unique_ptr<dock::DockOs> os = dock::MakeWindowsDockOs();
  static dock::DockController ctl(app, *os, [] { return (int64_t)GetTickCount64(); });
  dock::g_ctl = &ctl;
  GetHooks().pollRunning = [](bool force) { if (dock::g_ctl) dock::g_ctl->pollRunning(force); };
  GetHooks().syncTaskbarPins = [] { if (dock::g_ctl) dock::g_ctl->syncTaskbarPins(); };
  ctl.start();
  app.wm.onTick(15, [] { ctl.tick(); });
}
}
