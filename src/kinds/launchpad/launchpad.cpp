#include "launchpad.h"
#include <dwmapi.h>
#include "core/registry.h"
#include "../settings/ui_service.h"
#pragma comment(lib, "dwmapi.lib")

namespace dgn {
namespace {
std::unique_ptr<PageHost> g_lp; LaunchpadTimings g_t;
int g_dieTimer = 0, g_dog = 0; ULONGLONG g_openedAt = 0; bool g_visible = false, g_wantShow = false;

struct ACCENT { int state, flags; unsigned color; int anim; };
struct WCA { int attr; void* data; ULONG size; };

void ApplyLpBackdrop(HWND h) {
  if (!h) return;
  auto& S = UiService::I();
  std::string t = S.app ? S.app->cfg.getStr("uiTheme", "dark") : "dark";
  int round = 1; DwmSetWindowAttribute(h, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, 4);
  int dark = 1; DwmSetWindowAttribute(h, 20, &dark, 4);
  MARGINS m{-1, -1, -1, -1}; DwmExtendFrameIntoClientArea(h, &m);
  // Follow the 4 Auradesktop themes: dark=0 (none), glass=1 (clear), gaussian=2 (acrylic), glass-white=3 (acrylic clear)
  int type = (t == "gaussian") ? 3 /*TRANSIENTWINDOW acrylic*/ : (t == "glass-white") ? 3 : (t == "glass") ? 2 /*MAINWINDOW mica*/ : 1 /*NONE*/;
  if (FAILED(DwmSetWindowAttribute(h, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &type, 4))) {
    using F = BOOL(WINAPI*)(HWND, WCA*); auto f = (F)GetProcAddress(GetModuleHandleW(L"user32"), "SetWindowCompositionAttribute");
    if (f) { ACCENT a{t == "dark" ? 0 : 4 /*ACRYLICBLURBEHIND*/, 0, t == "dark" ? 0u : 0x01000000u, 0}; WCA d{19, &a, sizeof a}; f(h, &d); }
  }
}
bool Focused() { if (!g_lp) return false; return g_t.isFocused ? g_t.isFocused(g_lp->hwnd()) : GetForegroundWindow() == g_lp->hwnd(); }
void Hide() { if (g_lp && g_lp->hwnd()) { ShowWindow(g_lp->hwnd(), SW_HIDE); } g_visible = false; }

void ScheduleDie() {
  // Keep WebView2 warm while hidden (instant open, zero cold-start delay; idle hidden page uses no GPU frames)
  Cancel(g_dieTimer);
  g_dieTimer = 0;
}
void StartDog() {
  if (g_dog) return;
  g_dog = Every(g_t.watchdogMs, [] {   // a launchpad left on screen without focus is an empty grey sheet over everything
    if (g_lp && g_visible && !Focused() && GetTickCount64() - g_openedAt > (ULONGLONG)g_t.noFocusMs) { Log::d("launchpad left open without focus: hidden"); Hide(); ScheduleDie(); }
  });
}
LRESULT Hook(PageHost&, UINT m, WPARAM wp, LPARAM, LRESULT& out) {
  if (m == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE && g_visible && GetTickCount64() - g_openedAt > (ULONGLONG)g_t.blurGraceMs) CloseLaunchpad();   // click outside / alt-tab
  if (m == WM_MOUSEACTIVATE) { out = MA_ACTIVATE; return true; }
  return false;
}
void Create() {
  auto& S = UiService::I();
  HostOpts o; o.title = L"Auradesktop 啟動台"; o.style = WS_POPUP; o.exStyle = WS_EX_TOOLWINDOW; o.topmost = true; o.transparentPage = true; o.page = "launchpad.html"; o.name = "launchpad";
  Display d = S.app->wm.primaryDisplay(); o.px = d.bounds;
  g_lp = std::make_unique<PageHost>(o, S.ch); g_lp->setHook(Hook); S.add(g_lp.get());
  ApplyLpBackdrop(g_lp->hwnd());
}
}  // namespace

LaunchpadTimings& GetLaunchpadTimings() { return g_t; }
PageHost* LaunchpadHost() { return g_lp.get(); }
bool LaunchpadVisible() { return g_lp && g_visible; }
bool LaunchpadExists() { return g_lp != nullptr; }

void OpenLaunchpad() {
  auto& S = UiService::I(); if (!S.app) return;
  if (S.app->cfg.get("launchpadEnabled") == Json(false)) return;
  if (g_visible) { CloseLaunchpad(); return; }
  if (!g_lp) Create();
  Cancel(g_dieTimer); g_dieTimer = 0;
  POINT cur = GetDeps().cursor ? GetDeps().cursor() : POINT{0, 0}; Display d = S.app->wm.primaryDisplay();
  for (auto& x : S.app->wm.displays()) if (cur.x >= x.bounds.x && cur.x < x.bounds.x + x.bounds.w && cur.y >= x.bounds.y && cur.y < x.bounds.y + x.bounds.h) d = x;
  g_openedAt = GetTickCount64(); g_wantShow = true;
  HWND h = g_lp->hwnd(); SetWindowPos(h, HWND_TOPMOST, d.bounds.x, d.bounds.y, d.bounds.w, d.bounds.h, SWP_NOACTIVATE);
  g_lp->onLoaded([h] {
    if (!g_lp || g_lp->hwnd() != h || !g_wantShow) return;
    g_wantShow = false; g_openedAt = GetTickCount64(); g_visible = true;
    ApplyLpBackdrop(h);
    std::string th = UiService::I().app ? UiService::I().app->cfg.getStr("uiTheme", "dark") : "dark";
    ShowWindow(h, SW_SHOW); SetForegroundWindow(h); g_lp->focusPage(); g_lp->send("launchpad:show", th); StartDog();
  });
}
void CloseLaunchpad() {
  if (g_lp && g_visible) g_lp->send("launchpad:hide", Json::array());
  else g_wantShow = false;
}

void RegisterLaunchpad(App& app) {
  auto& S = UiService::I(); S.app = &app; auto& C = S.ch;
  C.on("launchpad", [](PageHost*, const Json& a, Reply) {
    bool open = a.size() && a[0].is_boolean() && a[0].get<bool>();
    if (open) { if (g_visible) CloseLaunchpad(); else OpenLaunchpad(); } else CloseLaunchpad(); }, false);
  C.on("launchpad:done", [](PageHost*, const Json&, Reply) { if (g_lp) { Hide(); ScheduleDie(); } }, false);
  C.on("apps", [](PageHost*, const Json&, Reply r) { auto& d = GetDeps(); R(r, d.listApps ? d.listApps() : Json::array()); });
  auto& hk = GetHooks();
  hk.openLaunchpad = OpenLaunchpad;
  hk.launchpadVisible = LaunchpadVisible;
  app.cfg.onChange([](const std::string& k, const Json&) {
    if (k == "uiTheme" && g_lp && g_lp->hwnd()) ApplyLpBackdrop(g_lp->hwnd());
  });
  C.exportTo(app.bridge);
}
}  // namespace dgn
// Launchpad is switched off: it is not registered, so nothing can open it. To bring it back, restore the next line.
// DGN_REGISTER(launchpad, dgn::RegisterLaunchpad);
