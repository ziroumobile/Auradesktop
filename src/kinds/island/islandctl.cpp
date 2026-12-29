#include "islandctl.h"
#include "../menubar/mbctl.h"
#include <map>

namespace dgn::s3 {
IslandController::IslandController(IEnv& e, IBus& b, Services& s) : env_(e), bus_(b), svc_(s) {}
IslandController::~IslandController() { for (int t : timers_) env_.cancel(t); if (watch_) env_.cancel(watch_); if (shrinkT_) env_.cancel(shrinkT_); if (barT_) env_.cancel(barT_); }

static bool cfgBool(IEnv& e, const char* k, bool def) { Json v = e.cfg(k); return v.is_boolean() ? v.get<bool>() : def; }

Rect IslandController::rectFor(const Display& d) const {
  int w = PxOf(ISLAND_W, d.scale), h = PxOf(ISLAND_H, d.scale);
  // The window always sits flush with the top edge. The page draws the floating island lower and slides it up into
  // the notch, so switching modes never moves the window (moving it flashed).
  return Rect{d.bounds.x + (d.bounds.w - w) / 2, d.bounds.y, w, h};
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
    if (!on && bar_ && bar_->alive() && bar_->hwnd() == from.hwnd()) {   // hide it once the close animation is done
      barClosedAt_ = GetTickCount64();
      if (barT_) env_.cancel(barT_);
      barT_ = env_.every(460, [this] { env_.cancel(barT_); barT_ = 0; if (bar_ && bar_->alive() && !open_) bar_->hide(); });
    }
    const bool tall = on && a.size() >= 3 && a[2].is_boolean() && a[2].get<bool>();   // search results under the box need more room
    for (auto& w : everyWindow()) {
      if (!w || !w->alive() || w->hwnd() != from.hwnd()) continue;
      for (auto& d : env_.displays()) if (d.id == w->displayId()) {
        Rect r = rectFor(d);
        if (tall) r.h = PxOf(560, d.scale);
        Rect cur = w->boundsPx();
        if (w == bar_) r.x = cur.x;   // it stays under the magnifier
        if (cur.x == r.x && cur.y == r.y && cur.w == r.w && cur.h == r.h) break;
        if (r.h < cur.h) {
          // Defer shrinking until the search drop-out animation finishes so resizing never flashes mid-animation
          if (shrinkT_) { env_.cancel(shrinkT_); shrinkT_ = 0; }
          auto wref = w;
          shrinkT_ = env_.every(460, [this, wref, r] {
            if (shrinkT_) { env_.cancel(shrinkT_); shrinkT_ = 0; }
            if (wref && wref->alive() && !open_) wref->setBoundsPx(r);
          });
        } else {
          if (shrinkT_) { env_.cancel(shrinkT_); shrinkT_ = 0; }
          w->setBoundsPx(r);
        }
        break;
      }
    }
    for (auto& w : everyWindow()) {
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
  bus_.onSend("island:search", [this](IWin& from, const Json& a) {
    const HMONITOR mon = MonitorFromWindow(from.hwnd(), MONITOR_DEFAULTTONEAREST);
    std::shared_ptr<IWin> pick;
    for (auto& w : wins_) {
      if (!w || !w->alive() || !w->shown()) continue;
      if (MonitorFromWindow(w->hwnd(), MONITOR_DEFAULTTONEAREST) == mon) pick = w;
    }
    if (pick) { pick->send("island:search", nullptr); return; }
    // no island on that screen (switched off, or hidden by a maximised window): the same search box under the magnifier
    Display d = env_.target();
    for (auto& x : env_.displays()) if (x.mon == mon) d = x;
    RECT from_{}; GetWindowRect(from.hwnd(), &from_);
    const double cx = a.is_array() && !a.empty() && a[0].is_number() ? a[0].get<double>() : -1;
    const int half = PxOf(170, d.scale);
    int mid = cx >= 0 ? from_.left + (int)std::lround(cx * d.scale) : d.bounds.x + d.bounds.w / 2;
    mid = std::max(d.bounds.x + half, std::min(mid, d.bounds.x + d.bounds.w - half));
    Rect r = rectFor(d); r.x = mid - r.w / 2;
    if (bar_ && bar_->alive() && bar_->displayId() != d.id) { env_.destroyWindow(bar_); bar_.reset(); }
    if (!bar_ || !bar_->alive()) {   // a new page opens its box by itself
      bar_ = env_.createWindow("island", d.id, r, "island.html?bar=1");
      if (bar_) bar_->show();
      return;
    }
    if (GetTickCount64() - barClosedAt_ < 600) return;   // this very click has just closed it
    if (barT_) { env_.cancel(barT_); barT_ = 0; }
    bar_->setBoundsPx(r); bar_->show(); bar_->send("island:search", nullptr);
  });
  layout(); checkVisible();
  timers_.push_back(env_.every(700, [this] { checkVisible(); }));
}

void IslandController::layout() {
  if (bar_) { env_.destroyWindow(bar_); bar_.reset(); }   // screens or settings changed: made again on the next click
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

static bool IsShotToolFrontIsl() {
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

static std::map<int64_t, bool> g_darkBgState;
static bool SampleDarkAroundIsland(IWin& w, const Display& d, bool notch, int floatTop, bool prev) {
  Rect wb = w.boundsPx();
  double sc = d.scale > 0 ? d.scale : 1.0;
  int pl = 0, pt = 0, pr = 0, pb = 0;
  auto rs = w.hitRectsDip();
  if (!rs.empty()) {
    bool first = true;
    for (auto& r : rs) {
      int x0 = wb.x + (int)std::lround(r.x * sc);
      int y0 = wb.y + (int)std::lround(r.y * sc);
      int x1 = wb.x + (int)std::lround((r.x + r.w) * sc);
      int y1 = wb.y + (int)std::lround((r.y + r.h) * sc);
      if (first) { pl = x0; pt = y0; pr = x1; pb = y1; first = false; }
      else { pl = std::min(pl, x0); pt = std::min(pt, y0); pr = std::max(pr, x1); pb = std::max(pb, y1); }
    }
  } else {
    int pw = PxOf(200, sc), ph = PxOf(34, sc);
    pl = wb.x + (wb.w - pw) / 2;
    pt = wb.y + (notch ? 0 : PxOf(floatTop, sc));
    pr = pl + pw;
    pb = pt + ph;
  }
  int padX = std::max(10, PxOf(14, sc));
  int padY = std::max(6, PxOf(10, sc));
  int padX2 = std::max(22, PxOf(30, sc));
  int x0 = std::max(d.bounds.x, pl - padX2);
  int y0 = std::max(d.bounds.y, pt - padY);
  int x1 = std::min(d.bounds.x + d.bounds.w, pr + padX2);
  int y1 = std::min(d.bounds.y + d.bounds.h, pb + padY + std::max(4, PxOf(6, sc)));
  int sw = x1 - x0, sh = y1 - y0;
  if (sw < 20 || sh < 12) return prev;

  HDC sdc = GetDC(nullptr);
  if (!sdc) return prev;
  HDC mdc = CreateCompatibleDC(sdc);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = sw;
  bi.bmiHeader.biHeight = -sh;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bm = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  int total = 0, dark = 0;
  if (bm && bits) {
    HGDIOBJ old = SelectObject(mdc, bm);
    if (BitBlt(mdc, 0, 0, sw, sh, sdc, x0, y0, SRCCOPY)) {
      const uint8_t* px = static_cast<const uint8_t*>(bits);
      auto checkPt = [&](int sx, int sy) {
        int lx = sx - x0, ly = sy - y0;
        if (lx < 0 || lx >= sw || ly < 0 || ly >= sh) return;
        // Skip the pill interior
        if (sx >= pl - 2 && sx <= pr + 2 && sy >= pt - 2 && sy <= pb + 2) return;
        const uint8_t* p = px + ((size_t)ly * sw + lx) * 4;
        double lum = 0.299 * p[2] + 0.587 * p[1] + 0.114 * p[0];
        total++;
        if (lum < 42.0) dark++;
      };
      // Top band
      if (!notch && pt - padY >= d.bounds.y + 1) {
        int ty = pt - std::max(4, PxOf(5, sc));
        for (int i = 0; i < 8; i++) checkPt(pl + (pr - pl) * i / 7, ty);
      }
      // Bottom band
      int by = pb + std::max(4, PxOf(6, sc));
      for (int i = 0; i < 8; i++) checkPt(pl + (pr - pl) * i / 7, by);
      // Left & right bands (two offsets for broader area check)
      for (int i = 0; i < 4; i++) {
        int py = pt + (pb - pt) * (i + 1) / 5;
        checkPt(pl - padX, py);
        checkPt(pl - padX2, py);
        checkPt(pr + padX, py);
        checkPt(pr + padX2, py);
      }
    }
    SelectObject(mdc, old);
  }
  if (bm) DeleteObject(bm);
  if (mdc) DeleteDC(mdc);
  ReleaseDC(nullptr, sdc);
  if (total < 6) return prev;
  double ratio = (double)dark / total;
  return prev ? (ratio > 0.52) : (ratio >= 0.72);
}

void IslandController::checkVisible() {
  if (IsShotToolFrontIsl()) return;
  bool show = cfgBool(env_, "showIsland", true);
  bool showFs = cfgBool(env_, "islandShowFs", false);
  bool showMax = env_.cfg("islandShowMax").is_boolean() ? env_.cfg("islandShowMax").get<bool>() : !cfgBool(env_, "islandHideMax", true);
  bool hideMax = !showMax;
  bool darkBorderOn = cfgBool(env_, "islandDarkBorder", true);
  bool notch = cfgBool(env_, "islandNotch", false);
  bool anyShown = false;
  auto all = env_.displays();
  std::vector<Platform::ZWin> zl; bool haveZ = false;
  SettingsWin st{}; if (hideMax && show) st = env_.settings();
  for (auto& w : wins_) {
    if (!w || !w->alive()) continue;
    bool maxOn = false;
    Display disp{};
    bool haveDisp = false;
    for (auto& d : all) if (d.id == w->displayId()) { disp = d; haveDisp = true; break; }
    if (hideMax && show && haveDisp && disp.mon) {
      if (!haveZ) { zl = env_.zWindows(); haveZ = true; }
      maxOn = RawMaxOnMonitor(zl, disp.mon, st);
    }
    bool on = show && (showFs || !env_.fullscreenOn(w->displayId())) && !maxOn;
    if (on && !w->shown()) w->show(); else if (!on && w->shown()) w->hide();
    if (w->shown()) {
      anyShown = true;
      auto it = g_darkBgState.find(w->displayId());
      bool prev = (it != g_darkBgState.end()) ? it->second : false;
      bool next = (darkBorderOn && haveDisp) ? SampleDarkAroundIsland(*w, disp, notch, (cfgBool(env_, "showMenubar", true) ? MB_H : 0) + 8, prev) : false;
      if (it == g_darkBgState.end() || next != prev) {
        g_darkBgState[w->displayId()] = next;
        w->send("island:darkbg", next);
      }
    }
  }
  svc_.setIslandVisible(anyShown);
}

void IslandController::onCfg(const std::string& key) {
  if (key == "islandNotch") { checkVisible(); return; }   // the window stays put; the page animates the shape
  if (key == "showIsland" || key == "islandShowFs" || key == "islandShowMax" || key == "islandHideMax" || key == "showMenubar" || key == "display" || key == "islandDisplay") { layout(); checkVisible(); }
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
  if (escEdge) {
    for (auto& w : everyWindow()) if (w && w->alive() && w->shown()) w->send("island:close", nullptr);
    return;
  }
  bool down = env_.leftDown(); bool edge = down && !wasDown_; wasDown_ = down;
  if (!edge) return;
  POINT p = env_.cursor();
  auto all = env_.displays();
  for (auto& w : everyWindow()) {
    if (!w || !w->alive() || !w->shown()) continue;
    Display d = env_.target();
    for (auto& x : all) if (x.id == w->displayId()) { d = x; break; }
    Rect b = w->boundsPx();
    double s = std::max(0.01, d.scale), x = (p.x - b.x) / s, y = (p.y - b.y) / s;
    auto rs = w->hitRectsDip();
    if (rs.empty()) rs.push_back(Rect{(ISLAND_W - 420) / 2, cfgBool(env_, "islandNotch", false) ? 0 : (cfgBool(env_, "showMenubar", true) ? MB_H : 0) + 8, 420, 176});
    bool inside = false; for (auto& r : rs) if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) { inside = true; break; }
    if (!inside) w->send("island:close", nullptr);
  }
}
}
