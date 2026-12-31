#include "settings.h"
#include "core/registry.h"
#ifdef DGN_INTEGRATED
#include "core/internal.h"
#endif
#include <dwmapi.h>
#include <chrono>
#include "ui_service.h"
#include "wallcapture.h"
#include "../../wallpaper/wallpaper.h"
#include "../../platform/liquid.h"
#include "autostart/autostart.h"
#include <shellapi.h>
#include <winhttp.h>
#include <atomic>
#include <thread>
#include <algorithm>
#include <mutex>
#include "../dock/apps.h"
#include <shlobj.h>
#include <set>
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
  "islandPeek", "islandClock", "display", "hideTaskbar", "tbPrev", "dockBottom", "dockExtras", "dockFromTaskbar", "dockAll", "dockAutoHide", "dockShowFs", "dockShowMax", "uiTheme", "showMenubar", "hideFromCapture",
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

// full screen (player view): cover the whole monitor, topmost only while the window is the active one
bool g_full = false;
WINDOWPLACEMENT g_fullPrev{sizeof(WINDOWPLACEMENT)};
void SetFull(HWND h, bool on) {
  if (on == g_full) return;
  if (on) {
    MONITORINFO mi{sizeof mi};
    if (!GetWindowPlacement(h, &g_fullPrev) || !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return;
    if (IsZoomed(h)) ShowWindow(h, SW_RESTORE);
    g_full = true;
    const RECT& r = mi.rcMonitor;
    SetWindowPos(h, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
  } else {
    g_full = false;
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPlacement(h, &g_fullPrev);
  }
}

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
      if (!IsZoomed(h) && !g_full) {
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
      if (g_full) SetWindowPos(h, LOWORD(wp) != WA_INACTIVE ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      host.send("win:focus", Json::array({LOWORD(wp) != WA_INACTIVE}));
      if (LOWORD(wp) != WA_INACTIVE && g_shotAt && GetTickCount64() - g_shotAt >= 60000) LiveCapture();   // back to the front after 60 s or more
      break;
    case WM_CLOSE: SetFull(h, false); CloseSettings(); out = 0; return true;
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
  g_win->send("settings:tab", Json::array({"general"}));   // the hidden page must not keep polling media / looking up lyrics on the player tab
  ShowWindow(g_win->hwnd(), SW_HIDE);
}

// From behind a fullscreen / windowed-fullscreen program a plain SetForegroundWindow is often refused: borrow its input state (as the Dock does).
static void ForceForeground(HWND h) {
  DWORD ft = GetWindowThreadProcessId(GetForegroundWindow(), nullptr), me = GetCurrentThreadId();
  bool att = ft && ft != me && AttachThreadInput(me, ft, TRUE);
  AllowSetForegroundWindow(ASFW_ANY);
  BringWindowToTop(h); SetForegroundWindow(h); SwitchToThisWindow(h, TRUE);   // no topmost: it must not stay above everything
  if (att) AttachThreadInput(me, ft, FALSE);
}

static void FadeInSettings(HWND h, bool noshow, bool quick = false) {
  SetLayeredWindowAttributes(h, 0, 0, LWA_ALPHA);
  const int warm = quick ? 1 : 4;   // a window that has been painted before needs far less time
  ShowWindow(h, noshow ? SW_SHOWNOACTIVATE : SW_SHOW);
  if (!noshow) {
    ForceForeground(h);
    After(200, [h] { if (IsWindow(h) && IsWindowVisible(h) && !IsIconic(h) && GetForegroundWindow() != h) ForceForeground(h); });
  }
  // Let DWM finish composing the first live HostBackdropBrush frame before revealing alpha
  auto step = std::make_shared<int>(0);
  auto t = std::make_shared<int>(0);
  *t = Every(30, [h, step, t, warm] {
    if (!IsWindow(h) || !IsWindowVisible(h)) { Cancel(*t); *t = 0; return; }
    (*step)++;
    if (*step < warm) return;  // warm-up while invisible
    int idx = *step - warm + 1;
    BYTE a = (idx >= 4) ? 255 : (BYTE)(idx * 64);
    SetLayeredWindowAttributes(h, 0, a, LWA_ALPHA);
    if (a == 255) { Cancel(*t); *t = 0; }
  });
}

static void CreateSettings(bool show);
void PrewarmSettings() { if (UiService::I().app && !g_win) CreateSettings(false); }   // loaded in the background: the first open is as fast as the later ones

void OpenSettings() {
  auto& S = UiService::I(); if (!S.app) return;
  if (g_win && g_win->hwnd() && g_win->loaded()) {
    HWND h = g_win->hwnd();
    bool wasVisible = IsWindowVisible(h) && !IsIconic(h);
    if (!wasVisible) g_win->send("settings:tab", Json::array({"general"}));
    ApplySettingsBackdrop(g_win.get(), S.app->cfg.get("uiTheme"));
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    const char* noshow = getenv("DGN_NO_ACTIVATE");
    FadeInSettings(h, noshow != nullptr, true);
    return;
  }
  if (g_win && g_win->hwnd()) { g_win->onLoaded([] { After(80, [] { OpenSettings(); }); }); return; }   // clicked while still loading
  CreateSettings(true);
}

static void CreateSettings(bool show) {
  auto& S = UiService::I();
  g_win.reset();
  Display d = S.app->wm.targetDisplay(); double sc = d.scale > 0 ? d.scale : 1.0;
  HostOpts o; o.title = L"Auradesktop 控制介面"; o.style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN; o.exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_APPWINDOW; o.page = "settings.html"; o.name = "settings"; o.transparentPage = true; o.composition = true;
  int w = (int)(960 * sc), hh = (int)(680 * sc);
  o.px = {d.workArea.x + (d.workArea.w - w) / 2, d.workArea.y + (d.workArea.h - hh) / 2, w, hh};
  const char* env = getenv("DGN_SETTINGS_POS"); if (env) { int x, y; if (sscanf(env, "%d,%d", &x, &y) == 2) { o.px.x = x; o.px.y = y; } }   // tests: park it offscreen
  g_win = std::make_unique<PageHost>(o, S.ch);
  g_win->setHook([](PageHost& p, UINT m, WPARAM wp, LPARAM lp, LRESULT& res) -> bool {
    if (m != WM_DROPFILES) return Hook(p, m, wp, lp, res);
    HDROP drop = (HDROP)wp; Json paths = Json::array();
    const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT k = 0; k < n && k < 200; k++) { wchar_t f[1024]; if (DragQueryFileW(drop, k, f, 1024)) paths.push_back(U8(f)); }
    DragFinish(drop);
    p.send("wp:drop", Json::array({paths}));
    res = 0; return true;
  });
  S.add(g_win.get());
  // files dropped on this window: it is composition hosted, so the page itself never sees them; the filters let Explorer (not elevated) reach us
  for (UINT msg : {(UINT)WM_DROPFILES, (UINT)WM_COPYDATA, 0x0049u}) ChangeWindowMessageFilterEx(g_win->hwnd(), msg, MSGFLT_ALLOW, nullptr);
  DragAcceptFiles(g_win->hwnd(), TRUE);
  BOOL dark = 1; DwmSetWindowAttribute(g_win->hwnd(), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  ApplySettingsBackdrop(g_win.get(), S.app->cfg.get("uiTheme"));
  if (!show) return;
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
// lyric services that send no CORS headers, so the page cannot fetch them itself. Only these three hosts, GET, 512 KB.
namespace {
std::string LyricHttp(const std::string& url) {
  static const std::pair<const char*, const wchar_t*> kHosts[] = {{"https://music.163.com/", L"music.163.com"}, {"https://lyrics.kugou.com/", L"lyrics.kugou.com"}, {"https://c.y.qq.com/", L"c.y.qq.com"}};
  const wchar_t* host = nullptr; std::string path;
  for (auto& k : kHosts) if (url.rfind(k.first, 0) == 0) { host = k.second; path = url.substr(strlen(k.first) - 1); }
  std::string out;
  if (!host || path.size() > 2000) return out;
  for (char c : path) if ((unsigned char)c <= 32 || (unsigned char)c > 126) return out;   // the page sends it URL-encoded
  std::wstring wpath(path.begin(), path.end());
  HINTERNET ses = WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0); if (!ses) return out;
  WinHttpSetTimeouts(ses, 4000, 4000, 4000, 6000);
  HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
  HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", wpath.c_str(), nullptr, wcscmp(host, L"c.y.qq.com") ? L"https://music.163.com/" : L"https://y.qq.com/", nullptr, WINHTTP_FLAG_SECURE) : nullptr;
  if (req && WinHttpSendRequest(req, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
    char buf[8192]; DWORD got = 0;
    while (out.size() < 524288 && WinHttpReadData(req, buf, sizeof buf, &got) && got) out.append(buf, got);
  }
  if (req) WinHttpCloseHandle(req);
  if (con) WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  return out;
}
// ---------------- search box of the island: programs (the same list as the launchpad) and files from the Windows Search index,
// which is what Windows' own search looks in. Runs on a worker thread.
namespace {
std::wstring Folded(const std::string& s) { std::wstring w = W(s); if (!w.empty()) CharLowerBuffW(w.data(), (DWORD)w.size()); return w; }

// late-bound ADO call: name on obj, with up to one string argument
bool Disp(IDispatch* obj, const wchar_t* name, WORD kind, VARIANT* arg, VARIANT* out) {
  if (!obj) return false;
  DISPID id; LPOLESTR n = const_cast<LPOLESTR>(name);
  if (FAILED(obj->GetIDsOfNames(IID_NULL, &n, 1, LOCALE_USER_DEFAULT, &id))) return false;
  DISPPARAMS p{arg, nullptr, arg ? 1u : 0u, 0};
  return SUCCEEDED(obj->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, kind, &p, out, nullptr, nullptr));
}
std::wstring Column(IDispatch* rs, int i) {
  std::wstring r; VARIANT f, item, v, idx; VariantInit(&f); VariantInit(&item); VariantInit(&v); VariantInit(&idx); idx.vt = VT_I4; idx.lVal = i;
  if (Disp(rs, L"Fields", DISPATCH_PROPERTYGET, nullptr, &f) && f.vt == VT_DISPATCH && Disp(f.pdispVal, L"Item", DISPATCH_PROPERTYGET, &idx, &item) && item.vt == VT_DISPATCH &&
      Disp(item.pdispVal, L"Value", DISPATCH_PROPERTYGET, nullptr, &v) && v.vt == VT_BSTR && v.bstrVal) r = v.bstrVal;
  VariantClear(&v); VariantClear(&item); VariantClear(&f);
  return r;
}
Json SearchFiles(const std::wstring& q) {
  Json out = Json::array();
  std::wstring like;
  for (wchar_t c : q) { if (c == L'\'') like += L"''"; else if (c == L'%' || c == L'_' || c == L'[') { like += L'['; like += c; like += L']'; } else like += c; }
  CLSID cls; IDispatch* con = nullptr;
  if (FAILED(CLSIDFromProgID(L"ADODB.Connection", &cls)) || FAILED(CoCreateInstance(cls, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, (void**)&con)) || !con) return out;
  VARIANT a, res; VariantInit(&a); VariantInit(&res); a.vt = VT_BSTR; a.bstrVal = SysAllocString(L"Provider=Search.CollatorDSO;Extended Properties='Application=Windows';");
  if (Disp(con, L"Open", DISPATCH_METHOD, &a, nullptr)) {
    VariantClear(&a); a.vt = VT_BSTR;
    a.bstrVal = SysAllocString((L"SELECT TOP 24 System.ItemNameDisplay, System.ItemUrl, System.ItemType FROM SYSTEMINDEX WHERE (System.ItemNameDisplay LIKE '%" + like + L"%' OR System.FileName LIKE '%" + like + L"%' OR System.Title LIKE '%" + like + L"%') AND NOT System.ItemPathDisplay LIKE '%CrossDevice%' ORDER BY System.DateModified DESC").c_str());
    if (Disp(con, L"Execute", DISPATCH_METHOD, &a, &res) && res.vt == VT_DISPATCH) {
      std::set<std::wstring> seen;
      for (int n = 0; n < 24 && out.size() < 12; n++) {
        VARIANT eof; VariantInit(&eof);
        if (!Disp(res.pdispVal, L"EOF", DISPATCH_PROPERTYGET, nullptr, &eof) || eof.boolVal != VARIANT_FALSE) break;
        std::wstring name = Column(res.pdispVal, 0), url = Column(res.pdispVal, 1), type = Column(res.pdispVal, 2);
        if (!name.empty() && !url.empty()) {
          std::wstring path = url;
          if (path.rfind(L"file:", 0) == 0) {
            path = path.substr(5);
            for (wchar_t& c : path) if (c == L'/') c = L'\\';
          }
          // the linked phone's files appear as local ones; merely asking for their icon makes Windows pop up "Link to Windows is off"
          const bool phone = path.find(L"CrossDevice") != std::wstring::npos;
          const std::wstring key = Folded(U8(name)) + L"\n" + Folded(U8(path));
          if (!phone && seen.insert(key).second) out.push_back({{"name", U8(name)}, {"path", U8(path)}, {"folder", type == L"Directory"}});
        }
        Disp(res.pdispVal, L"MoveNext", DISPATCH_METHOD, nullptr, nullptr);
      }
    }
    Disp(con, L"Close", DISPATCH_METHOD, nullptr, nullptr);
  }
  VariantClear(&res); VariantClear(&a); con->Release();
  return out;
}
// Windows' search also lists desktop shortcuts and Store apps, which the launchpad's start-menu scan does not have
void AddDesktopAndStoreApps(std::vector<AppEntry>& all) {
  std::set<std::wstring> seen;
  for (auto& e : all) seen.insert(Folded(e.name));
  for (const KNOWNFOLDERID& id : {FOLDERID_Desktop, FOLDERID_PublicDesktop}) {
    PWSTR dir = nullptr;
    if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &dir)) || !dir) continue;
    const std::wstring base = dir; CoTaskMemFree(dir);
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((base + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) continue;
    do {
      const std::wstring file = fd.cFileName; const size_t dot = file.rfind(L'.');
      if (dot == std::wstring::npos || (_wcsicmp(file.c_str() + dot, L".lnk") && _wcsicmp(file.c_str() + dot, L".url"))) continue;
      const std::string name = U8(file.substr(0, dot));
      if (seen.insert(Folded(name)).second) all.push_back({name, U8(base + L"\\" + file), ""});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
  }
  IShellItem* folder = nullptr; IEnumShellItems* items = nullptr;
  if (SUCCEEDED(SHGetKnownFolderItem(FOLDERID_AppsFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&folder))) && folder &&
      SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items))) && items) {
    IShellItem* it = nullptr;
    while (items->Next(1, &it, nullptr) == S_OK && it) {
      PWSTR label = nullptr, aumid = nullptr;
      if (SUCCEEDED(it->GetDisplayName(SIGDN_NORMALDISPLAY, &label)) && SUCCEEDED(it->GetDisplayName(SIGDN_PARENTRELATIVEPARSING, &aumid)) && aumid && aumid[0]) {
        const std::string name = U8(label);
        if (!name.empty() && seen.insert(Folded(name)).second) all.push_back({name, "shell:AppsFolder\\" + U8(aumid), ""});
      }
      CoTaskMemFree(label); CoTaskMemFree(aumid); it->Release(); it = nullptr;
    }
  }
  if (items) items->Release();
  if (folder) folder->Release();
}
Json SearchApps(const std::wstring& q) {
  static std::mutex m; static std::vector<AppEntry> all; static ULONGLONG at = 0;
  std::lock_guard<std::mutex> l(m);
  if (all.empty() || GetTickCount64() - at > 120000) { all = ListAllApps(); AddDesktopAndStoreApps(all); at = GetTickCount64(); }
  std::vector<std::pair<int, const AppEntry*>> hit;
  for (auto& e : all) {
    const std::wstring n = Folded(e.name); const size_t i = n.find(q);
    if (i == std::wstring::npos) continue;
    hit.push_back({i == 0 ? 0 : (n[i - 1] == L' ' ? 1 : 2), &e});
  }
  std::stable_sort(hit.begin(), hit.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first < b.first : a.second->name.size() < b.second->name.size(); });
  Json out = Json::array();
  for (auto& h : hit) { if (out.size() >= 6) break; out.push_back({{"name", h.second->name}, {"target", h.second->target}, {"icon", h.second->icon.empty() ? Json() : Json(h.second->icon)}}); }
  return out;
}
Json StartApps() {   // the Start panel's "all apps": Start menu, desktop and Store apps
  std::vector<AppEntry> all = ListAllApps(); AddDesktopAndStoreApps(all);
  Json out = Json::array();
  for (auto& e : all) out.push_back({{"name", e.name}, {"target", e.target}});
  return out;
}
struct SearchJob { std::atomic<bool> done{false}; Json out; };
void PollSearch(std::shared_ptr<SearchJob> j, Reply r) {
  if (!j->done) { After(30, [j, r] { PollSearch(j, r); }); return; }
  R(r, j->out);
}
}  // namespace

struct LyricJob { std::atomic<bool> done{false}; std::string body; };
void PollLyric(std::shared_ptr<LyricJob> j, Reply r) {   // the reply must be sent from the main thread
  if (!j->done) { After(100, [j, r] { PollLyric(j, r); }); return; }
  auto parsed = Json::parse(j->body, nullptr, false);
  R(r, parsed.is_discarded() ? Json() : parsed);
}
}

// ---------------- update notice: a small themed window of its own, once per start at most
namespace {
std::unique_ptr<PageHost> g_notice;
void HideNotice() { if (g_notice && g_notice->hwnd()) ShowWindow(g_notice->hwnd(), SW_HIDE); }
// "View update": the General tab, scrolled to the update card, with the check already running.
// Waits for the page to load, then (inside the page) for the card to be wired up.
void ShowUpdateCard(int tries) {
  if (!g_win || !g_win->hwnd() || tries > 50) return;
  if (!g_win->loaded()) { After(200, [tries] { ShowUpdateCard(tries + 1); }); return; }
  g_win->eval(LR"JS((()=>{let n=0;const go=()=>{
    const tab=document.querySelector('nav button[data-p="general"]'),ver=document.getElementById('updVer'),chk=document.getElementById('updCheck');
    if(!tab||!ver||!chk||!ver.textContent){if(++n<50)setTimeout(go,100);return;}
    tab.click();document.querySelector('.upd').scrollIntoView({block:'center'});if(!chk.disabled)chk.click();};go();})())JS");
}
}
void OpenUpdateNotice(const std::string& version) {
  auto& S = UiService::I(); if (!S.app || g_notice) return;
  Display d = S.app->wm.targetDisplay(); double sc = d.scale > 0 ? d.scale : 1.0;
  HostOpts o; o.title = L"Auradesktop"; o.style = WS_POPUP | WS_CLIPCHILDREN; o.exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW; o.page = "notice.html"; o.name = "notice"; o.transparentPage = true; o.composition = true;
  const int w = (int)(380 * sc), h = (int)(180 * sc), gap = (int)(16 * sc);
  o.px = {d.workArea.x + d.workArea.w - w - gap, d.workArea.y + (int)(40 * sc), w, h};   // top right, under the menu bar
  g_notice = std::make_unique<PageHost>(o, S.ch);
  g_notice->setHook([](PageHost&, UINT m, WPARAM, LPARAM, LRESULT& out) { if (m == WM_CLOSE) { HideNotice(); out = 0; return true; } return false; });
  S.add(g_notice.get());
  DWORD round = 2;   // DWMWCP_ROUND
  DwmSetWindowAttribute(g_notice->hwnd(), 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof round);
  BOOL dark = 1; DwmSetWindowAttribute(g_notice->hwnd(), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
  ApplySettingsBackdrop(g_notice.get(), S.app->cfg.get("uiTheme"));
  g_notice->onLoaded([version] {
    std::string safe; for (char c : version) if ((c >= '0' && c <= '9') || c == '.') safe += c;
    if (!g_notice || !g_notice->hwnd()) return;
    g_notice->eval(W("show('" + safe + "')"));
    After(120, [] { if (!g_notice || !g_notice->hwnd()) return; SetLayeredWindowAttributes(g_notice->hwnd(), 0, 255, LWA_ALPHA); ShowWindow(g_notice->hwnd(), SW_SHOWNOACTIVATE); });
  });
}

void RegisterSettings(App& app) {
  auto& S = UiService::I(); S.app = &app; auto& C = S.ch;
  C.on("notice:do", [](PageHost*, const Json& a, Reply) {
    HideNotice();
    if (a.size() >= 2 && a[1].is_boolean() && a[1].get<bool>()) UiService::I().app->cfg.set("updateNotice", false);
    if (a.size() && a[0] == Json("view")) { OpenSettings(); After(150, [] { ShowUpdateCard(0); }); }
  }, false, false);
  C.on("cfg:all", [](PageHost*, const Json&, Reply r) { R(r, AllConfig(UiService::I().app->cfg)); });
  C.on("cfg:get", [](PageHost*, const Json& a, Reply r) { R(r, a.size() && a[0].is_string() ? UiService::I().app->cfg.get(a[0].get<std::string>()) : Json()); });
  C.on("cfg:set", [](PageHost*, const Json& a, Reply r) { if (a.size() >= 2 && a[0].is_string()) UiService::I().app->cfg.set(a[0].get<std::string>(), a[1]); R(r, true); });
  C.on("displays", [](PageHost*, const Json&, Reply r) {
    auto modelOf = [](HMONITOR mon) -> std::string {
      if (!mon) return "";
      MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
      if (!GetMonitorInfoW(mon, &mi)) return "";
      UINT32 np = 0, nm = 0;
      if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np) return "";
      std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
      std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
      if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) return "";
      for (UINT32 i = 0; i < np; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof(src);
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
        if (_wcsicmp(src.viewGdiDeviceName, mi.szDevice) != 0) continue;
        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt.header.size = sizeof(tgt);
        tgt.header.adapterId = paths[i].targetInfo.adapterId;
        tgt.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS && tgt.monitorFriendlyDeviceName[0]) {
          std::wstring ws(tgt.monitorFriendlyDeviceName);
          int n = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
          if (n > 0) { std::string out(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), out.data(), n, nullptr, nullptr); return out; }
        }
        break;
      }
      return "";
    };
    Json l = Json::array(); auto ds = UiService::I().app->wm.displays(); int i = 0;
    for (auto& d : ds) {
      ++i; std::string m = modelOf(d.mon); char b[256];
      if (!m.empty()) snprintf(b, sizeof b, "螢幕 %d · %s（%d×%d）%s", i, m.c_str(), d.bounds.w, d.bounds.h, d.primary ? " · 主要" : "");
      else snprintf(b, sizeof b, "螢幕 %d（%d×%d）%s", i, d.bounds.w, d.bounds.h, d.primary ? " · 主要" : "");
      l.push_back({{"id", d.id}, {"label", b}});
    }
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
    else if (act == "max") { if (g_full) SetFull(h, false); else ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE); }
    else if (act == "fs1") SetFull(h, true);
    else if (act == "fs0") SetFull(h, false);
    else if (act == "close") { SetFull(h, false); CloseSettings(); }
  }, false, false);
  C.on("search:query", [](PageHost*, const Json& a, Reply r) {
    if (!a.size() || !a[0].is_string()) { R(r, Json()); return; }
    auto j = std::make_shared<SearchJob>(); const std::string q = a[0].get<std::string>().substr(0, 100);
    std::thread([j, q] {
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      try { const std::wstring f = Folded(q); if (!f.empty()) j->out = {{"apps", SearchApps(f)}, {"files", SearchFiles(W(q))}}; } catch (...) {}
      CoUninitialize(); j->done = true;
    }).detach();
    PollSearch(j, r); });
  C.on("start:apps", [](PageHost*, const Json&, Reply r) {
    auto j = std::make_shared<SearchJob>();
    std::thread([j] {
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      try { j->out = StartApps(); } catch (...) {}
      CoUninitialize(); j->done = true;
    }).detach();
    PollSearch(j, r); });
  C.on("lyrics:get", [](PageHost*, const Json& a, Reply r) {
    if (!a.size() || !a[0].is_string()) { R(r, Json()); return; }
    auto j = std::make_shared<LyricJob>(); std::string url = a[0].get<std::string>();
    std::thread([j, url] { j->body = LyricHttp(url); j->done = true; }).detach();
    PollLyric(j, r); });
  C.on("dbg:log", [](PageHost*, const Json& a, Reply) { Log::d("page: %s", a.size() && a[0].is_string() ? a[0].get<std::string>().c_str() : ""); }, false, false);
  // liquid glass: a native live pane under the whole window and its cards (see platform/liquid.h)
  C.on("lg:panes", [](PageHost* from, const Json& a, Reply) {
    if (!from || !from->hwnd()) return;
    std::vector<LiquidRect> panes;
    if (a.is_array() && !a.empty() && a[0].is_array())
      for (auto& p : a[0]) panes.push_back({p.value("l", 0.f), p.value("t", 0.f), p.value("w", 0.f), p.value("h", 0.f), p.value("r", 0.f), p.value("v", -1.f), p.value("b", 0.f)});
    if (!panes.empty() && from->backdrop() != 0) from->setBackdrop(0);   // the system blur layer would cover the glass
    if (panes.empty()) ApplySettingsBackdrop(from, UiService::I().app->cfg.get("uiTheme"));
    LiquidPanes(from->hwnd(), panes, a.is_array() && a.size() > 1 && a[1].is_boolean() && a[1].get<bool>());
  }, false, false);
  C.on("wall:get", [](PageHost* from, const Json&, Reply r) {   // the wallpaper picture + where this window sits on its display (css px of that display)
    if (!from || !from->hwnd()) { R(r, Json()); return; }
    HWND h = from->hwnd(); Display d = DisplayOf(h); double sc = d.scale > 0 ? d.scale : 1.0;
    POINT o{0, 0}; ClientToScreen(h, &o);
    std::string url; auto it = g_liveShots.find(d.id);
    // our own photo wallpaper is what is really on the desktop: it comes before any capture or the Windows picture
    const std::wstring photo = GetHooks().livePhotoPath ? GetHooks().livePhotoPath() : std::wstring();
    if (!photo.empty() && photo != L"*") url = WallpaperService::DataUrlOfFile(photo);
    if (!url.empty()) {} else if (from == g_win.get() && it != g_liveShots.end()) url = it->second; else if (GetDeps().wallpaperUrl) url = GetDeps().wallpaperUrl(d.id, std::min(d.bounds.w, 3840));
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
