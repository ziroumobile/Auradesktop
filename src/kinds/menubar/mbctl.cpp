#include "mbctl.h"
#include "../../platform/game.h"
#include <algorithm>

namespace dgn::s3 {

bool RawMaxOnMonitor(const std::vector<Platform::ZWin>& zl, HMONITOR mon, const SettingsWin& st) {
  const Platform::ZWin* top = nullptr;
  for (auto& z : zl) if (z.mon == mon && z.main) { top = &z; break; }
  if (st.present && st.visible && st.mon == mon) {
    if (!top || (st.above && st.above(top->h))) return st.max;  // the control panel is the front-most main window here
  }
  return top && top->max;
}

MenubarController::MenubarController(IEnv& env, IBus& bus) : env_(env), bus_(bus) {}
MenubarController::~MenubarController() { for (int t : timers_) env_.cancel(t); }

const Display* MenubarController::dispOf(int64_t id) {
  for (auto& d : disp_) if (d.id == id) return &d;
  return nullptr;
}
MenubarController::Bar* MenubarController::barOf(int64_t id) { auto it = bars_.find(id); return it == bars_.end() ? nullptr : &it->second; }
MenubarController::Bar* MenubarController::barOfWin(IWin& w) { for (auto& [id, b] : bars_) if (b.w.get() == &w) return &b; return nullptr; }
std::vector<int64_t> MenubarController::barIds() const { std::vector<int64_t> v; for (auto& [id, b] : bars_) v.push_back(id); return v; }
std::string MenubarController::posOf() const {
  return "top";
}
int MenubarController::hzOf(const Bar& b) const { return b.tall ? b.tallH : MB_WIN; }
Rect MenubarController::barRect(const Display& d, const Bar& b) const {
  // Only the bar's strip while no menu is open: a monitor-sized invisible window makes window-mode screenshots capture the whole screen.
  Rect r{d.bounds.x, d.bounds.y, d.bounds.w, d.bounds.h};
  const std::string pos = posOf();
  if (b.tall) {
    // room for any popup, but never the whole screen: Wallpaper Engine takes that for a fullscreen app and pauses the desktop
    if (pos == "left" || pos == "right") { const int w = r.w * 85 / 100; if (pos == "right") r.x += r.w - w; r.w = w; }
    else { const int h = r.h * 85 / 100; if (pos == "bottom") r.y += r.h - h; r.h = h; }
    return r;
  }
  const int t = PxOf(MB_WIN, d.scale);
  if (pos == "left") r.w = t;
  else if (pos == "right") { r.x += r.w - t; r.w = t; }
  else { if (pos == "bottom") r.y += r.h - t; r.h = t; }
  return r;
}

void MenubarController::start() {
  bus_.onSend("mb:expand", [this](IWin& w, const Json& a) { onExpand(w, a); });
  // the bar never takes the keyboard, except while a Wi-Fi password is being typed
  bus_.onSend("mb:focus", [](IWin& w, const Json& a) {
    const Json v = a.is_array() && !a.empty() ? a[0] : a;
    const bool on = v.is_boolean() && v.get<bool>();
    HWND h = w.hwnd(); if (!h) return;
    const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (!on) { if (!(ex & WS_EX_NOACTIVATE)) SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE); return; }
    if (ex & WS_EX_NOACTIVATE) SetWindowLongPtrW(h, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_NOACTIVATE);
    const HWND fg = GetForegroundWindow(); if (fg == h) return;
    // the click went to the WebView process, so Windows would refuse a plain SetForegroundWindow
    const DWORD me = GetCurrentThreadId(), ft = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const bool att = ft && ft != me && AttachThreadInput(me, ft, TRUE);
    INPUT nudge{}; nudge.type = INPUT_MOUSE; nudge.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &nudge, sizeof(nudge));
    SetForegroundWindow(h); SetFocus(h);
    if (att) AttachThreadInput(me, ft, FALSE);
  });
  bus_.onSend("glass-rects", [this](IWin& w, const Json& a) { onGlassRects(w, a); });
  layout();
  timers_.push_back(env_.every(700, [this] { checkTuck(); }));
  timers_.push_back(env_.every(40, [this] { edgeTick(); }));
  timers_.push_back(env_.every(1000, [this] {
    for (auto& [id, b] : bars_) for (const char* k : {"bar", "panel"}) updateGlass(b, k, false);
  }));
}

static bool cfgBool(IEnv& e, const char* k, bool def) { Json v = e.cfg(k); return v.is_boolean() ? v.get<bool>() : def; }

void MenubarController::layout() {
  disp_ = env_.displays();
  Display tgt = env_.target();
  // drop bars of displays that went away
  std::vector<int64_t> gone;
  for (auto& [id, b] : bars_) if (!dispOf(id) || !b.w || !b.w->alive()) gone.push_back(id);
  for (auto id : gone) dropBar(id);
  for (auto& d : disp_) {
    Bar* b = barOf(d.id);
    if (!b) {
      Bar nb; nb.disp = d.id; nb.primary = d.id == tgt.id;
      nb.w = env_.createWindow("menubar", d.id, barRect(d, nb), "menubar.html");
      if (!nb.w) continue;
      b = &(bars_[d.id] = std::move(nb));
    }
    b->primary = d.id == tgt.id;
    b->w->setBoundsPx(barRect(d, *b));
    b->rebound = 4;  // displays of a different scale need the bounds set again a moment later (main.js: 250 ms)
    applyVisibility(*b);
    reserve(*b, d);
  }
}

void MenubarController::dropBar(int64_t id) {
  auto it = bars_.find(id); if (it == bars_.end()) return;
  Bar& b = it->second;
  for (auto& [k, g] : b.bk) env_.glass().destroy(g);
  b.bk.clear();
  if (b.w) { env_.releaseBar(b.w->hwnd()); env_.destroyWindow(b.w); }
  bars_.erase(it);
}

void MenubarController::applyVisibility(Bar& b) {
  bool on = cfgBool(env_, "showMenubar", true);
  if (!b.primary) on = on && !b.fs;  // the other displays' bars hide for a fullscreen app; the main one only tucks
  if (on && !b.w->shown()) b.w->show();
  else if (!on && b.w->shown()) b.w->hide();
}

void MenubarController::reserve(Bar& b, const Display& d) {
  bool on = cfgBool(env_, "showMenubar", true) && !cfgBool(env_, "menubarHideMax", true) && posOf() == "top";
  HWND h = b.w->hwnd();
  if (on) env_.reserveTop(h, Rect{d.bounds.x, d.bounds.y, d.bounds.w, PxOf(MB_H, d.scale)}, PxOf(MB_H, d.scale));
  else env_.releaseBar(h);
}

void MenubarController::sendTuck(Bar& b, bool force) {
  int v = wantTuck(b) ? 1 : 0;
  if (!force && b.sentTuck == v) return;
  b.sentTuck = v; b.w->send("mbtuck", v == 1);
}

void MenubarController::resend(IWin& from) {
  if (Bar* b = barOfWin(from)) { if (wantTuck(*b)) sendTuck(*b, true); }
}

static bool IsShotToolFront() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;
  DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
  if (!pid || pid == GetCurrentProcessId()) return false;
  HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!p) return false;
  wchar_t b[1040]; DWORD n = 1040;
  bool hit = false;
  if (QueryFullProcessImageNameW(p, 0, b, &n)) {
    std::wstring exe(b, n);
    if (!exe.empty()) CharLowerBuffW(exe.data(), (DWORD)exe.size());
    hit = exe.find(L"\\snippingtool.exe") != std::wstring::npos ||
          exe.find(L"\\screenclippinghost.exe") != std::wstring::npos ||
          exe.find(L"\\screensketch.exe") != std::wstring::npos;
  }
  CloseHandle(p);
  return hit;
}

void MenubarController::checkTuck() {
  if (IsShotToolFront()) return;
  bool show = cfgBool(env_, "showMenubar", true), hideMax = cfgBool(env_, "menubarHideMax", true);
  std::vector<Platform::ZWin> zl; bool have = false;
  SettingsWin st = env_.settings();
  for (auto& [id, b] : bars_) {
    const Display* d = dispOf(id); if (!d || !b.w->alive()) continue;
    b.fs = env_.fullscreenOn(id);
    bool raw = false;
    if (hideMax && show) { if (!have) { zl = env_.zWindows(); have = true; } raw = RawMaxOnMonitor(zl, d->mon, st); b.max = b.hy.update(raw); }
    else { b.hy = Hysteresis{}; b.max = false; }
    bool cond = b.primary ? (b.fs || b.max) : b.max;  // main: fullscreen or maximised; the others: maximised (fullscreen hides their window)
    if (cond != b.cond) { b.cond = cond; b.peeked = false; b.dwell = 0; b.pendUnpeek = 0; }
    sendTuck(b);
    applyVisibility(b);
    if (b.fs != b.fsGlass) { b.fsGlass = b.fs; for (const char* k : {"bar", "panel"}) updateGlass(b, k, false); }
  }
}

void MenubarController::edgeTick() {
  POINT p = env_.cursor();
  bool down = env_.leftDown();
  std::string pos = posOf();
  for (auto& [id, b] : bars_) {
    const Display* d = dispOf(id); if (!d || !b.w->alive()) continue;
    bool click = down && !b.wasDown; b.wasDown = down;
    if (click && b.tall) {
      double sc = d->scale > 0 ? d->scale : 1.0;
      Rect wb = b.w->boundsPx();
      b.w->send("mb:outside", Json::array({(p.x - wb.x) / sc, (p.y - wb.y) / sc}));
    }
    if (b.rebound > 0 && --b.rebound == 0) b.w->setBoundsPx(barRect(*d, b));
    if (!b.cond || !cfgBool(env_, "showMenubar", true)) { b.dwell = 0; b.pendUnpeek = 0; continue; }
    const Rect& r = d->bounds;
    bool inScreen = p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
    int zpx = PxOf(((pos == "left" || pos == "right") ? 38 : MB_H) + 4, d->scale);
    bool atEdge = false, zone = false;
    const HWND fg = GetForegroundWindow(); const bool switched = fg != b.lastFg; b.lastFg = fg;
    if (d->mon && ((switched && GameWindowOn(fg, d->mon)) || GameHoldsMouse(d->mon))) {   // in a game: the bar stays away while the mouse steers
      b.dwell = 0; b.pendUnpeek = 0; if (b.peeked) { b.peeked = false; sendTuck(b); }
      continue;
    }
    if (pos == "bottom") { atEdge = inScreen && p.y >= r.y + r.h - 2; zone = inScreen && p.y > r.y + r.h - zpx; }
    else if (pos == "left") { atEdge = inScreen && p.x <= r.x + 1; zone = inScreen && p.x < r.x + zpx; }
    else if (pos == "right") { atEdge = inScreen && p.x >= r.x + r.w - 2; zone = inScreen && p.x > r.x + r.w - zpx; }
    else { atEdge = inScreen && p.y <= r.y; zone = inScreen && p.y < r.y + zpx; }
    b.dwell = atEdge ? b.dwell + 1 : 0;
    if (b.primary) {
      // only a deliberate push on the edge (about 0.2 s); leaving takes one more tick
      if (atEdge && b.dwell >= 5) { b.pendUnpeek = 0; if (!b.peeked) { b.peeked = true; sendTuck(b); } }
      else if (b.peeked && !zone && !b.pendUnpeek) b.pendUnpeek = 1;
      else if (b.pendUnpeek && zone) b.pendUnpeek = 0;
      else if (b.pendUnpeek == 1 && b.peeked && !zone) { b.pendUnpeek = 0; b.peeked = false; sendTuck(b); }
    } else {
      if (!b.peeked && b.dwell >= 5) { b.peeked = true; sendTuck(b); }
      else if (b.peeked && !zone && !b.tall) { b.peeked = false; sendTuck(b); }
    }
  }
}

void MenubarController::onExpand(IWin& from, const Json& a) {
  Bar* b = barOfWin(from); if (!b) return;
  Json v = a.is_array() && !a.empty() ? a[0] : a;
  int h = v.is_number() ? (int)std::lround(v.get<double>()) : ((v.is_boolean() && v.get<bool>()) ? 680 : 0);
  b->tall = h > MB_WIN;
  b->tallH = std::max(MB_WIN, h);
  if (const Display* d = dispOf(b->disp)) b->w->setBoundsPx(barRect(*d, *b));
}

static bool rectOf(const Json& j, double out[5]) {
  if (!j.is_object()) return false;
  const char* ks[5] = {"l", "t", "w", "h", "r"};
  for (int i = 0; i < 5; i++) { auto it = j.find(ks[i]); out[i] = (it != j.end() && it->is_number()) ? it->get<double>() : 0; }
  return true;
}

void MenubarController::onGlassRects(IWin& from, const Json& a) {
  Bar* b = barOfWin(from); if (!b) return;
  Json o = a.is_array() && !a.empty() ? a[0] : a;
  for (const char* k : {"bar", "panel"}) { b->gr[k] = (o.is_object() && o.contains(k)) ? o[k] : Json(nullptr); updateGlass(*b, k, false); }
}

void MenubarController::onCfg(const std::string& key) {
  if (key == "showMenubar" || key == "display" || key == "menubarHideMax" || key == "menubarPos") {
    layout(); checkTuck();
  } else if (key == "uiTheme") reconcileGlass();
}

void MenubarController::updateGlass(Bar& b, const std::string& kind, bool reassert) {
  auto git = b.gr.find(kind);
  Json rect = git == b.gr.end() ? Json(nullptr) : git->second;
  auto bk = b.bk.find(kind);
  const Display* d = dispOf(b.disp);
  Json th = env_.cfg("uiTheme");
  bool isGlass = th.is_string() && th.get<std::string>() == "gaussian";
  bool wanted = d && b.w->alive() && b.w->shown() && isGlass && !b.fs && rect.is_object();
  if (!wanted) { if (bk != b.bk.end()) { env_.glass().show(bk->second, false); b.sig[kind].clear(); } return; }
  double r[5]; rectOf(rect, r);
  Rect wb = b.w->boundsPx();
  Rect px{wb.x + PxOf(r[0], d->scale), wb.y + PxOf(r[1], d->scale), std::max(8, PxOf(r[2], d->scale)), std::max(8, PxOf(r[3], d->scale))};
  double rad = std::max(0.0, std::round(r[4] * d->scale));
  if (bk == b.bk.end()) bk = b.bk.emplace(kind, env_.glass().create(kind)).first;
  std::string sig = std::to_string(px.x) + "," + std::to_string(px.y) + "," + std::to_string(px.w) + "," + std::to_string(px.h) + "," + std::to_string((int)rad);
  bool wasShown = !b.sig[kind].empty();
  if (sig != b.sig[kind] || reassert || !wasShown) {
    b.sig[kind] = sig;
    env_.glass().place(bk->second, px, rad, b.w->hwnd());
  }
  if (!wasShown) env_.glass().show(bk->second, true);
}

void MenubarController::reconcileGlass() {
  for (auto& [id, b] : bars_) for (const char* k : {"bar", "panel"}) updateGlass(b, k, true);
}

}  // namespace dgn::s3
