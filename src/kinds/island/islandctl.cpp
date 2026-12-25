#include "islandctl.h"
#include "../menubar/mbctl.h"

namespace dgn::s3 {
IslandController::IslandController(IEnv& e, IBus& b, Services& s) : env_(e), bus_(b), svc_(s) {}
IslandController::~IslandController() { for (int t : timers_) env_.cancel(t); if (watch_) env_.cancel(watch_); if (shrinkT_) env_.cancel(shrinkT_); }

static bool cfgBool(IEnv& e, const char* k, bool def) { Json v = e.cfg(k); return v.is_boolean() ? v.get<bool>() : def; }

Rect IslandController::rectFor(const Display& d) const {
  int w = PxOf(ISLAND_W, d.scale), h = PxOf(ISLAND_H, d.scale);
  // Notch mode: flush with the top edge of the screen (over the middle of the menu bar).
  int top = cfgBool(env_, "islandNotch", false) ? 0 : PxOf((cfgBool(env_, "showMenubar", true) ? MB_H : 0) + 4, d.scale);
  return Rect{d.bounds.x + (d.bounds.w - w) / 2, d.bounds.y + top, w, h};
}

std::vector<Display> IslandController::wantedDisplays() const {
  auto all = env_.displays();
  Json mode = env_.cfg("islandDisplay");
  if (mode.is_string() && mode.get<std::string>() == "all" && !all.empty()) return all;
  if (mode.is_number()) {
    int64_t id = (int64_t)mode.get<double>();
    for (auto& d : all) if (d.id == id) return {d};
  }
  return {env_.target()};
}

void IslandController::start() {
  bus_.onSend("island:state", [this](IWin& from, const Json& a) {
    bool on = a.is_array() && !a.empty() && a[0].is_boolean() && a[0].get<bool>();
    bool focus = a.is_array() && a.size() >= 2 && a[1].is_boolean() && a[1].get<bool>();
    onState(on);
    const bool tall = on && a.size() >= 3 && a[2].is_boolean() && a[2].get<bool>();   // search results under the box need more room
    for (auto& w : wins_) {
      if (!w || !w->alive() || w->hwnd() != from.hwnd()) continue;
      for (auto& d : env_.displays()) if (d.id == w->displayId()) { Rect r = rectFor(d); if (tall) r.h = PxOf(560, d.scale); w->setBoundsPx(r); break; }
    }
    for (auto& w : wins_) {
      if (!w || !w->alive()) continue;
      HWND h = w->hwnd(); if (!h || h != from.hwnd()) continue;   // one island per screen: only the one in use gets the keyboard
      LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
      if (focus && on) {
        if (ex & WS_EX_NOACTIVATE) SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_NOACTIVATE);
        // only when the keyboard is elsewhere: doing it again (e.g. when the results open) would pull the focus off the text box
        const HWND fg = GetForegroundWindow();
        if (fg != h) {
          // the click or drag that opened the box went to the WebView process, so Windows would refuse a plain SetForegroundWindow
          const DWORD me = GetCurrentThreadId(), ft = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
          const bool att = ft && ft != me && AttachThreadInput(me, ft, TRUE);
          INPUT nudge{}; nudge.type = INPUT_MOUSE; nudge.mi.dwFlags = MOUSEEVENTF_MOVE;   // a zero move: counts as our input, which lets us take the foreground
          SendInput(1, &nudge, sizeof(nudge));
          SetForegroundWindow(h);
          SetFocus(h);
          if (att) AttachThreadInput(me, ft, FALSE);
        }
      } else {
        if (!(ex & WS_EX_NOACTIVATE)) SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE);
      }
    }
  });
  // the magnifier on the menu bar: open the search box of the island on that screen
  bus_.onSend("island:search", [this](IWin& from, const Json&) {
    const HMONITOR mon = MonitorFromWindow(from.hwnd(), MONITOR_DEFAULTTONEAREST);
    std::shared_ptr<IWin> pick;
    for (auto& w : wins_) {
      if (!w || !w->alive() || !w->shown()) continue;
      if (!pick || MonitorFromWindow(w->hwnd(), MONITOR_DEFAULTTONEAREST) == mon) pick = w;
    }
    if (pick) { pick->send("island:search", nullptr); return; }
    INPUT k[4]{}; const WORD vk[4] = {VK_LWIN, 'S', 'S', VK_LWIN};   // the island is switched off: Windows' own search
    for (int i = 0; i < 4; i++) { k[i].type = INPUT_KEYBOARD; k[i].ki.wVk = vk[i]; if (i >= 2) k[i].ki.dwFlags = KEYEVENTF_KEYUP; }
    SendInput(4, k, sizeof(INPUT));
  });
  layout(); checkVisible();
  timers_.push_back(env_.every(700, [this] { checkVisible(); }));
}

void IslandController::layout() {
  auto want = wantedDisplays();
  for (auto it = wins_.begin(); it != wins_.end();) {
    bool keep = false;
    for (auto& d : want) if ((*it)->displayId() == d.id) { keep = true; break; }
    if (!keep || !(*it)->alive()) { env_.destroyWindow(*it); it = wins_.erase(it); }
    else ++it;
  }
  for (auto& d : want) {
    std::shared_ptr<IWin> have;
    for (auto& w : wins_) if (w->displayId() == d.id) { have = w; break; }
    if (!have) {
      have = env_.createWindow("island", d.id, rectFor(d), "island.html");
      if (have) wins_.push_back(have);
    } else {
      have->setBoundsPx(rectFor(d));
    }
  }
}

void IslandController::checkVisible() {
  bool show = cfgBool(env_, "showIsland", true);
  bool showFs = cfgBool(env_, "islandShowFs", false);
  bool showMax = env_.cfg("islandShowMax").is_boolean() ? env_.cfg("islandShowMax").get<bool>() : !cfgBool(env_, "islandHideMax", true);
  bool hideMax = !showMax;
  bool anyShown = false;
  auto all = env_.displays();
  std::vector<Platform::ZWin> zl; bool haveZ = false;
  SettingsWin st{}; if (hideMax && show) st = env_.settings();
  for (auto& w : wins_) {
    if (!w || !w->alive()) continue;
    bool maxOn = false;
    if (hideMax && show) {
      HMONITOR mon = nullptr;
      for (auto& d : all) if (d.id == w->displayId()) { mon = d.mon; break; }
      if (mon) { if (!haveZ) { zl = env_.zWindows(); haveZ = true; } maxOn = RawMaxOnMonitor(zl, mon, st); }
    }
    bool on = show && (showFs || !env_.fullscreenOn(w->displayId())) && !maxOn;
    if (on && !w->shown()) w->show(); else if (!on && w->shown()) w->hide();
    if (w->shown()) anyShown = true;
  }
  svc_.setIslandVisible(anyShown);
}

void IslandController::onCfg(const std::string& key) {
  if (key == "showIsland" || key == "islandShowFs" || key == "islandShowMax" || key == "islandHideMax" || key == "showMenubar" || key == "display" || key == "islandDisplay" || key == "islandNotch") { layout(); checkVisible(); }
}

void IslandController::onState(bool on) {
  open_ = on; if (watch_) { env_.cancel(watch_); watch_ = 0; }
  if (shrinkT_) { env_.cancel(shrinkT_); shrinkT_ = 0; }
  wasDown_ = true;  // the click that opened it is still down
  if (open_) {
    watch_ = env_.every(30, [this] { watchTick(); });
  }
}

// Island: click to open; once open, a click anywhere else (outside the island) closes it again. The click itself still reaches what is under it.
void IslandController::watchTick() {
  static bool wasEsc = false;
  bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
  bool escEdge = esc && !wasEsc; wasEsc = esc;
  if (escEdge && !wins_.empty()) {
    for (auto& w : wins_) if (w && w->alive() && w->shown()) w->send("island:close", nullptr);
    return;
  }
  bool down = env_.leftDown(); bool edge = down && !wasDown_; wasDown_ = down;
  if (!edge || wins_.empty()) return;
  POINT p = env_.cursor();
  auto all = env_.displays();
  for (auto& w : wins_) {
    if (!w || !w->alive() || !w->shown()) continue;
    Display d = env_.target();
    for (auto& x : all) if (x.id == w->displayId()) { d = x; break; }
    Rect b = w->boundsPx();
    double s = std::max(0.01, d.scale), x = (p.x - b.x) / s, y = (p.y - b.y) / s;
    auto rs = w->hitRectsDip();
    if (rs.empty()) rs.push_back(Rect{(ISLAND_W - 420) / 2, cfgBool(env_, "islandNotch", false) ? 0 : 4, 420, 176});
    bool inside = false; for (auto& r : rs) if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) { inside = true; break; }
    if (!inside) w->send("island:close", nullptr);
  }
}
}
