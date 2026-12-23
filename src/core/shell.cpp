#include "shell.h"
#include <algorithm>
#include <cmath>
#include "geometry.h"
#include "cfg_api.h"

namespace dgn {
void WmStartHitPoll(WindowManager& wm);
static Shell* g_shell = nullptr;
Shell* TheShell() { return g_shell; }
void SetTheShell(Shell* s) { g_shell = s; }
Hooks& GetHooks() { static Hooks h; return h; }
std::vector<RegEntry>& Registry() { static std::vector<RegEntry> r; return r; }
static void RecreateEnvironmentForRebuild(std::function<void(bool)> done) { ShutdownEnvironment(); CreateEnvironment(S().dataDir + L"\\WebView2", std::move(done)); }

using namespace geo;
Shell::Shell(App& app) : a_(app) {}
Display Shell::target() const { return a_.wm.targetDisplay(); }
const Display* Shell::displayById(const std::vector<Display>& v, int64_t id) const { for (auto& d : v) if (d.id == id) return &d; return nullptr; }
Window* Shell::dockOn(int64_t id) { auto it = docks_.find(id); return it == docks_.end() ? nullptr : it->second; }
Window* Shell::barOn(int64_t id) { auto it = bars_.find(id); return it == bars_.end() ? nullptr : it->second; }
std::vector<Window*> Shell::allDocks() const { std::vector<Window*> v; for (auto& e : docks_) if (e.second && e.second->alive()) v.push_back(e.second); return v; }
std::vector<Window*> Shell::allBars() const { std::vector<Window*> v; for (auto& e : bars_) if (e.second && e.second->alive()) v.push_back(e.second); return v; }
void Shell::mbSend(const std::string& ch, const Json& v) { for (Window* w : allBars()) if (w->ready()) w->send(ch, v); }

// ------------------------------------------------------------------ windows
Window* Shell::make(const std::string& kind, const Display& d, const Rect& r, const std::string& page, const WindowOpts& o) {
  Window* w = a_.wm.create(kind, d.id, r, page, o); if (!w) return nullptr;
  w->setOnReady([this, w] {                          // the page is up: replay the last show / hide animation it missed
    auto it = overlayState_.find(w); if (it != overlayState_.end() && !it->second.empty()) w->send("overlay", it->second);
  });
  return w;
}
void Shell::placeNow(Window* w, const Rect& r, const Display& d) { w->setDisplayId(d.id); w->setBoundsPx(r); }
Rect Shell::barRect(const Display& d, Window* w) const { return BarRect(d, w && w->flags.tall, w ? w->flags.tallH : 0); }

void Shell::buildAlwaysOn() {
  if (!Registry().empty()) return;   // integrated build: steps 2-4 own their own windows
  Display d = target(); bool mb = a_.cfg.getBool("showMenubar", true);
  WindowOpts wo; wo.topmost = false; wo.clickThrough = false; wo.focusable = true;
  widgets_ = make("widgets", d, WidgetsRect(d, mb, a_.cfg.getStr("widgetsSide", "right"), 0), "widgets.html", wo);
  if (widgets_) { widgets_->setLevel(WinLevel::Bottom); widgets_->setOnFocus([this](bool on) { if (!on) widgetsToBottom(); }); }
  WindowOpts oo;   // topmost, click-through
  syncDocks(a_.wm.displays(), d);
  island_ = make("island", d, IslandRect(d, mb), "island.html", oo);
  syncBars(a_.wm.displays(), d);
}
void Shell::destroyAlwaysOn() {
  std::vector<Window*> all; for (auto* w : allDocks()) all.push_back(w); for (auto* w : allBars()) all.push_back(w);
  if (island_) all.push_back(island_); if (widgets_) all.push_back(widgets_);
  for (Window* w : all) {
    if (!w || !w->alive()) continue;
    dropBackers(w);
    if (w->kind() == "menubar") { try { a_.plat.releaseBar(w->hwnd()); } catch (...) {} }
    auto t = hideTimer_.find(w); if (t != hideTimer_.end()) { a_.wm.cancelTick(t->second); hideTimer_.erase(t); }
    a_.wm.destroy(w);
  }
  docks_.clear(); bars_.clear(); island_ = widgets_ = nullptr; shownState_.clear(); overlayState_.clear(); gr_.clear(); bk_.clear();
}

void Shell::syncDocks(const std::vector<Display>& ds, const Display& tgt) {
  bool all = a_.cfg.getBool("dockAll", true);
  for (auto it = docks_.begin(); it != docks_.end();) {
    bool want = it->first == tgt.id || (all && displayById(ds, it->first));
    if (!want || !it->second->alive()) { Window* w = it->second; dropBackers(w); shownState_.erase(w); a_.wm.destroy(w); it = docks_.erase(it); } else ++it;
  }
  for (auto& d : ds) {
    if (!(d.id == tgt.id || all)) continue;
    Window* w = dockOn(d.id); Rect r = DockRect(d);
    if (!w) { WindowOpts o; w = make("dock", d, r, "dock.html", o); if (!w) continue; docks_[d.id] = w; }
    else placeNow(w, r, d);
    int64_t id = d.id; Display dd = d;
    a_.wm.after(250, [this, id, dd] { if (Window* x = dockOn(id)) placeNow(x, DockRect(dd), dd); });   // a window moved across displays of a different scale needs its bounds set again
  }
}
void Shell::syncBars(const std::vector<Display>& ds, const Display&) {
  for (auto it = bars_.begin(); it != bars_.end();) {
    if (!displayById(ds, it->first) || !it->second->alive()) { Window* w = it->second; dropBackers(w); a_.plat.releaseBar(w->hwnd()); a_.wm.destroy(w); it = bars_.erase(it); } else ++it;
  }
  for (auto& d : ds) {
    Window* w = barOn(d.id);
    if (!w) { WindowOpts o; w = make("menubar", d, barRect(d, nullptr), "menubar.html", o); if (!w) continue; bars_[d.id] = w; }
    else placeNow(w, barRect(d, w), d);
    int64_t id = d.id; Display dd = d;
    a_.wm.after(250, [this, id, dd] { if (Window* x = barOn(id)) placeNow(x, barRect(dd, x), dd); });
  }
}

void Shell::layout() {
  if (!Registry().empty()) return;   // integrated build: steps 2-4 manage their own layout
  Timed t("layout");
  auto ds = a_.wm.displays(); if (ds.empty()) return; Display d = target(); bool mb = a_.cfg.getBool("showMenubar", true);
  if (widgets_ && widgets_->alive()) placeNow(widgets_, WidgetsRect(d, mb, a_.cfg.getStr("widgetsSide", "right"), widgets_->flags.contentH), d);
  syncDocks(ds, d); syncBars(ds, d); reserveBar();
  if (island_ && island_->alive()) placeNow(island_, IslandRect(d, mb), d);
  if (widgets_) { widgetsToBottom(); if (GetHooks().syncWidgetBackers) GetHooks().syncWidgetBackers(); }
  for (Window* w : allDocks()) updateBackers(w);
  for (Window* w : allBars()) updateBackers(w);
}
void Shell::relayoutSoon() { if (layoutTimer_) a_.wm.cancelTick(layoutTimer_); layoutTimer_ = a_.wm.after(400, [this] { layoutTimer_ = 0; layout(); }); }

void Shell::widgetsToBottom() {
  if (!widgets_ || !widgets_->alive()) return;
  a_.plat.sendToBottom(widgets_->hwnd());
  auto it = bk_.find(widgets_); if (it != bk_.end()) for (auto& e : it->second) if (e.second.shown) a_.glass.below(e.second.id, widgets_->hwnd());
}

// Tell Windows the strip is taken, so maximised windows start below the bar.
void Shell::reserveFor(Window* w, const Display& d) {
  if (!w || !w->alive()) return;
  bool on = a_.cfg.getBool("showMenubar", true) && !a_.cfg.getBool("menubarHideMax", true);
  if (on) a_.plat.reserveTop(w->hwnd(), Rect{d.bounds.x, d.bounds.y, d.bounds.w, 0}, px(MB_H, d.scale)); else a_.plat.releaseBar(w->hwnd());
}
void Shell::reserveBar(bool peek) {
  Display d = target(); Window* w = barOn(d.id); if (!w || !w->alive()) return;
  if (a_.cfg.getBool("showMenubar", true) && (!a_.cfg.getBool("menubarHideMax", true) || peek)) a_.plat.reserveTop(w->hwnd(), Rect{d.bounds.x, d.bounds.y, d.bounds.w, 0}, px(MB_H, d.scale));
  else a_.plat.releaseBar(w->hwnd());
}

// ------------------------------------------------------------------ visibility
void Shell::setOneDock(Window* w, bool on) {
  auto it = shownState_.find(w); if (it != shownState_.end() && it->second == on) return;
  shownState_[w] = on;
  if (auto t = hideTimer_.find(w); t != hideTimer_.end()) { a_.wm.cancelTick(t->second); hideTimer_.erase(t); }
  if (on) { w->show(true); a_.plat.keepThroughPeek(w->hwnd()); overlayState_[w] = "in"; w->send("overlay", "in"); a_.wm.after(0, [this] { syncHidden("show"); }); updateBackers(w); }
  else {
    overlayState_[w] = "out"; w->send("overlay", "out");
    hideTimer_[w] = a_.wm.after(450, [this, w] { hideTimer_.erase(w); auto s = shownState_.find(w); if (s != shownState_.end() && !s->second && w->alive()) { w->hide(); updateBackers(w); } });
  }
}
void Shell::setDock(bool on) {
  for (Window* w : allDocks()) setOneDock(w, on && !fsDisplays.count(w->displayId()));
  for (Window* w : allBars()) if (w->displayId() != target().id) barShown(w);
}
void Shell::barShown(Window* w) {
  bool on = a_.cfg.getBool("showMenubar", true) && !fsDisplays.count(w->displayId());
  if (on && !w->visible()) { w->show(true); a_.plat.keepThroughPeek(w->hwnd()); a_.wm.after(0, [this] { syncHidden("show"); }); }
  else if (!on && w->visible()) w->hide();
  updateBackers(w);
}
void Shell::applyVisibility() {
  Timed t("applyVisibility"); auto ds = a_.wm.displays(); Display tg = target();
  auto set = [&](Window* w, bool on) {
    if (!w || !w->alive()) return;
    if (on) { w->show(true); a_.plat.keepThroughPeek(w->hwnd()); a_.wm.after(0, [this] { syncHidden("show"); }); } else w->hide();
    updateBackers(w);
  };
  Window* pb = barOn(tg.id); set(pb, a_.cfg.getBool("showMenubar", true));
  for (Window* w : allBars()) if (w != pb) { barShown(w); if (auto* d = displayById(ds, w->displayId())) reserveFor(w, *d); }
  mbPeeked = false; reserveBar(false); mbSend("mbtuck", fsHidden || maxHidden);
  set(widgets_, a_.cfg.getBool("showWidgets", true)); if (widgets_ && widgets_->visible()) widgetsToBottom();
  setDock(a_.cfg.getBool("showDock", true));
  set(island_, a_.cfg.getBool("showIsland", true) && !fsHidden);
}

bool Shell::shotToolNow() {
  Platform::Fg f; if (a_.plat.foregroundInfo(f) && IsShotToolExe(f.exe)) return true;
  for (auto& z : a_.plat.zWindows()) if (!z.exe.empty() && IsShotToolExe(z.exe)) return true;
  return false;
}
// While an app is fullscreen on our display, the Dock and island step aside; a maximised window tucks the menu bar away.
void Shell::checkFullscreen() {
  Timed t("checkFullscreen"); if (quitting) return;
  if (Window* lp = a_.wm.get("launchpad"); lp && lp->visible()) return;                       // our own fullscreen overlay
  if (GetHooks().launchpadVisible && GetHooks().launchpadVisible()) return;
  for (Window* w : allDocks()) if (w->flags.pv) return;                                      // the preview card is open: everything stays until it is used or left
  { Platform::Fg f; if (a_.plat.foregroundInfo(f) && IsShotToolExe(f.exe)) return; }          // a screenshot tool's frozen-screen overlay is not a fullscreen app
  auto ds = a_.wm.displays(); Display tg = target(); std::optional<int64_t> fsId;
  for (auto& d : ds) if (a_.plat.fullscreenOn(d.id)) { fsId = d.id; break; }
  bool full = fsId.has_value(), maxd = false;
  bool hideMax = a_.cfg.getBool("menubarHideMax", true) && a_.cfg.getBool("showMenubar", true);
  if (hideMax) { try { maxd = a_.plat.maximisedFrontOn(tg.id); } catch (...) {} }
  for (Window* w : allBars()) {                                                              // the same for the menu bars of the other displays, each by the windows on its own display
    if (w->displayId() == tg.id) continue; bool m = false;
    if (hideMax) { try { m = a_.plat.maximisedFrontOn(w->displayId()); } catch (...) {} }
    if (w->flags.max != m) { w->flags.max = m; w->flags.peekd = false; if (w->ready()) w->send("mbtuck", m); }
  }
  bool maxChanged = maxd != maxHidden; maxHidden = maxd;
  std::set<int64_t> now; if (full) now.insert(*fsId);
  if (!maxChanged && now == fsDisplays) return;
  fsDisplays = now; fsHidden = full && *fsId == tg.id;
  Log::d("fullscreen displays=%d fsHidden=%d maxHidden=%d", (int)fsDisplays.size(), (int)fsHidden, (int)maxHidden);
  applyVisibility();
}

// ------------------------------------------------------------------ capture exclusion
void Shell::syncHidden(const char* why) {
  bool hid = a_.cfg.getBool("hideFromCapture", false); if (!hid && std::string(why) != "setting") return;
  uint32_t want = hid ? 0x11 : 0;
  for (Window* w : a_.wm.allWindows()) {
    if (!w->alive() || !w->visible()) continue;
    if (a_.plat.captureAffinity(w->hwnd()) == want) continue;
    a_.plat.excludeFromCapture(w->hwnd(), hid); affCount++; Log::d("affinity 0x%x on %s (%s) total=%d", want, w->kind().c_str(), why, affCount);
  }
  for (auto& o : bk_) for (auto& e : o.second) if (e.second.shown && (uint32_t)e.second.aff != want) { a_.glass.setCapture(e.second.id, hid); e.second.aff = (int)want; affCount++; }
}

// ------------------------------------------------------------------ live blur backers
bool Shell::backerWanted(Window* w) {
  std::string th = a_.cfg.getStr("uiTheme");
  if (quitting || (th != "glass" && th != "glass-white" && th != "gaussian") || !w || !w->alive() || !w->visible()) return false;
  auto s = shownState_.find(w); if (s != shownState_.end() && !s->second) return false;
  return !fsDisplays.count(w->displayId());
}
void Shell::hideBacker(Bk& b) { if (b.shown) { a_.glass.show(b.id, false); b.shown = false; } }
void Shell::dropBackers(Window* w) { auto it = bk_.find(w); if (it == bk_.end()) return; for (auto& e : it->second) a_.glass.destroy(e.second.id); bk_.erase(it); }
void Shell::updateBacker(Window* w, const std::string& kind, const Json* rect) {
  auto& m = bk_[w]; auto it = m.find(kind);
  if (!rect || rect->is_null() || !backerWanted(w)) { if (it != m.end()) hideBacker(it->second); return; }
  double l = rect->value("l", 0.0), t = rect->value("t", 0.0), rw = rect->value("w", 0.0), rh = rect->value("h", 0.0), rr = rect->value("r", 0.0);
  Rect wb = w->boundsPx(); double s = w->scale();
  Rect pr{wb.x + (int)std::lround(l * s), wb.y + (int)std::lround(t * s), std::max(8, (int)std::lround(rw * s)), std::max(8, (int)std::lround(rh * s))};
  double rad = std::max(0.0, std::round(rr * s));
  if (it == m.end()) { Bk nb; nb.id = a_.glass.create(kind); it = m.emplace(kind, nb).first; }
  Bk& b = it->second; HWND ref = w->hwnd();
  std::string sig = std::to_string(pr.x) + "," + std::to_string(pr.y) + "," + std::to_string(pr.w) + "," + std::to_string(pr.h) + "," + std::to_string((int)rad);
  if (b.sig != sig || !b.shown) { b.sig = sig; a_.glass.place(b.id, pr, rad, ref); }
  if (!b.shown) { a_.glass.show(b.id, true); b.shown = true; a_.glass.below(b.id, ref); a_.wm.after(0, [this] { syncHidden("backer"); }); }
}
void Shell::updateBackers(Window* w) {
  if (w->kind() == "widgets") return;                                   // step 4: the widgets report a list of cards (hook syncWidgetBackers)
  auto g = gr_.find(w);
  static const char* kinds[] = {"dock", "pv", "bar", "panel"};
  for (const char* k : kinds) {
    const Json* r = nullptr; if (g != gr_.end() && g->second.contains(k) && g->second[k].is_object()) r = &g->second[k];
    if (!r) { auto b = bk_.find(w); if (b == bk_.end() || !b->second.count(k)) continue; }
    updateBacker(w, k, r);
  }
}
// reconcile once a second: theme switched, window hidden / fullscreen, a window destroyed, z-order disturbed
void Shell::reconcileBackers() {
  std::vector<Window*> owners = allDocks(); for (Window* w : allBars()) owners.push_back(w);
  for (Window* w : owners) {
    if (!bk_.count(w) && !(gr_.count(w) && backerWanted(w))) continue;
    updateBackers(w);
    for (auto& e : bk_[w]) if (e.second.shown) a_.glass.below(e.second.id, w->hwnd());
  }
  if (widgets_ && widgets_->alive() && bk_.count(widgets_)) widgetsToBottom();
}

// ------------------------------------------------------------------ config side effects (setCfg of main.js)
void Shell::onCfg(const std::string& k, const Json& v) {
  a_.bridge.broadcastArgs("cfg:changed", {k, v});
  auto& h = GetHooks(); auto starts = [&](const char* p) { return k.rfind(p, 0) == 0; };
  if (starts("taskbar")) { if (h.applyTaskbarMode) h.applyTaskbarMode(a_.cfg.getStr("taskbar", "off"), a_.cfg.getStr("taskbarColor", "#202020"), a_.cfg.getInt("taskbarAlpha", 60)); else note["taskbarMode"] = a_.cfg.getStr("taskbar"); }
  else if (k == "hideTaskbar") applyTaskbarVisibility();
  else if (k == "showMenubar") { applyVisibility(); layout(); }
  else if (k == "showDock") { applyVisibility(); applyTaskbarVisibility(); }
  else if (starts("show")) applyVisibility();
  else if (k == "widgetsSide" || k == "display" || k == "dockAll") layout();
  else if (k == "dockRunning") { if (h.pollRunning) h.pollRunning(true); }
  else if (k == "dockPreview") { if (v.is_boolean() && !v.get<bool>()) for (Window* w : allDocks()) w->send("pv:dismiss", Json(nullptr)); }
  else if (k == "dockAutoHide") { for (Window* w : allDocks()) w->flags.peek = -1; }
  else if (k == "dockFromTaskbar") { if (h.syncTaskbarPins) h.syncTaskbarPins(); }
  else if (k == "hideFromCapture") syncHidden("setting");
  else if (k == "menubarHideMax") { maxHidden = false; reserveBar(); checkFullscreen(); applyVisibility(); }
  if (k == "uiTheme" || k == "showWidgets") a_.wm.after(60, [this] { try { if (GetHooks().refreshWidgetsMode) GetHooks().refreshWidgetsMode("cfg"); if (GetHooks().syncWidgetBackers) GetHooks().syncWidgetBackers(); } catch (...) {} });
  if (k == "uiTheme") { for (Window* w : allDocks()) updateBackers(w); for (Window* w : allBars()) updateBackers(w); }
  if (starts("show") || starts("taskbar") || k == "hideTaskbar") if (rebuildTray) rebuildTray();
}

// ------------------------------------------------------------------ taskbar (the Dock replaces it)
void Shell::applyTaskbarVisibility() {
  if (tbHideTimer_) { a_.wm.cancelTick(tbHideTimer_); tbHideTimer_ = 0; }
  Json tp = a_.cfg.get("tbPrev"); bool have = tp.is_number();
  if (a_.cfg.getBool("hideTaskbar", true) && a_.cfg.getBool("showDock", true)) {   // no Dock -> give the Windows taskbar back
    int prev = a_.plat.hideTaskbar(have ? tp.get<int>() : 0, have);
    if (!have) { a_.cfg.setQuiet("tbPrev", prev); tp = prev; }
    if (!S().selftest && !tbDogRunning_) { SpawnTaskbarWatchdog(GetCurrentProcessId(), tp.get<int>()); tbDogRunning_ = true; }
    tbHideTimer_ = a_.wm.onTick(2000, [this] {
      Timed t("hideTaskbar");
      Json cur = a_.cfg.get("tbPrev");
      if (cur.is_number() && a_.plat.taskbarVisible()) a_.plat.hideTaskbar(cur.get<int>(), true);
    });   // explorer may bring it back
  } else if (have) {                                                       // also recovers a taskbar left hidden by a crash
    a_.plat.restoreTaskbar(tp.get<int>(), true); a_.cfg.setQuiet("tbPrev", nullptr);
  }
  relayoutSoon();
}
void Shell::restoreTaskbarOnQuit() {
  if (tbHideTimer_) { a_.wm.cancelTick(tbHideTimer_); tbHideTimer_ = 0; }
  Json tp = a_.cfg.get("tbPrev"); if (tp.is_number()) { try { a_.plat.restoreTaskbar(tp.get<int>(), true); } catch (...) {} a_.cfg.setQuiet("tbPrev", nullptr); }
  else { try { if (!a_.plat.taskbarVisible()) a_.plat.restoreTaskbar(0, false); } catch (...) {} }   // no saved state: still never leave the bar hidden
}
// Update hand-over: synchronous, before the new build is started. Stops the 2 s re-hide and gives the taskbar back (saved state, else just un-hide).
bool Shell::prepareHandover() {
  restoreTaskbarOnQuit();
  bool vis = true; try { vis = a_.plat.taskbarVisible(); } catch (...) {}
  return vis;
}

// ------------------------------------------------------------------ crash recovery
void Shell::onProcessFailed(Window& w, int kind) {
  bool fatal = kind == 0 || kind == 1 || kind == 6;      // browser / renderer / GPU process exited
  std::string why = "kind=" + std::to_string(kind);
  if (!fatal) { Log::d("webview process failed (%s) in %s - not fatal", why.c_str(), w.kind().c_str()); return; }
  crash.quitting = quitting;
  auto act = crash.onFailure((long long)GetTickCount64());
  if (act == CrashPolicy::Ignore) { Log::d("renderer gone (%s) %s - ignored", w.kind().c_str(), why.c_str()); return; }
  Log::d("renderer gone (%s) %s", w.kind().c_str(), why.c_str());
  destroyAlwaysOn();
  if (!Registry().empty()) {
    // Integrated build: buildAlwaysOn() is a no-op because modules own their own windows.
    // Give the taskbar back immediately so it is never left hidden; relaunch once if allowed.
    restoreTaskbarOnQuit();
    if (act == CrashPolicy::GiveUp) {
      Log::d("shared renderer crashed again within 60 s: taskbar restored, quitting");
      note["crash"] = "gaveup";
      quit();
      return;
    }
    Log::d("shared renderer crashed in integrated build: taskbar restored, relaunching");
    note["crash"] = "relaunching";
    a_.wm.after(500, [this] {
      wchar_t exe[MAX_PATH]{};
      if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
        ShellExecuteW(nullptr, nullptr, exe, nullptr, nullptr, SW_SHOWNORMAL);
      }
      quit();
    });
    return;
  }
  if (act == CrashPolicy::GiveUp) { Log::d("shared renderer crashed again within 60 s: not rebuilding"); note["crash"] = "gaveup"; return; }
  rebuilding_ = true; note["crash"] = "rebuilding";
  a_.wm.after(1000, [this, kind] {
    auto finish = [this] { buildAlwaysOn(); applyVisibility(); layout(); Log::d("shared renderer rebuilt"); crash.rebuilding = false; rebuilding_ = false; rebuilds++; note["crash"] = "rebuilt"; };
    if (kind == 0 || !EnvReady()) RecreateEnvironmentForRebuild([finish](bool ok) { if (ok) finish(); else Log::d("rebuild failed: no environment"); });
    else finish();
  });
}

// ------------------------------------------------------------------ tray
std::vector<TrayItem> Shell::trayModel() const {
  auto chk = [&](const char* id, const char* label, bool on) { TrayItem t; t.type = TrayItem::Check; t.id = id; t.label = label; t.checked = on; return t; };
  auto item = [](const char* id, const char* label) { TrayItem t; t.id = id; t.label = label; return t; };
  auto sep = [] { TrayItem t; t.type = TrayItem::Sep; return t; };
  std::vector<TrayItem> m;
  m.push_back(item("settings", u8"設定…"));
  m.push_back(sep());
  m.push_back(chk("toggle:showWidgets", u8"桌面小工具", a_.cfg.getBool("showWidgets", true)));
  m.push_back(chk("toggle:showDock", "Dock", a_.cfg.getBool("showDock", true)));
  m.push_back(chk("toggle:showIsland", u8"靈動島", a_.cfg.getBool("showIsland", true)));
  m.push_back(sep());
  TrayItem sub; sub.type = TrayItem::Sub; sub.label = u8"工作列效果";
  struct M { const char* v; const char* l; };
  const M modes[] = {{"off", u8"關閉"}, {"clear", u8"全透明"}, {"blur", u8"模糊"}, {"acrylic", u8"壓克力"}, {"opaque", u8"深色不透明"}};
  for (auto& x : modes) { TrayItem r; r.type = TrayItem::Radio; r.id = std::string("taskbar:") + x.v; r.label = x.l; r.checked = a_.cfg.getStr("taskbar", "off") == x.v; sub.sub.push_back(r); }
  m.push_back(sub);
  bool as = GetHooks().autostartGet ? GetHooks().autostartGet() : DefaultAutostartGet();
  m.push_back(chk("autostart", u8"開機自動啟動", as));
  m.push_back(chk("toggle:hideTaskbar", u8"隱藏 Windows 工作列", a_.cfg.getBool("hideTaskbar", true)));
  m.push_back(sep());
  m.push_back(item("quit", u8"離開"));
  return m;
}
void Shell::onTrayCommand(const std::string& id) {
  auto& h = GetHooks();
  if (id == "settings") { if (h.openSettings) h.openSettings(); else { note["settings"] = "open requested"; Log::d("settings requested (no settings window registered yet)"); } }
  else if (id.rfind("toggle:", 0) == 0) { std::string k = id.substr(7); a_.cfg.set(k, !a_.cfg.getBool(k, true)); if (k.rfind("show", 0) == 0) applyVisibility(); }
  else if (id.rfind("taskbar:", 0) == 0) { a_.cfg.set("taskbar", id.substr(8)); }
  else if (id == "autostart") { bool cur = h.autostartGet ? h.autostartGet() : DefaultAutostartGet(); if (h.autostartSet) h.autostartSet(!cur); else DefaultAutostartSet(!cur); if (rebuildTray) rebuildTray(); }
  else if (id == "quit") { if (h.quit) h.quit(); else quit(); }
}

// ------------------------------------------------------------------ channels owned by the core
void Shell::registerChannels() {
  Bridge& br = a_.bridge;
  br.onSend("hit-rects", [](Window& w, const Json& a) {
    std::vector<Rect> v; Json rs = a.size() ? a[0] : Json();
    if (rs.is_array()) for (auto& r : rs) if (r.is_array() && r.size() == 4) v.push_back(Rect{(int)r[0].get<double>(), (int)r[1].get<double>(), (int)(r[2].get<double>() - r[0].get<double>()), (int)(r[3].get<double>() - r[1].get<double>())});
    if (w.kind() == "widgets" && v.size() != w.hitRects().size()) {
      Rect b = w.boundsPx();
      Log::d("[widgets] hit-rects n=%zu b=(%d,%d,%d,%d) s=%.2f first=(%d,%d,%d,%d)",
             v.size(), b.x, b.y, b.w, b.h, w.scale(),
             v.empty() ? 0 : v[0].x, v.empty() ? 0 : v[0].y, v.empty() ? 0 : v[0].w, v.empty() ? 0 : v[0].h);
    }
    w.setHitRects(v); });
  br.onSend("ignore-mouse", [](Window&, const Json&) {});           // legacy: hit testing is done by the poll
  br.onSend("dbg:log", [](Window& w, const Json& a) { Log::d("[%s] page: %s", w.kind().c_str(), a.size() && a[0].is_string() ? a[0].get<std::string>().c_str() : a.dump().c_str()); });
  br.on("cfg:all", [this](Window&, const Json&, Reply r) { r(a_.cfg.all()); });
  br.on("cfg:get", [this](Window&, const Json& a, Reply r) { r(a.size() && a[0].is_string() ? a_.cfg.get(a[0].get<std::string>()) : Json(nullptr)); });
  br.on("cfg:set", [this](Window&, const Json& a, Reply r) { if (a.size() >= 2 && a[0].is_string()) a_.cfg.set(a[0].get<std::string>(), a[1]); r(true); });
  br.onSend("settings:open", [this](Window&, const Json&) { onTrayCommand("settings"); });
  br.onSend("glass-rects", [this](Window& w, const Json& a) {
    if (!Registry().empty()) return;   // integrated build: dock/menubar/widgets handle their own glass-rects
    gr_[&w] = a.size() && a[0].is_object() ? a[0] : Json::object();
    if (w.kind() == "widgets") { if (GetHooks().syncWidgetBackers) GetHooks().syncWidgetBackers(); return; }
    updateBackers(&w); });
  br.onSend("mb:expand", [this](Window& w, const Json& a) {
    if (!Registry().empty()) return;
    Json v = a.size() ? a[0] : Json(); Display d = target(); for (auto& x : a_.wm.displays()) if (x.id == w.displayId()) d = x;
    int h = v.is_number() ? (int)std::lround(v.get<double>()) : (v.is_boolean() && v.get<bool>() ? 680 : 0);
    w.flags.tall = h > MB_WIN; w.flags.tallH = std::max(MB_WIN, std::min((int)(d.bounds.h / d.scale), h));
    w.setBoundsPx(barRect(d, &w));
    int64_t id = w.displayId(); if (id != target().id) a_.wm.after(150, [this, id, d] { if (Window* x = barOn(id)) x->setBoundsPx(barRect(d, x)); }); });
  br.onSend("wd:size", [this](Window& w, const Json& a) {
    if (!Registry().empty()) return;
    int n = a.size() && a[0].is_number() ? (int)std::lround(a[0].get<double>()) : 0;
    if (&w != widgets_ || n <= 0 || w.flags.contentH == n) return; w.flags.contentH = n;
    w.setBoundsPx(WidgetsRect(target(), a_.cfg.getBool("showMenubar", true), a_.cfg.getStr("widgetsSide", "right"), n)); });
  br.on("displays", [this](Window&, const Json&, Reply r) {
    Json out = Json::array(); auto ds = a_.wm.displays(); int i = 0; int64_t prim = a_.wm.primaryDisplay().id;
    for (auto& d : ds) { ++i; out.push_back(Json{{"id", d.id}, {"label", std::string(u8"螢幕 ") + std::to_string(i) + u8"（" + std::to_string(d.bounds.w) + u8"×" + std::to_string(d.bounds.h) + u8"）" + (d.id == prim ? u8" · 主要" : "")}}); }
    r(out); });
  // placeholder answers until the step that owns the channel registers the real handler
  br.stub("running", Json{{"running", Json::array()}, {"pins", Json::object()}}); br.stub("icon", nullptr); br.stub("apps", Json::array());
  br.stub("sessions:get", Json::array()); br.stub("pv:windows", Json::array()); br.stub("startup:list", Json::array()); br.stub("out:list", Json::array());
  br.stub("vol:get", Json{{"v", 0.5}, {"m", false}}); br.stub("pv:inside", false); br.stub("fg:get", nullptr); br.stub("media:last", Json{{"none", true}});
  br.stub("priv:get", Json{{"mic", false}, {"cam", false}, {"scr", false}}); br.stub("priv:apps", Json::array()); br.stub("wall:get", nullptr); br.stub("bright:get", nullptr);
  br.stub("net:info", Json{{"ssid", nullptr}, {"signal", nullptr}}); br.stub("pin", true); br.stub("unpin", true);
  br.stub("admin:get", Json{{"on", false}, {"elevated", false}}); br.stub("admin:set", Json{{"ok", false}});
  br.stub("autostart:get", false); br.stub("autostart:set", true);
}

void Shell::quitFlagCheck() {
  std::wstring f = S().dataDir + L"\\Auradesktop-quit.flag";
  if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES) { DeleteFileW(f.c_str()); quit(); }
}

void Shell::start() {
  SetTheShell(this); registerChannels();
  a_.cfg.onChange([this](const std::string& k, const Json& v) { onCfg(k, v); });
  a_.wm.onDisplaysChanged([this] { relayoutSoon(); });
  SetWindowProcessFailedHandler([this](Window& w, int kind) { onProcessFailed(w, kind); });
  a_.plat.p->settingsHwnd = [] { return GetHooks().settingsHwnd ? GetHooks().settingsHwnd() : nullptr; };
  WmStartHitPoll(a_.wm);
  if (Registry().empty()) {
    buildAlwaysOn(); applyVisibility(); layout();
    a_.wm.onTick(700, [this] { checkFullscreen(); });
  }
  a_.wm.onTick(1000, [this] { Timed t("reconcile"); reconcileBackers(); if (a_.cfg.getBool("hideFromCapture", false)) syncHidden("check"); });
  a_.wm.onTick(3000, [this] {             // safety net: taskbar size / auto-hide changes do not always raise an event
    Display d = target(); std::string sig = std::to_string(d.id) + "," + std::to_string(d.bounds.x) + "," + std::to_string(d.bounds.y) + "," + std::to_string(d.bounds.w) + "," + std::to_string(d.bounds.h) + "," +
      std::to_string(d.workArea.x) + "," + std::to_string(d.workArea.y) + "," + std::to_string(d.workArea.w) + "," + std::to_string(d.workArea.h) + "," + std::to_string(d.scale);
    if (!layoutSig_.empty() && sig != layoutSig_) relayoutSoon(); layoutSig_ = sig; });
  if (!S().selftest) a_.wm.onTick(1500, [this] { quitFlagCheck(); });
  applyTaskbarVisibility();
}
void Shell::stop() {
  quitting = true;
  for (auto& o : bk_) for (auto& e : o.second) a_.glass.destroy(e.second.id);
  bk_.clear();
  restoreTaskbarOnQuit(); destroyAlwaysOn();
}
void Shell::quit() { if (quitting) return; stop(); PostQuitMessage(0); }
}  // namespace dgn
