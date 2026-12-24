// Double-click empty desktop area to toggle desktop icon visibility (SHELLDLL_DefView -> SysListView32).
#include <thread>
#include "desktop_icons.h"
#include "../core/internal.h"
#include <commctrl.h>
#include <dwmapi.h>
#include <cmath>
#include <cwctype>

namespace dgn {
namespace {
HHOOK g_hook = nullptr;
HWND g_msgWin = nullptr;
bool g_enabled = false;
DWORD g_lastClickMs = 0;
POINT g_lastClickPt{};
POINT g_pendingPt{};
constexpr UINT WM_TOGGLE_DESK_ICONS = WM_APP + 77;
constexpr wchar_t kMsgClass[] = L"DGNDeskIconMsg";

HWND FindDesktopDefView() {
  HWND progman = FindWindowW(L"Progman", nullptr);
  HWND def = progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
  if (def) return def;
  struct FindCtx { HWND found = nullptr; } ctx;
  EnumWindows([](HWND h, LPARAM lp) -> BOOL {
    HWND d = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr);
    if (d) { ((FindCtx*)lp)->found = d; return FALSE; }
    return TRUE;
  }, (LPARAM)&ctx);
  return ctx.found;
}

bool IsDesktopBgWindow(HWND h, HWND def, HWND lv) {
  if (!h) return false;
  if (h == def || h == lv) return true;
  wchar_t cls[64]{};
  GetClassNameW(h, cls, 64);
  if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"SHELLDLL_DefView") == 0) return true;
  DWORD defPid = 0, hitPid = 0;
  if (def) GetWindowThreadProcessId(def, &defPid);
  GetWindowThreadProcessId(h, &hitPid);
  if (wcscmp(cls, L"WorkerW") == 0) {
    if (FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr)) return true;
    if (defPid && hitPid == defPid) return true;
    return true;
  }
  // Descendant of Progman / WorkerW (e.g. Wallpaper Engine WPE / CEF / video surface when icons are hidden or on Win11 24H2)
  HWND root = GetAncestor(h, GA_ROOT);
  if (root && root != h) {
    wchar_t rcls[64]{};
    GetClassNameW(root, rcls, 64);
    if (wcscmp(rcls, L"Progman") == 0 || wcscmp(rcls, L"WorkerW") == 0) return true;
  }
  if (wcsncmp(cls, L"WPE", 3) == 0) return true;
  if (hitPid) {
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, hitPid)) {
      wchar_t exe[520]{}; DWORD n = 520;
      bool isWpe = false;
      if (QueryFullProcessImageNameW(p, 0, exe, &n)) {
        for (wchar_t* q = exe; *q; ++q) *q = (wchar_t)towlower(*q);
        isWpe = wcsstr(exe, L"\\wallpaper64.exe") != nullptr || wcsstr(exe, L"\\wallpaper32.exe") != nullptr;
      }
      CloseHandle(p);
      if (isWpe) return true;
    }
  }
  return false;
}

HWND TopRealWindowAt(POINT pt) {
  struct Ctx { POINT pt; HWND found = nullptr; } ctx{pt};
  EnumWindows([](HWND h, LPARAM lp) -> BOOL {
    auto* c = (Ctx*)lp;
    if (!IsWindowVisible(h) || IsIconic(h)) return TRUE;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TRANSPARENT) return TRUE;   // skip click-through overlays (widgets/dock/island empty areas)
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
    RECT r{};
    if (!GetWindowRect(h, &r) || !PtInRect(&r, c->pt)) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"DGNativeBacker") == 0) return TRUE;
    { wchar_t wt[64]{}; GetWindowTextW(h, wt, 64); if (wcsncmp(wt, L"dg.local/", 9) == 0) return TRUE; }  // WebView2 host windows of our overlays
    // Skip Auradesktop overlay windows when the point is in a click-through region (e.g. empty area of Widgets/Dock/Island/Menubar on primary monitor)
    DWORD wpid = 0; GetWindowThreadProcessId(h, &wpid);
    if (wpid == GetCurrentProcessId()) {
      wchar_t tb[64]{}; GetWindowTextW(h, tb, 64);
      if (wcsstr(tb, L"Auradesktop 控制介面") == nullptr) {
        DWORD_PTR ht = HTCLIENT;
        if (SendMessageTimeoutW(h, WM_NCHITTEST, 0, MAKELPARAM(c->pt.x, c->pt.y), SMTO_ABORTIFHUNG, 60, &ht) && ht == HTTRANSPARENT) return TRUE;
        // Also skip invisible-background overlay class windows if they don't carry a real title
        if (tb[0] == 0 || wcsstr(tb, L"Auradesktop") != nullptr) return TRUE;
      }
    }
    c->found = h;
    return FALSE;
  }, (LPARAM)&ctx);
  if (!ctx.found) {
    HWND w = WindowFromPoint(pt); wchar_t wt[64]{};
    if (w) GetWindowTextW(w, wt, 64);
    if (wcsncmp(wt, L"dg.local/", 9) == 0) {
      HWND d = FindDesktopDefView(); HWND l = d ? FindWindowExW(d, nullptr, L"SysListView32", nullptr) : nullptr;
      if (l) return l;
    }
    return w;
  }
  // Check if the click landed specifically on the desktop icons ListView
  HWND def = FindDesktopDefView();
  if (def && (ctx.found == def || ctx.found == GetAncestor(def, GA_ROOT) || FindWindowExW(ctx.found, nullptr, L"SHELLDLL_DefView", nullptr))) {
    HWND lv = FindWindowExW(def, nullptr, L"SysListView32", nullptr);
    if (lv && IsWindowVisible(lv)) {
      RECT lvr{};
      if (GetWindowRect(lv, &lvr) && PtInRect(&lvr, pt)) return lv;
    }
  }
  return ctx.found;
}

bool IsHitOnIcon(HWND lv, POINT screenPt) {
  if (!lv || !IsWindowVisible(lv)) return false;
  DWORD pid = 0;
  GetWindowThreadProcessId(lv, &pid);
  if (!pid) return false;
  POINT pt = screenPt;
  ScreenToClient(lv, &pt);
  HANDLE proc = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
  if (!proc) return false;
  LVHITTESTINFO ht{};
  ht.pt = pt;
  void* remote = VirtualAllocEx(proc, nullptr, sizeof(ht), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  bool onIcon = false;
  if (remote) {
    SIZE_T written = 0, read = 0;
    if (WriteProcessMemory(proc, remote, &ht, sizeof(ht), &written)) {
      DWORD_PTR res = 0;
      if (SendMessageTimeoutW(lv, LVM_HITTEST, 0, (LPARAM)remote, SMTO_ABORTIFHUNG, 120, &res)) {
        LVHITTESTINFO out{};
        if (ReadProcessMemory(proc, remote, &out, sizeof(out), &read) && out.iItem >= 0) onIcon = true;
      }
    }
    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
  }
  CloseHandle(proc);
  return onIcon;
}

bool IsPointOnAuradesktopUI(POINT pt) {
  if (!S().wm) return false;
  for (Window* w : S().wm->allWindows()) {
    if (!w || !w->visible() || !w->alive() || !w->hwnd()) continue;
    const std::string& k = w->kind();
    if (k == "settings" || k == "launchpad") continue;
    RECT wr{};
    if (!GetWindowRect(w->hwnd(), &wr) || !PtInRect(&wr, pt)) continue;
    double s = w->scale() > 0 ? w->scale() : 1.0;
    double lx = (pt.x - wr.left) / s;
    double ly = (pt.y - wr.top) / s;
    for (const auto& hr : w->hitRects()) {
      if (lx >= hr.x && lx <= hr.x + hr.w && ly >= hr.y && ly <= hr.y + hr.h) return true;
    }
  }
  return false;
}

void HandleDoubleClick(POINT pt) {
  if (IsPointOnAuradesktopUI(pt)) return;
  HWND def = FindDesktopDefView();
  if (!def) return;
  HWND lv = FindWindowExW(def, nullptr, L"SysListView32", nullptr);
  if (!lv) return;
  HWND hit = TopRealWindowAt(pt);
  { wchar_t wt[64]{}; GetWindowTextW(hit, wt, 64);
    if (wcsncmp(wt, L"dg.local/", 9) == 0) {
      HWND root = GetAncestor(hit, GA_ROOT); DWORD_PTR ht = HTCLIENT;
      if (root && SendMessageTimeoutW(root, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y), SMTO_ABORTIFHUNG, 60, &ht) && ht == HTTRANSPARENT) hit = lv;
    } }
  if (!IsDesktopBgWindow(hit, def, lv)) {
    wchar_t hc[64]{}, ht2[64]{}; GetClassNameW(hit, hc, 64); GetWindowTextW(hit, ht2, 64);
    Log::d("[deskicons] reject pt=(%ld,%ld) hit=%p cls=%ls title=%ls", pt.x, pt.y, (void*)hit, hc, ht2);
    return;
  }
  if (hit == lv && IsHitOnIcon(lv, pt)) return;
  bool vis = IsWindowVisible(lv) != FALSE;
  ShowWindow(lv, vis ? SW_HIDE : SW_SHOW);
  Log::d("desktop icons toggled -> %s", vis ? "hidden" : "shown");
}

LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_TOGGLE_DESK_ICONS) {
    HandleDoubleClick(g_pendingPt);
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

void EnsureMsgWindow() {
  if (g_msgWin) return;
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = MsgProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kMsgClass;
  RegisterClassExW(&wc);
  g_msgWin = CreateWindowExW(0, kMsgClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
}

LRESULT CALLBACK MouseProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION && wp == WM_LBUTTONDOWN && g_enabled && g_msgWin) {
    const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    DWORD now = ms->time ? ms->time : GetTickCount();
    UINT dbl = std::max<UINT>(550, GetDoubleClickTime());
    int dx = std::abs(ms->pt.x - g_lastClickPt.x);
    int dy = std::abs(ms->pt.y - g_lastClickPt.y);
    int cx = std::max(10, GetSystemMetrics(SM_CXDOUBLECLK) * 2);
    int cy = std::max(10, GetSystemMetrics(SM_CYDOUBLECLK) * 2);
    if (g_lastClickMs && (now - g_lastClickMs) <= dbl && dx <= cx && dy <= cy) {
      g_lastClickMs = 0;
      g_pendingPt = ms->pt;
      PostMessageW(g_msgWin, WM_TOGGLE_DESK_ICONS, 0, 0);
    } else {
      g_lastClickMs = now;
      g_lastClickPt = ms->pt;
    }
  }
  return CallNextHookEx(g_hook, code, wp, lp);
}
}  // namespace

namespace {
std::thread g_hookThread;
DWORD g_hookThreadId = 0;
void HookLoop(HANDLE ready) {
  MSG msg; PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);   // make the queue before anyone posts WM_QUIT
  g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
  if (!g_hook) Log::d("desktop icon mouse hook install failed: %lu", GetLastError());
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
  SetEvent(ready);
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
  if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
}
}

void SetDblClickHideIcons(bool on) {
  if (S().selftest) return;
  g_enabled = on;
  if (on) {
    EnsureMsgWindow();
    if (!g_hookThread.joinable()) {
      HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
      g_hookThread = std::thread(HookLoop, ready);
      g_hookThreadId = GetThreadId(g_hookThread.native_handle());
      WaitForSingleObject(ready, 2000); CloseHandle(ready);
    }
  } else {
    g_lastClickMs = 0;
    if (g_hookThread.joinable()) { PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0); g_hookThread.join(); }
  }
}

void ShutdownDblClickHideIcons() {
  SetDblClickHideIcons(false);
  if (g_msgWin) { DestroyWindow(g_msgWin); g_msgWin = nullptr; }
}
}  // namespace dgn




