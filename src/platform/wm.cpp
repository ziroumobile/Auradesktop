// WindowManager: owns every Window, the main-thread timers (one hidden top-level message window), the display list, the
// 20 ms / 120 ms click-through hit poll (port of watchHit in main.js) and the system notifications that change the layout.
#include <algorithm>
#include "window_impl.h"
#include <wtsapi32.h>
#include <shellscalingapi.h>

#ifndef SPI_SETLOGICALDPIVALUE
#define SPI_SETLOGICALDPIVALUE 0x009E
#endif
namespace dgn {
HWND g_msgHwnd = nullptr;
HWND MsgHwnd() { return g_msgHwnd; }
std::vector<std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)>>& MsgHooks() { static std::vector<std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)>> h; return h; }

struct Tick { int ms; bool once; std::function<void()> fn; };
struct WindowManager::Impl {
  std::vector<std::unique_ptr<Window>> wins;
  std::map<int, Tick> ticks; int nextTick = 100;
  std::vector<std::pair<int, std::function<void()>>> dispCb; int nextCb = 1;
  std::function<std::vector<Display>()> dispOverride;   // self-test: a fake display list
  int hitTimer = 0; bool hitRunning = false;
};
WindowManager::WindowManager() : p(new Impl) {}
WindowManager::~WindowManager() { p->wins.clear(); }

// test / main hooks
void WmSetDisplayProvider(WindowManager& wm, std::function<std::vector<Display>()> f) { wm.p->dispOverride = std::move(f); }
void WmNotifyDisplaysChanged(WindowManager& wm) { auto cb = wm.p->dispCb; for (auto& c : cb) try { c.second(); } catch (...) {} }

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  auto* wm = S().wm;
  if (m == WM_TIMER && wm) {
    auto it = wm->p->ticks.find((int)wp);
    if (it != wm->p->ticks.end()) {
      auto fn = it->second.fn; bool once = it->second.once;
      if (once) { KillTimer(h, wp); wm->p->ticks.erase(it); }
      try { fn(); } catch (const std::exception& e) { Log::d("timer threw: %s", e.what()); } catch (...) { Log::d("timer threw"); }
    } else KillTimer(h, wp);
    return 0;
  }
  LRESULT r = 0; for (auto& hook : MsgHooks()) if (hook(m, wp, lp, r)) return r;
  if (wm) {
    bool disp = m == WM_DISPLAYCHANGE || (m == WM_SETTINGCHANGE && (wp == SPI_SETWORKAREA || wp == 0 || wp == SPI_SETLOGICALDPIVALUE))
      || (m == WM_POWERBROADCAST && (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND)) || (m == WM_WTSSESSION_CHANGE && wp == WTS_SESSION_UNLOCK) || m == WM_DPICHANGED;
    if (disp) WmNotifyDisplaysChanged(*wm);
  }
  return DefWindowProcW(h, m, wp, lp);
}
bool CreateMessageWindow() {
  WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = MsgProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"DGNativeMsg"; RegisterClassExW(&wc);
  g_msgHwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"DGNativeMsg", L"Auradesktop", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);   // top level, never shown: receives the broadcasts
  if (g_msgHwnd && !S().selftest) WTSRegisterSessionNotification(g_msgHwnd, NOTIFY_FOR_THIS_SESSION);
  return g_msgHwnd != nullptr;
}

int WindowManager::onTick(int ms, std::function<void()> fn) { int id = p->nextTick++; p->ticks[id] = {ms, false, std::move(fn)}; SetTimer(g_msgHwnd, id, (UINT)(std::max)(10, ms), nullptr); return id; }
int WindowManager::after(int ms, std::function<void()> fn) { int id = p->nextTick++; p->ticks[id] = {ms, true, std::move(fn)}; SetTimer(g_msgHwnd, id, (UINT)(std::max)(10, ms), nullptr); return id; }
void WindowManager::cancelTick(int id) { KillTimer(g_msgHwnd, id); p->ticks.erase(id); }
int WindowManager::onDisplaysChanged(std::function<void()> f) { int id = p->nextCb++; p->dispCb.emplace_back(id, std::move(f)); return id; }

std::vector<Display> WindowManager::displays() const { return p->dispOverride ? p->dispOverride() : EnumerateDisplays(); }
Display WindowManager::primaryDisplay() const { auto d = displays(); for (auto& x : d) if (x.primary) return x; return d.empty() ? Display{} : d[0]; }
Display WindowManager::targetDisplay() const {
  Json c = S().cfg->get("display"); auto d = displays();
  if (c.is_number()) for (auto& x : d) if (x.id == (int64_t)c.get<double>()) return x;
  return primaryDisplay();
}

Window* WindowManager::create(const std::string& kind, int64_t displayId, Rect r, const std::string& page) {
  WindowOpts o;
  if (kind == "settings" || kind == "launchpad") { o.normal = kind == "settings"; o.clickThrough = false; }
  else if (kind == "widgets") { o.topmost = false; o.clickThrough = true; o.focusable = true; }
  return create(kind, displayId, r, page, o);
}
Window* WindowManager::create(const std::string& kind, int64_t displayId, Rect r, const std::string& page, const WindowOpts& o) {
  double scale = 1; bool found = false;
  for (auto& d : displays()) if (d.id == displayId) { scale = d.scale; found = true; }
  if (!found) { RECT rc{r.x, r.y, r.x + r.w, r.y + r.h}; HMONITOR m = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST); UINT dx = 96, dy = 96; if (!S().selftest && SUCCEEDED(GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx) scale = dx / 96.0; }
  Window* w = NewWindow(kind, displayId, r, page, o, scale); if (!w) return nullptr;
  p->wins.emplace_back(w); return w;
}
void WindowManager::destroy(Window* w) {
  auto it = std::find_if(p->wins.begin(), p->wins.end(), [&](auto& u) { return u.get() == w; });
  if (it == p->wins.end()) return;
  std::unique_ptr<Window> keep = std::move(*it); p->wins.erase(it);   // destroyed after it is out of the list (callbacks may look)
  keep->p->destroyed = true;
  // the webview controller must close before its window goes; deferring the delete one tick avoids destroying inside its own callback
  Window* raw = keep.release(); after(10, [raw] { delete raw; });
}
std::vector<Window*> WindowManager::all(const std::string& kind) { std::vector<Window*> v; for (auto& w : p->wins) if (w->kind() == kind && !w->p->destroyed) v.push_back(w.get()); return v; }
std::vector<Window*> WindowManager::allWindows() { std::vector<Window*> v; for (auto& w : p->wins) if (!w->p->destroyed) v.push_back(w.get()); return v; }
Window* WindowManager::get(const std::string& kind, int64_t displayId) {
  for (auto& w : p->wins) if (w->kind() == kind && !w->p->destroyed && (displayId == 0 || w->displayId() == displayId)) return w.get();
  return nullptr;
}

// The hit-rect poll of main.js watchHit(): fast (20 ms) only while the pointer is in or near one of our windows, 120 ms elsewhere.
static bool HitStep(WindowManager& wm) {
  Timed t("hitTest"); bool near_ = false; POINT c = S().plat->cursorPos();
  for (auto& u : wm.p->wins) {
    Window& w = *u; if (w.p->destroyed || !w.p->visible || w.p->o.normal || !w.p->o.clickThrough) continue;
    double s = w.p->scale, x = (c.x - w.p->px.x) / s, y = (c.y - w.p->px.y) / s, cw = w.p->px.w / s, ch = w.p->px.h / s;
    if (x >= -160 && y >= -160 && x < cw + 160 && y < ch + 160) near_ = true;
    bool inside = false;
    if (x >= 0 && y >= 0 && x < cw && y < ch) for (auto& r : w.p->hit) if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) { inside = true; break; }
    w.setIgnoreMouse(!inside);
  }
  return near_;
}
void WmStartHitPoll(WindowManager& wm) {
  if (wm.p->hitRunning) return; wm.p->hitRunning = true;
  auto loop = std::make_shared<std::function<void()>>();
  *loop = [&wm, loop] { bool near_ = true; try { near_ = HitStep(wm); } catch (...) {} wm.p->hitTimer = wm.after(near_ ? 20 : 120, *loop); };
  (*loop)();
}
bool WmHitStep(WindowManager& wm) { return HitStep(wm); }
}  // namespace dgn
