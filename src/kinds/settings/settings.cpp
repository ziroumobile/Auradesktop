#include "settings.h"
#include "core/registry.h"
#ifdef DGN_INTEGRATED
#include "core/internal.h"
#endif
#include <dwmapi.h>
#include <chrono>
#include "ui_service.h"
#include "wallcapture.h"
#include "autostart/autostart.h"
#include <shellapi.h>
#pragma comment(lib, "dwmapi.lib")
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace dgn {
void RegisterUpdateChannels(Channels& C);
static void ApplySettingsBackdrop(PageHost* ph, const Json& theme) {
  if (!ph || !ph->hwnd()) return;
  std::string t = theme.is_string() ? theme.get<std::string>() : "dark";
  int mode = (t == "gaussian") ? 2 : (t == "glass-white") ? 3 : (t == "glass") ? 1 : 0;
  ph->setBackdrop(mode);
}
namespace {
std::unique_ptr<PageHost> g_win;
SettingsHooks g_hooks;
int g_guardTimer = 0, g_moveTimer = 0, g_wallTimer = 0, g_hashLast = 0;
std::map<int64_t, std::string> g_liveShots;      // live wallpaper: physical-size capture per display
ULONGLONG g_shotAt = 0, g_moveAt = 0; bool g_shotBusy = false;
int64_t g_lastDispId = 0;
size_t g_wallHash = 0;
bool IsGlassTheme(const Json& v) { return v == Json("glass") || v == Json("glass-white") || v == Json("gaussian"); }

const char* kKeys[] = {"pinned", "todos", "countdowns", "taskbar", "taskbarColor", "taskbarAlpha", "dockSize", "dockMagnify", "dockRunning", "dockPreview", "widgetCards", "widgetsSide",
  "islandPeek", "islandClock", "display", "hideTaskbar", "tbPrev", "dockBottom", "dockExtras", "dockFromTaskbar", "dockAll", "dockAutoHide", "uiTheme", "showMenubar", "hideFromCapture",
  "menubarHideMax", "menubarSafe", "menubarClear", "showWidgets", "showDock", "showIsland", "runAsAdmin", "adminAutostart", "capturableV1"};

template <class C> Json AllConfig(C& c) {
  if constexpr (requires { c.all(); }) return c.all();           // step 1 may offer the whole object
  else { Json o = Json::object(); for (auto k : kKeys) { Json v = c.get(k); if (!v.is_null()) o[k] = v; } return o; }
}

Display DisplayOf(HWND h) {
  auto ds = UiService::I().app->wm.displays(); HMONITOR m = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
  for (auto& d : ds) if (d.mon == m) return d;
  for (auto& d : ds) if (d.primary) return d;
  return ds.empty() ? Display{1, {0, 0, 1920, 1080}, {0, 0, 1920, 1040}, 1.0, true, nullptr} : ds[0];
}
UINT DpiOf(HWND h) { UINT d = GetDpiForWindow(h); return d ? d : 96; }

void SendWallMove(bool = false) { /* live DWM glass needs zero screenshot/move IPC */ }
void PushWallChanged() { if (g_win) g_win->send("wall:changed", Json::array()); }
void LiveCapture() { /* live DWM glass needs zero screen capture */ }

LRESULT Hook(PageHost& host, UINT m, WPARAM wp, LPARAM lp, LRESULT& out) {
  HWND h = host.hwnd();
  switch (m) {
    case WM_NCCALCSIZE:
      if (wp == TRUE) {
        if (IsZoomed(h)) {
          auto* p = (NCCALCSIZE_PARAMS*)lp;
          UINT dpi = DpiOf(h);
          int pad = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
          p->rgrc[0].left += pad; p->rgrc[0].top += pad;
          p->rgrc[0].right -= pad; p->rgrc[0].bottom -= pad;
        }
        out = 0; return true;
      }
      break;
    case WM_NCHITTEST: {
      if (!IsZoomed(h)) {
        RECT rc{}; GetWindowRect(h, &rc);
        POINT pt{(short)LOWORD(lp), (short)HIWORD(lp)};
        const int b = 7;
        bool L = pt.x < rc.left + b, R = pt.x >= rc.right - b, T = pt.y < rc.top + b, B = pt.y >= rc.bottom - b;
        if (T && L) { out = HTTOPLEFT; return true; }
        if (T && R) { out = HTTOPRIGHT; return true; }
        if (B && L) { out = HTBOTTOMLEFT; return true; }
        if (B && R) { out = HTBOTTOMRIGHT; return true; }
        if (L) { out = HTLEFT; return true; }
        if (R) { out = HTRIGHT; return true; }
        if (T) { out = HTTOP; return true; }
        if (B) { out = HTBOTTOM; return true; }
      }
      break;
    }
    case WM_GETMINMAXINFO: { auto* mi = (MINMAXINFO*)lp; double s = DpiOf(h) / 96.0; mi->ptMinTrackSize = {(LONG)(760 * s), (LONG)(520 * s)}; mi->ptMaxTrackSize = {8192, 8192}; out = 0; return true; }
    case WM_MOVE: SendWallMove(false); break;
    case WM_SIZE:
      SendWallMove(false);
      if (wp == SIZE_MAXIMIZED) {
        if (g_hooks.onMaximise) g_hooks.onMaximise();
        Cancel(g_guardTimer); g_guardTimer = After(g_hooks.guardDelayMs, [] { g_guardTimer = 0; RunSettingsGuard(); });   // the bar tucks for it; if it still would not, move below
      }
      break;
    case WM_EXITSIZEMOVE: SendWallMove(true); break;
    case WM_ACTIVATE:
      host.send("win:focus", Json::array({LOWORD(wp) != WA_INACTIVE}));
      if (LOWORD(wp) != WA_INACTIVE && g_shotAt && GetTickCount64() - g_shotAt >= 60000) LiveCapture();   // back to the front after 60 s or more
      break;
    case WM_CLOSE: CloseSettings(); out = 0; return true;
  }
  return false;
}
}  // namespace

SettingsHooks& GetSettingsHooks() { return g_hooks; }
PageHost* SettingsHost() { return g_win.get(); }
bool SettingsOpen() { return g_win && g_win->hwnd(); }
HWND SettingsHwnd() { if (!SettingsOpen()) return nullptr; HWND h = g_win->hwnd(); return IsWindowVisible(h) && !IsIconic(h) ? h : nullptr; }
void NotifyWallpaperChanged() { PushWallChanged(); }

void CloseSettings() {
  if (!g_win || !g_win->hwnd()) return;
  Cancel(g_guardTimer); Cancel(g_moveTimer); Cancel(g_wallTimer); g_guardTimer = g_moveTimer = g_wallTimer = 0;
  // Hide instead of destroying WebView2 so reopening Settings is instant with zero blank glass flash
  ShowWindow(g_win->hwnd(), SW_HIDE);
}

static void FadeInSettings(HWND h, bool noshow) {
  SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA);
  ShowWindow(h, noshow ? SW_SHOWNOACTIVATE : SW_SHOW);
  if (!noshow) SetForegroundWindow(h);
  // Let DWM finish composing the first live HostBackdropBrush frame before revealing alpha
  auto step = std::make_shared<int>(0);
  auto t = std::make_shared<int>(0);
  *t = Every(30, [h, step, t] {
    if (!IsWindow(h) || !IsWindowVisible(h)) { Cancel(*t); *t = 0; return; }
    (*step)++;
    if (*step < 4) return;  // ~120ms warm-up while invisible
    int idx = *step - 3;
    BYTE a = (idx >= 4) ? 255 : (BYTE)(idx * 64);
    SetLayeredWindowAttributes(h, 0, a, LWA_ALPHA);
    if (a == 255) { Cancel(*t); *t = 0; }
  });
}

void OpenSettings() {
  auto& S = UiService::I(); if (!S.app) return;
  if (g_win && g_win->hwnd()) {
    HWND h = g_win->hwnd();
    bool wasVisible = IsWindowVisible(h) && !IsIconic(h);
    if (!wasVisible) g_win->send("settings:tab", Json::array({"general"}));
    ApplySettingsBackdrop(g_win.get(), S.app->cfg.get("uiTheme"));
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    const char* noshow = getenv("DGN_NO_ACTIVATE");
    FadeInSettings(h, noshow != nullptr);
    return;
  }
  g_win.reset();
  Display d = S.app->wm.targetDisplay(); double sc = d.scale > 0 ? d.scale : 1.0;
  HostOpts o; o.title = L"Auradesktop 控制介面"; o.style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN; o.exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_APPWINDOW; o.page = "settings.html"; o.name = "settings"; o.transparentPage = true; o.composition = true;
  int w = (int)(960 * sc), hh = (int)(680 * sc);
  o.px = {d.workArea.x + (d.workArea.w - w) / 2, d.workArea.y + (d.workArea.h - hh) / 2, w, hh};
  const char* env = getenv("DGN_SETTINGS_POS"); if (env) { int x, y; if (sscanf(env, "%d,%d", &x, &y) == 2) { o.px.x = x; o.px.y = y; } }   // tests: park it offscreen
  g_win = std::make_unique<PageHost>(o, S.ch);
  g_win->setHook(Hook); S.add(g_win.get());
  BOOL dark = 1; DwmSetWindowAttribute(g_win->hwnd(), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  ApplySettingsBackdrop(g_win.get(), S.app->cfg.get("uiTheme"));
  auto reveal = std::make_shared<std::function<void()>>();
  auto shown = std::make_shared<bool>(false);
  *reveal = [shown] {
    if (*shown || !g_win || !g_win->hwnd()) return;
    *shown = true;
    g_lastDispId = DisplayOf(g_win->hwnd()).id;
    ApplySettingsBackdrop(g_win.get(), UiService::I().app->cfg.get("uiTheme"));
    const char* noshow = getenv("DGN_NO_ACTIVATE");
    FadeInSettings(g_win->hwnd(), noshow != nullptr);
  };
  // Wait for WebView2 page load + short settle so glass and content appear together in one crisp frame
  g_win->onLoaded([reveal] { After(80, [reveal] { (*reveal)(); }); });
  After(1500, [reveal] { (*reveal)(); });  // safety fallback
}

// ---------------- settingsGuard
GuardOut GuardDecide(const GuardIn& in) {
  if (!in.maximised || !in.showMenubar) return {false, {}};
  int below = in.displayBounds.y + in.barPx;
  if (in.barTucked || in.win.y >= below) return {false, {}};
  int y = std::max(in.workArea.y, below);
  return {true, {in.workArea.x, y, in.workArea.w, in.workArea.y + in.workArea.h - y}};
}
bool RunGuardOn(IGuardWindow& w) {
  auto& S = UiService::I(); if (!S.app || !w.zoomed()) return false;
  Display d = w.display(); Rect fr = w.frame();
  GuardIn in{fr, d.bounds, d.workArea, true, S.app->cfg.get("showMenubar") == Json(true), false, (int)std::lround(g_hooks.menubarHeightDip * d.scale)};
  in.barTucked = g_hooks.barTuckedOn ? g_hooks.barTuckedOn(d) : S.app->plat.maximisedFrontOn(d.id);
  auto o = GuardDecide(in); if (!o.act) return false;
  w.restoreAndPlace(o.bounds); Log::d("settings maximised under the menu bar: moved below it"); return true;
}
namespace {
struct RealGuardWindow : IGuardWindow {
  HWND h;
  explicit RealGuardWindow(HWND x) : h(x) {}
  bool zoomed() override { return IsZoomed(h); }
  Rect frame() override { RECT fb{}; if (FAILED(DwmGetWindowAttribute(h, 9 /*DWMWA_EXTENDED_FRAME_BOUNDS*/, &fb, sizeof fb))) GetWindowRect(h, &fb); return {fb.left, fb.top, fb.right - fb.left, fb.bottom - fb.top}; }
  Display display() override { return DisplayOf(h); }
  void restoreAndPlace(Rect r) override { ShowWindow(h, SW_RESTORE); SetWindowPos(h, nullptr, r.x, r.y, r.w, r.h, SWP_NOZORDER | SWP_NOACTIVATE); }
};
}
bool RunSettingsGuard() { if (!g_win || !g_win->hwnd()) return false; RealGuardWindow w(g_win->hwnd()); return RunGuardOn(w); }

// ---------------- channels + registration
void RegisterSettings(App& app) {
  auto& S = UiService::I(); S.app = &app; auto& C = S.ch;
  C.on("cfg:all", [](PageHost*, const Json&, Reply r) { R(r, AllConfig(UiService::I().app->cfg)); });
  C.on("cfg:get", [](PageHost*, const Json& a, Reply r) { R(r, a.size() && a[0].is_string() ? UiService::I().app->cfg.get(a[0].get<std::string>()) : Json()); });
  C.on("cfg:set", [](PageHost*, const Json& a, Reply r) { if (a.size() >= 2 && a[0].is_string()) UiService::I().app->cfg.set(a[0].get<std::string>(), a[1]); R(r, true); });
  C.on("displays", [](PageHost*, const Json&, Reply r) {
    Json l = Json::array(); auto ds = UiService::I().app->wm.displays(); int i = 0;
    for (auto& d : ds) { ++i; char b[160]; snprintf(b, sizeof b, "螢幕 %d（%d×%d）%s", i, d.bounds.w, d.bounds.h, d.primary ? " · 主要" : ""); l.push_back({{"id", d.id}, {"label", b}}); }
    R(r, l); });
  C.on("autostart:get", [](PageHost*, const Json&, Reply r) { auto& d = GetDeps(); R(r, d.getAutostart ? d.getAutostart() : false); });
  C.on("autostart:set", [](PageHost*, const Json& a, Reply r) { auto& d = GetDeps(); R(r, d.setAutostart ? d.setAutostart(a.size() && a[0].get<bool>()) : false); });
  C.on("admin:get", [](PageHost*, const Json&, Reply r) { auto& d = GetDeps(); R(r, Json{{"on", d.getRunAsAdmin ? d.getRunAsAdmin() : false}, {"elevated", d.isElevated ? d.isElevated() : false}}); });
  C.on("admin:set", [](PageHost*, const Json& a, Reply r) {
    auto& d = GetDeps(); bool on = a.size() && a[0].is_boolean() && a[0].get<bool>(); bool ok = d.setRunAsAdmin ? d.setRunAsAdmin(on) : false;
    if (ok) {
      auto rl = autostart::TakeRelaunch();
      if (rl == autostart::Relaunch::ViaTask || rl == autostart::Relaunch::Plain) {
        auto& hk = GetHooks();
        if (hk.prepareHandover) { try { hk.prepareHandover(); } catch (...) {} }
        DWORD pid = GetCurrentProcessId();
        std::wstring ps;
        if (rl == autostart::Relaunch::ViaTask) {
          ps = L"-NoProfile -WindowStyle Hidden -Command \"Wait-Process -Id " + std::to_wstring(pid) +
               L" -Timeout 15 -ErrorAction SilentlyContinue; Start-Sleep -Milliseconds 300; schtasks.exe /run /tn 'Auradesktop'\"";
        } else {
          wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
          ps = L"-NoProfile -WindowStyle Hidden -Command \"Wait-Process -Id " + std::to_wstring(pid) +
               L" -Timeout 15 -ErrorAction SilentlyContinue; Start-Sleep -Milliseconds 300; Start-Process -FilePath 'explorer.exe' -ArgumentList '" + std::wstring(exe) + L"'\"";
        }
        ShellExecuteW(nullptr, L"open", L"powershell.exe", ps.c_str(), nullptr, SW_HIDE);
        R(r, Json{{"ok", true}, {"relaunching", true}});
        After(120, [] { auto& h2 = GetHooks(); if (h2.quit) h2.quit(); else PostQuitMessage(0); });
        return;
      }
      R(r, Json{{"ok", true}});
    }
    else R(r, Json{{"ok", false}, {"msg", on ? "沒有建立成功（可能在 Windows 的權限確認視窗按了「否」）。" : "沒有移除成功（可能在 Windows 的權限確認視窗按了「否」）。"}}); });
  C.on("settings:open", [](PageHost*, const Json&, Reply) { OpenSettings(); }, false);
  C.on("settings:win", [](PageHost* from, const Json& a, Reply) {
    if (!from || !from->hwnd() || !a.size() || !a[0].is_string()) return;
    HWND h = from->hwnd(); std::string act = a[0].get<std::string>();
    if (act == "drag") { ReleaseCapture(); SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, 0); }
    else if (act == "min") ShowWindow(h, SW_MINIMIZE);
    else if (act == "max") ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE);
    else if (act == "close") CloseSettings();
  }, false, false);
  C.on("dbg:log", [](PageHost*, const Json& a, Reply) { Log::d("page: %s", a.size() && a[0].is_string() ? a[0].get<std::string>().c_str() : ""); }, false, false);
  C.on("wall:get", [](PageHost* from, const Json&, Reply r) {   // the wallpaper picture + where this window sits on its display (css px of that display)
    if (!from || !from->hwnd()) { R(r, Json()); return; }
    HWND h = from->hwnd(); Display d = DisplayOf(h); double sc = d.scale > 0 ? d.scale : 1.0;
    POINT o{0, 0}; ClientToScreen(h, &o);
    std::string url; auto it = g_liveShots.find(d.id);
    if (from == g_win.get() && it != g_liveShots.end()) url = it->second; else if (GetDeps().wallpaperUrl) url = GetDeps().wallpaperUrl(d.id, std::min(d.bounds.w, 3840));
    if (url.empty()) { R(r, Json()); return; }
    R(r, Json{{"url", url}, {"pw", d.bounds.w}, {"dx", d.bounds.x / sc}, {"dy", d.bounds.y / sc}, {"dw", d.bounds.w / sc}, {"dh", d.bounds.h / sc}, {"wx", o.x / sc}, {"wy", o.y / sc}}); }, true, false);
  C.on("launch", [](PageHost*, const Json& a, Reply) { if (a.size() && a[0].is_string() && GetDeps().launch) GetDeps().launch(a[0].get<std::string>()); }, false, false);
  if (!S.cfgHooked) {   // one propagation point for every config change, from any origin: every other window and the settings page itself
    S.cfgHooked = true;
    app.cfg.onChange([](const std::string& k, const Json& v) {
      auto& S2 = UiService::I(); Json args = Json::array({k, v});
#ifndef DGN_INTEGRATED
      S2.app->bridge.broadcastAll("cfg:changed", args);
#endif
      S2.pushAll("cfg:changed", args);
      if (k == "uiTheme" && g_win && g_win->hwnd()) ApplySettingsBackdrop(g_win.get(), v);
    });
  }
  auto& hk = GetHooks();
  hk.openSettings = OpenSettings;
  hk.settingsHwnd = SettingsHwnd;
  hk.autostartGet = [] { auto& d = GetDeps(); return d.getAutostart ? d.getAutostart() : false; };
  hk.autostartSet = [](bool v) { auto& d = GetDeps(); if (d.setAutostart) d.setAutostart(v); };
#ifdef DGN_INTEGRATED
  S.ch.fallback = [&app](PageHost*, const std::string& ch, const Json& args, Reply reply) {
    return BridgeCall(app.bridge, ch, args, std::move(reply));
  };
#endif
  RegisterUpdateChannels(C);
  C.exportTo(app.bridge);
}
}  // namespace dgn
DGN_REGISTER(settings, dgn::RegisterSettings);
