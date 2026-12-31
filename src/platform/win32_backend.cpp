// Win32 implementation of PlatformBackend (port of the koffi calls in winutil.js).
#include <thread>
#include "../core/internal.h"
#include <dwmapi.h>
#include <shlobj.h>
#include <map>
#include <regex>
#include <set>

namespace dgn {
namespace {
std::map<DWORD, std::wstring> g_exeCache;
std::wstring ExeOfPid(DWORD pid) {
  if (g_exeCache.size() > 300) g_exeCache.clear();               // pids get reused
  auto it = g_exeCache.find(pid); if (it != g_exeCache.end()) return it->second;
  std::wstring out;
  if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
    wchar_t b[1040]; DWORD n = 1040; if (QueryFullProcessImageNameW(h, 0, b, &n)) out.assign(b, n); CloseHandle(h);
  }
  g_exeCache[pid] = out; return out;
}
Rect R(const RECT& r) { return Rect{r.left, r.top, r.right - r.left, r.bottom - r.top}; }
std::wstring Cls(HWND h) { wchar_t b[128]; int n = GetClassNameW(h, b, 128); return std::wstring(b, n > 0 ? n : 0); }
std::wstring Title(HWND h) { wchar_t b[512]; int n = GetWindowTextW(h, b, 512); return std::wstring(b, n > 0 ? n : 0); }

APPBARDATA Abd(LPARAM lp = 0) {
  APPBARDATA d{}; d.cbSize = sizeof d; d.hWnd = FindWindowW(L"Shell_TrayWnd", nullptr); d.uEdge = ABE_BOTTOM; d.lParam = lp; return d;
}
std::vector<HWND> Taskbars() {
  std::vector<HWND> l; if (HWND m = FindWindowW(L"Shell_TrayWnd", nullptr)) l.push_back(m);
  HWND h = nullptr; while ((h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr))) l.push_back(h);
  return l;
}

struct Win32Backend : PlatformBackend {
  std::set<HWND> appbars;
  std::vector<RawWin> rawWindows() override {
    std::vector<RawWin> out;
    struct Ctx { std::vector<RawWin>* o; } c{&out};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
      auto* o = reinterpret_cast<Ctx*>(lp)->o;
      if (!IsWindowVisible(h)) return TRUE;
      RawWin r; r.h = h; r.visible = true; r.iconic = IsIconic(h) != 0;
      r.exStyle = (uint32_t)GetWindowLongW(h, GWL_EXSTYLE); r.style = (uint32_t)GetWindowLongW(h, GWL_STYLE);
      if (r.iconic) return TRUE;
      if (r.exStyle & WS_EX_LAYERED) { COLORREF k; BYTE a = 255; DWORD f = 0; if (GetLayeredWindowAttributes(h, &k, &a, &f) && (f & LWA_ALPHA) && a == 0) r.layeredAlphaZero = true; }
      DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, sizeof cl); r.cloaked = cl != 0;
      GetWindowThreadProcessId(h, (DWORD*)&r.pid); r.owned = GetWindow(h, GW_OWNER) != nullptr; r.cls = Cls(h);
      RECT rc; if (!GetWindowRect(h, &rc)) return TRUE; r.rc = R(rc); r.max = IsZoomed(h) != 0;
      r.mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{sizeof mi}; if (GetMonitorInfoW(r.mon, &mi)) r.monRect = R(mi.rcMonitor);
      r.exe = ExeOfPid(r.pid);
      o->push_back(std::move(r)); return TRUE;
    }, reinterpret_cast<LPARAM>(&c));
    return out;
  }
  FgSnapshot foreground() override {
    FgSnapshot s; HWND h = GetForegroundWindow(); if (!h) return s;
    s.have = true; s.h = h; DWORD pid = 0; GetWindowThreadProcessId(h, &pid); s.pid = pid; s.exe = ExeOfPid(pid); s.title = Title(h); s.cls = Cls(h);
    RECT rc; if (GetWindowRect(h, &rc)) s.rc = R(rc);
    s.maximized = IsZoomed(h) && s.cls != L"Progman" && s.cls != L"WorkerW" && s.cls != L"Shell_TrayWnd" && s.cls != L"Shell_SecondaryTrayWnd";
    LONG_PTR st = GetWindowLongPtrW(h, GWL_STYLE); s.frameless = (st & WS_CAPTION) != WS_CAPTION && !(st & WS_THICKFRAME);
    return s;
  }
  bool fullscreenBusy() override { QUERY_USER_NOTIFICATION_STATE st; return SUCCEEDED(SHQueryUserNotificationState(&st)) && st >= QUNS_BUSY && st <= QUNS_PRESENTATION_MODE; }
  HMONITOR monitorAt(int x, int y) override { return MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTONEAREST); }
  POINT cursor() override { POINT p{0, 0}; GetCursorPos(&p); return p; }
  bool leftDown() override { return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0; }   // the primary button (swapped buttons count too)
  int taskbarState() override { APPBARDATA d = Abd(); return (int)SHAppBarMessage(ABM_GETSTATE, &d); }   // bit0 auto-hide, bit1 always on top
  bool taskbarVisible() override { for (HWND h : Taskbars()) if (IsWindowVisible(h)) return true; return false; }
  std::jthread tbThread_;
  int hideTaskbar(int prev, bool have) override {
    if (S().selftest) return have ? prev : 0;   // auto-hide (so the work area grows to the full screen) and keep the bar itself hidden
    int p = have ? prev : taskbarState();
    // Explorer takes about half a second to answer: do not hold up start-up (and the pages loading) for it
    tbThread_ = std::jthread([this, p] {
      if (!(taskbarState() & 1)) { APPBARDATA d = Abd(p | 1); SHAppBarMessage(ABM_SETSTATE, &d); }
      for (HWND h : Taskbars()) ShowWindow(h, SW_HIDE);
    });
    return p;
  }
  void restoreTaskbar(int prev, bool have) override {
    if (S().selftest) return;
    if (tbThread_.joinable()) tbThread_.join();   // a pending hide must not land after the restore
    int st = have ? prev : (taskbarState() & ~1);
    APPBARDATA d = Abd(st); SHAppBarMessage(ABM_SETSTATE, &d);
    for (HWND h : Taskbars()) ShowWindow(h, SW_SHOW);
  }
  // Reserve a strip along the top of a display so maximised windows stop below it (a shell "appbar").
  void reserveTop(HWND h, Rect rc, int hp) override {
    if (S().selftest) return;
    APPBARDATA d{}; d.cbSize = sizeof d; d.hWnd = h; d.uCallbackMessage = WM_APP + 77; d.uEdge = ABE_TOP;
    d.rc = RECT{rc.x, rc.y, rc.x + rc.w, rc.y + hp};
    if (!appbars.count(h)) { SHAppBarMessage(ABM_NEW, &d); appbars.insert(h); }
    SHAppBarMessage(ABM_QUERYPOS, &d); d.rc.bottom = d.rc.top + hp;        // query, then claim exactly our height
    SHAppBarMessage(ABM_SETPOS, &d);
  }
  void releaseBar(HWND h) override {
    if (!appbars.count(h)) return;
    APPBARDATA d{}; d.cbSize = sizeof d; d.hWnd = h; d.uEdge = ABE_TOP; SHAppBarMessage(ABM_REMOVE, &d); appbars.erase(h);
  }
  // "Show desktop" (Win+D) lifts the desktop itself above the widgets. While it is up they sit in the topmost band,
  // and drop back as soon as a program takes the foreground again.
  std::set<HWND> lifted;
  static bool programInFront() {
    HWND fg = GetForegroundWindow();
    if (!fg || IsIconic(fg)) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return false;
    if (GetWindowLongPtrW(fg, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return false;
    wchar_t c[64]{}; GetClassNameW(fg, c, 64);
    for (const wchar_t* shell : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Windows.UI.Core.CoreWindow"})
      if (wcscmp(c, shell) == 0) return false;
    return true;
  }
  void followDesktop(HWND h) override {
    if (!h || !IsWindow(h)) return;
    if (lifted.count(h)) { if (programInFront()) { lifted.erase(h); sendToBottom(h); } return; }
    if (programInFront()) return;
    for (HWND cur = GetWindow(h, GW_HWNDPREV); cur; cur = GetWindow(cur, GW_HWNDPREV)) {
      wchar_t c[64]{}; GetClassNameW(cur, c, 64);
      if ((wcscmp(c, L"Progman") == 0 || wcscmp(c, L"WorkerW") == 0) && IsWindowVisible(cur) && FindWindowExW(cur, nullptr, L"SHELLDLL_DefView", nullptr)) {
        lifted.insert(h);
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
        return;
      }
    }
  }
  void sendToBottom(HWND h) override {
    if (!h || !IsWindow(h)) return;
    if (lifted.count(h)) return;
    if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)
      SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    // Keep widgets BELOW every normal app window, but strictly ABOVE Progman / WorkerW / SHELLDLL_DefView
    // so the desktop SysListView32 never intercepts mouse clicks intended for widgets.
    HWND lowestNormal = nullptr;
    HWND deskTop = nullptr;
    for (HWND cur = GetTopWindow(nullptr); cur; cur = GetWindow(cur, GW_HWNDNEXT)) {
      if (cur == h || !IsWindowVisible(cur)) continue;
      LONG_PTR ex = GetWindowLongPtrW(cur, GWL_EXSTYLE);
      if (ex & WS_EX_TOPMOST) continue;
      wchar_t cls[64]{};
      if (!GetClassNameW(cur, cls, 64)) continue;
      if (wcscmp(cls, L"DGNativeBacker") == 0 || wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) continue;
      if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) {
        if (!deskTop) deskTop = cur;
        break;
      }
      if (IsIconic(cur)) continue;
      if (ex & WS_EX_TOOLWINDOW) continue;
      if (ex & WS_EX_TRANSPARENT) continue;
      RECT r{};
      if (!GetWindowRect(cur, &r) || (r.right - r.left) < 40 || (r.bottom - r.top) < 40) continue;
      lowestNormal = cur;
    }
    HWND insertAfter = nullptr;
    if (lowestNormal) {
      insertAfter = lowestNormal;
    } else if (deskTop) {
      HWND above = GetWindow(deskTop, GW_HWNDPREV);
      while (above && (above == h || (GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST))) {
        above = GetWindow(above, GW_HWNDPREV);
      }
      insertAfter = above ? above : HWND_TOP;
    } else {
      insertAfter = HWND_BOTTOM;
    }
    SetWindowPos(h, insertAfter, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
  }
  void excludeFromCapture(HWND h, bool on) override { SetWindowDisplayAffinity(h, on ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE); }
  uint32_t captureAffinity(HWND h) override { DWORD a = 0; GetWindowDisplayAffinity(h, &a); return a; }
  // Aero Peek hides every window except the one previewed; like the taskbar, our overlays stay on screen during it
  void keepThroughPeek(HWND h) override {
    if (!h) return;
    BOOL one = TRUE;
    SetPropW(h, L"dg.keepPeek", (HANDLE)1);   // read by the liquid glass under this window
    DwmSetWindowAttribute(h, DWMWA_EXCLUDED_FROM_PEEK, &one, 4);
    DwmSetWindowAttribute(h, DWMWA_DISALLOW_PEEK, &one, 4);
    EnumChildWindows(h, [](HWND ch, LPARAM) -> BOOL {
      BOOL o = TRUE;
      DwmSetWindowAttribute(ch, DWMWA_EXCLUDED_FROM_PEEK, &o, 4);
      DwmSetWindowAttribute(ch, DWMWA_DISALLOW_PEEK, &o, 4);
      return TRUE;
    }, 0);
  }
  // Program windows above the line on the display: the safe area under the menu bar (maximised / full-screen windows left alone)
  int pushBelow(uint32_t selfPid, Rect disp, int line) override {
    if (S().selftest) return 0;
    struct Ctx { uint32_t pid; Rect d; int line; int n; } c{selfPid, disp, line, 0};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
      auto& c = *reinterpret_cast<Ctx*>(lp);
      if (!IsWindowVisible(h) || IsIconic(h) || IsZoomed(h) || GetWindow(h, GW_OWNER)) return TRUE;
      if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
      if ((GetWindowLongW(h, GWL_STYLE) & 0xC00000) != 0xC00000) return TRUE;   // only windows with a title bar
      DWORD cl = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cl, 4); if (cl) return TRUE;
      DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == c.pid) return TRUE;
      RECT r; if (!GetWindowRect(h, &r)) return TRUE;
      int cx = (r.left + r.right) / 2; if (cx < c.d.x || cx >= c.d.x + c.d.w) return TRUE;
      if (r.top >= c.line - 1 || r.bottom <= c.d.y + 40) return TRUE;           // already clear, or on a display above
      if (r.bottom - r.top >= c.d.h - 2 && r.right - r.left >= c.d.w - 2) return TRUE;   // covers the whole display
      SetWindowPos(h, nullptr, r.left, c.line, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); c.n++; return TRUE;
    }, reinterpret_cast<LPARAM>(&c));
    return c.n;
  }
  long long nowMs() override { return (long long)GetTickCount64(); }
};
}  // namespace
std::unique_ptr<PlatformBackend> MakeWin32Backend() { return std::make_unique<Win32Backend>(); }
}  // namespace dgn
