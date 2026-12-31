// Alt+Tab switcher in the app's own themes. Native window (Direct2D + DWM live thumbnails), no WebView2, so it appears at once.
// One thread owns the keyboard hook and the window; the main thread only turns it on / off and passes the theme.
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "core/registry.h"
#include "core/internal.h"
#include "../settings/ui_service.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace dgn {
namespace {
constexpr UINT WM_AT_STEP = WM_APP + 90, WM_AT_COMMIT = WM_APP + 91, WM_AT_CANCEL = WM_APP + 92,
               WM_AT_MOVE = WM_APP + 93, WM_AT_CLOSE = WM_APP + 94;
constexpr ULONG_PTR kTag = 0x41544142;   // our own injected mask key
constexpr UINT_PTR kShowTimer = 1, kAltTimer = 2;

struct Item {
  HWND h = nullptr; std::wstring title; HTHUMBNAIL thumb = nullptr; HICON icon = nullptr;
  double aspect = 1.6; D2D1_RECT_F tile{}, view{}, close{};
};

std::thread g_thread; DWORD g_threadId = 0;
std::atomic<int> g_theme{0};                 // 0 dark, 1 glass, 2 gaussian, 3 glass-white, 4 light
HHOOK g_hook = nullptr; HWND g_win = nullptr;
std::atomic<bool> g_active{false};           // a switch is in progress (Alt still held)
std::vector<Item> g_items; int g_sel = 0, g_hover = -1; bool g_shown = false, g_onClose = false;
float g_scale = 1.f; RECT g_mon{}; int g_perRow = 1; POINT g_mouseAt{};
ID2D1Factory* g_d2d = nullptr; IDWriteFactory* g_dw = nullptr;

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// ---------------- which windows
bool Listed(HWND h) {
  if (h == g_win || !IsWindowVisible(h)) return false;
  const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
  const bool app = (ex & WS_EX_APPWINDOW) != 0;
  if (!app && ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(h, GW_OWNER))) return false;
  DWORD cloaked = 0; DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
  if (cloaked) return false;                 // another virtual desktop, or a suspended store app
  if (!GetWindowTextLengthW(h)) return false;
  wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
  return wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0;
}

HICON IconOf(HWND h) {
  DWORD_PTR r = 0;
  for (WPARAM kind : {ICON_SMALL2, ICON_BIG})
    if (SendMessageTimeoutW(h, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG, 20, &r) && r) return (HICON)r;
  if (HICON i = (HICON)GetClassLongPtrW(h, GCLP_HICONSM)) return i;
  return (HICON)GetClassLongPtrW(h, GCLP_HICON);
}

std::vector<HWND> Windows() {
  std::vector<HWND> out;
  EnumWindows([](HWND h, LPARAM lp) -> BOOL { if (Listed(h)) reinterpret_cast<std::vector<HWND>*>(lp)->push_back(h); return TRUE; }, (LPARAM)&out);
  return out;                                // z-order = most recently used first
}

// A full-screen game keeps the native switcher: nothing of ours is drawn over it and no input is injected.
bool LeaveToWindows() {
  QUERY_USER_NOTIFICATION_STATE st{};
  if (SUCCEEDED(SHQueryUserNotificationState(&st)) && (st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_BUSY)) return true;
  HWND h = GetForegroundWindow(); if (!h) return false;
  wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
  if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return false;
  DWORD pid = 0; GetWindowThreadProcessId(h, &pid); if (pid == GetCurrentProcessId()) return false;
  MONITORINFO mi{sizeof mi}; RECT r{};
  if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi) || !GetWindowRect(h, &r)) return false;
  const bool covers = r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
  return covers && !(GetWindowLongPtrW(h, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME));
}

// ---------------- look
void SetBlur(HWND h, int theme) {
  struct Accent { int state, flags; DWORD color; int anim; };
  struct Data { int attrib; void* data; SIZE_T size; };
  using Fn = BOOL(WINAPI*)(HWND, Data*);
  static const Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
  if (!fn) return;
  // Only the blur comes from Windows (gaussian, glass-white, as the Start panel); the theme's colour is painted by Paint().
  const bool blur = theme == 2 || theme == 3;
  Accent acc{blur ? 4 /*acrylic*/ : 2 /*see-through*/, 2, blur ? 0x01000000u : 0u, 0}; Data d{19, &acc, sizeof acc}; fn(h, &d);
}

D2D1_COLOR_F Col(float r, float g, float b, float a) { return D2D1::ColorF(r, g, b, a); }

void Paint() {
  RECT rc{}; GetClientRect(g_win, &rc);
  const int w = rc.right, ht = rc.bottom;
  PAINTSTRUCT ps; HDC dc = BeginPaint(g_win, &ps);
  HDC mem = CreateCompatibleDC(dc);
  BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -ht, 1, 32, BI_RGB};
  void* bits = nullptr; HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mem, bmp);
  ID2D1DCRenderTarget* rt = nullptr;
  const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
  if (bmp && SUCCEEDED(g_d2d->CreateDCRenderTarget(&props, &rt)) && SUCCEEDED(rt->BindDC(mem, &rc))) {
    const int theme = g_theme.load();
    ID2D1SolidColorBrush* br = nullptr; rt->CreateSolidColorBrush(Col(1, 1, 1, 1), &br);
    IDWriteTextFormat* tf = nullptr;
    g_dw->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f * g_scale, L"", &tf);
    if (tf) {
      tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP); tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      IDWriteInlineObject* dots = nullptr; g_dw->CreateEllipsisTrimmingSign(tf, &dots);
      DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0}; tf->SetTrimming(&tr, dots); if (dots) dots->Release();
    }
    rt->BeginDraw();
    // the same backgrounds as the Start panel (start.html): dark, glass, gaussian, glass-white
    rt->Clear(theme == 4 ? Col(243 / 255.f, 243 / 255.f, 247 / 255.f, .95f) : theme == 3 ? Col(24 / 255.f, 26 / 255.f, 32 / 255.f, .20f) : theme == 2 ? Col(18 / 255.f, 20 / 255.f, 26 / 255.f, .46f)
              : theme == 1 ? Col(34 / 255.f, 36 / 255.f, 44 / 255.f, .52f) : Col(32 / 255.f, 34 / 255.f, 40 / 255.f, .92f));
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (br && tf) {
      const float s = g_scale, ink = theme == 4 ? 0.f : 1.f;
      DWORD argb = 0xFF0078D4; BOOL opaque = FALSE; DwmGetColorizationColor(&argb, &opaque);
      const auto accent = Col(((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, 1.f);
      br->SetColor(Col(ink, ink, ink, theme == 0 || theme == 4 ? 0.10f : 0.22f));
      rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(.5f, .5f, w - .5f, ht - .5f), 8 * s, 8 * s), br, 1);
      for (int i = 0; i < (int)g_items.size(); i++) {
        const Item& it = g_items[i];
        const auto tile = D2D1::RoundedRect(it.tile, 10 * s, 10 * s);
        br->SetColor(Col(ink, ink, ink, i == g_sel || i == g_hover ? 0.12f : 0.05f));
        rt->FillRoundedRectangle(tile, br);
        if (i == g_sel) { br->SetColor(accent); rt->DrawRoundedRectangle(tile, br, 3 * s); }
        const bool x = i == g_sel || i == g_hover;
        br->SetColor(Col(ink, ink, ink, 0.95f));
        const D2D1_RECT_F text{it.tile.left + 34 * s, it.tile.top + 4 * s, it.tile.right - (x ? 38 : 8) * s, it.tile.top + 36 * s};
        rt->DrawTextW(it.title.c_str(), (UINT32)it.title.size(), tf, text, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (x) {
          const float cx = (it.close.left + it.close.right) / 2, cy = (it.close.top + it.close.bottom) / 2, d = 4 * s;
          if (i == g_hover && g_onClose) {
            br->SetColor(Col(0.77f, 0.17f, 0.11f, 1.f)); rt->FillRoundedRectangle(D2D1::RoundedRect(it.close, 4 * s, 4 * s), br);
            br->SetColor(Col(1, 1, 1, 1));
          }
          rt->DrawLine({cx - d, cy - d}, {cx + d, cy + d}, br, 1.5f * s);
          rt->DrawLine({cx - d, cy + d}, {cx + d, cy - d}, br, 1.5f * s);
        }
      }
    }
    rt->EndDraw();
    if (tf) tf->Release();
    if (br) br->Release();
    for (const Item& it : g_items)
      if (it.icon) DrawIconEx(mem, (int)(it.tile.left + 10 * g_scale), (int)(it.tile.top + 12 * g_scale), it.icon, (int)(16 * g_scale), (int)(16 * g_scale), 0, nullptr, DI_NORMAL);
  }
  if (rt) rt->Release();
  BitBlt(dc, 0, 0, w, ht, mem, 0, 0, SRCCOPY);
  SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
  EndPaint(g_win, &ps);
}

// ---------------- layout: rows of equal height, each tile as wide as its window's shape
void Layout() {
  MONITORINFO mi{sizeof mi}; GetMonitorInfoW(MonitorFromRect(&g_mon, MONITOR_DEFAULTTONEAREST), &mi);
  const int maxW = (int)((mi.rcWork.right - mi.rcWork.left) * 0.9), maxH = (int)((mi.rcWork.bottom - mi.rcWork.top) * 0.85);
  float view = 180 * g_scale; const float pad = 24 * g_scale, gap = 12 * g_scale, head = 40 * g_scale, in = 8 * g_scale;   // Windows 11 proportions
  struct Row { int from, to; float w; };
  std::vector<Row> rows; std::vector<float> widths(g_items.size());
  for (;;) {
    rows.clear();
    for (int i = 0; i < (int)g_items.size(); i++) {
      widths[i] = std::clamp((float)(view * g_items[i].aspect), view * 0.9f, view * 2.0f) + in * 2;
      if (rows.empty() || rows.back().w + gap + widths[i] > maxW - pad * 2) rows.push_back({i, i + 1, widths[i]});
      else { rows.back().to = i + 1; rows.back().w += gap + widths[i]; }
    }
    if (rows.size() * (head + view + in + gap) + pad * 2 <= maxH || view < 70 * g_scale) break;
    view *= 0.88f;
  }
  float wide = 0; for (auto& r : rows) wide = std::max(wide, r.w);
  const float tileH = head + view + in;
  const int w = (int)(wide + pad * 2), ht = (int)(rows.size() * tileH + (rows.size() - 1) * gap + pad * 2);
  g_perRow = rows.empty() ? 1 : rows[0].to - rows[0].from;
  float y = pad;
  for (auto& r : rows) {
    float x = (w - r.w) / 2;
    for (int i = r.from; i < r.to; i++) {
      Item& it = g_items[i];
      it.tile = {x, y, x + widths[i], y + tileH};
      it.view = {x + in, y + head, x + widths[i] - in, y + head + view};
      it.close = {x + widths[i] - 34 * g_scale, y + 4 * g_scale, x + widths[i] - 4 * g_scale, y + 34 * g_scale};
      x += widths[i] + gap;
    }
    y += tileH + gap;
  }
  SetWindowPos(g_win, HWND_TOPMOST, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2,
               mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - ht) / 2, w, ht, SWP_NOACTIVATE);
  for (auto& it : g_items) {
    if (!it.thumb) continue;
    const float bw = it.view.right - it.view.left, bh = it.view.bottom - it.view.top;
    float dw = bw, dh = (float)(bw / it.aspect); if (dh > bh) { dh = bh; dw = (float)(bh * it.aspect); }
    DWM_THUMBNAIL_PROPERTIES p{}; p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
    p.rcDestination.left = (LONG)(it.view.left + (bw - dw) / 2); p.rcDestination.top = (LONG)(it.view.top + (bh - dh) / 2);
    p.rcDestination.right = p.rcDestination.left + (LONG)dw; p.rcDestination.bottom = p.rcDestination.top + (LONG)dh;
    p.opacity = 255; p.fVisible = TRUE; DwmUpdateThumbnailProperties(it.thumb, &p);
  }
  InvalidateRect(g_win, nullptr, FALSE);
}

// ---------------- one switch
void DropThumbs() { for (auto& it : g_items) if (it.thumb) { DwmUnregisterThumbnail(it.thumb); it.thumb = nullptr; } }

void End() {
  KillTimer(g_win, kShowTimer); KillTimer(g_win, kAltTimer);
  g_active = false; g_shown = false; g_hover = -1;
  ShowWindow(g_win, SW_HIDE);
  DropThumbs(); g_items.clear();
}

void Begin(int dir) {
  const HWND fg = GetForegroundWindow();
  const HWND root = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
  g_items.clear();
  for (HWND h : Windows()) {
    Item it; it.h = h;
    wchar_t t[200]{}; InternalGetWindowText(h, t, 200); it.title = t;
    g_items.push_back(std::move(it));
  }
  if (g_items.empty()) { g_active = false; return; }
  const bool onFirst = g_items[0].h == fg || g_items[0].h == root;
  const int n = (int)g_items.size();
  g_sel = dir > 0 ? (onFirst ? 1 % n : 0) : n - 1;
  GetWindowRect(fg ? fg : GetDesktopWindow(), &g_mon);
  g_active = true; g_shown = false; g_hover = -1;
  SetTimer(g_win, kShowTimer, 70, nullptr);   // a quick tap switches without flashing the panel
  SetTimer(g_win, kAltTimer, 50, nullptr);    // in case the Alt release never reaches the hook
}

void Show() {
  KillTimer(g_win, kShowTimer);
  if (!g_active || g_shown) return;
  const HMONITOR mon = MonitorFromRect(&g_mon, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof mi}; GetMonitorInfoW(mon, &mi);
  SetWindowPos(g_win, nullptr, mi.rcMonitor.left + 10, mi.rcMonitor.top + 10, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  g_scale = GetDpiForWindow(g_win) / 96.f;
  for (auto& it : g_items) {
    it.icon = IconOf(it.h);
    WINDOWPLACEMENT wp{sizeof wp}; RECT r{};
    if (IsIconic(it.h) && GetWindowPlacement(it.h, &wp)) r = wp.rcNormalPosition; else GetWindowRect(it.h, &r);
    if (r.right > r.left && r.bottom > r.top) it.aspect = (double)(r.right - r.left) / (r.bottom - r.top);
    if (SUCCEEDED(DwmRegisterThumbnail(g_win, it.h, &it.thumb))) {
      SIZE sz{}; if (SUCCEEDED(DwmQueryThumbnailSourceSize(it.thumb, &sz)) && sz.cx > 200 && sz.cy > 100) it.aspect = (double)sz.cx / sz.cy;
    } else it.thumb = nullptr;
  }
  SetBlur(g_win, g_theme.load());
  GetCursorPos(&g_mouseAt);
  g_shown = true;
  Layout();
  ShowWindow(g_win, SW_SHOWNOACTIVATE);
  UpdateWindow(g_win);
}

void Step(int by) {
  const int n = (int)g_items.size(); if (!n) return;
  g_sel = ((g_sel + by) % n + n) % n;
  if (g_shown) InvalidateRect(g_win, nullptr, FALSE); else Show();
}

void Activate(HWND h) {
  if (!IsWindow(h)) return;
  if (IsIconic(h)) ShowWindowAsync(h, SW_RESTORE);
  HWND to = GetLastActivePopup(h); if (!IsWindowVisible(to)) to = h;
  if (SetForegroundWindow(to) && GetForegroundWindow() == to) return;
  const HWND fg = GetForegroundWindow();
  const DWORD me = GetCurrentThreadId(), ft = fg && !IsHungAppWindow(fg) ? GetWindowThreadProcessId(fg, nullptr) : 0;
  const bool att = ft && ft != me && AttachThreadInput(me, ft, TRUE);
  BringWindowToTop(to); SetForegroundWindow(to);
  if (att) AttachThreadInput(me, ft, FALSE);
  if (GetForegroundWindow() != to) SwitchToThisWindow(to, TRUE);
}

void Commit() {
  if (!g_active) return;
  const HWND h = g_sel >= 0 && g_sel < (int)g_items.size() ? g_items[g_sel].h : nullptr;
  End();
  if (h) Activate(h);
}

void CloseItem(int i) {
  if (i < 0 || i >= (int)g_items.size()) return;
  PostMessageW(g_items[i].h, WM_SYSCOMMAND, SC_CLOSE, 0);
  if (g_items[i].thumb) DwmUnregisterThumbnail(g_items[i].thumb);
  g_items.erase(g_items.begin() + i);
  if (g_items.empty()) { End(); return; }
  if (g_sel > i || g_sel >= (int)g_items.size()) g_sel--;
  g_hover = -1;
  if (g_shown) Layout();
}

int ItemAt(float x, float y) {
  for (int i = 0; i < (int)g_items.size(); i++) {
    const auto& r = g_items[i].tile; if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return i;
  }
  return -1;
}

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_AT_STEP: if (!g_active || g_items.empty()) Begin((int)wp); else Step((int)wp); return 0;
    case WM_AT_MOVE: if (g_active) { if (wp == VK_LEFT) Step(-1); else if (wp == VK_RIGHT) Step(1); else Step(wp == VK_UP ? -g_perRow : g_perRow); } return 0;
    case WM_AT_COMMIT: Commit(); return 0;
    case WM_AT_CANCEL: if (g_active) End(); return 0;
    case WM_AT_CLOSE: if (g_active) CloseItem(g_sel); return 0;
    case WM_TIMER:
      if (wp == kShowTimer) Show();
      else if (wp == kAltTimer && g_active && !Down(VK_MENU)) Commit();
      return 0;
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
      POINT p; GetCursorPos(&p); if (p.x == g_mouseAt.x && p.y == g_mouseAt.y) return 0;   // appearing under a still mouse selects nothing
      g_mouseAt = p;
      const int i = ItemAt((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp));
      bool on = false;
      if (i >= 0) { const auto& c = g_items[i].close; const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp); on = x >= c.left && x < c.right && y >= c.top && y < c.bottom; }
      if (i != g_hover || on != g_onClose) { g_hover = i; g_onClose = on; InvalidateRect(h, nullptr, FALSE); }
      return 0;
    }
    case WM_LBUTTONUP: case WM_MBUTTONUP: {
      const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
      const int i = ItemAt(x, y); if (i < 0) return 0;
      const auto& c = g_items[i].close;
      if (m == WM_MBUTTONUP || (x >= c.left && x < c.right && y >= c.top && y < c.bottom)) CloseItem(i);
      else { g_sel = i; Commit(); }
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

// ---------------- keys. The hook only posts messages; all the work happens in Proc.
LRESULT CALLBACK KeyProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION) {
    const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
    if (k->dwExtraInfo != kTag) {
      const bool down = !(k->flags & LLKHF_UP);
      const DWORD vk = k->vkCode;
      if (vk == VK_TAB && down && (k->flags & LLKHF_ALTDOWN) && !Down(VK_CONTROL) && !Down(VK_LWIN) && !Down(VK_RWIN)) {
        if (g_active || !LeaveToWindows()) {
          if (!g_active) {
            // an unused key while Alt is down, so releasing Alt alone does not open the program's menu bar
            INPUT in[2]{}; for (auto& i : in) { i.type = INPUT_KEYBOARD; i.ki.wVk = 0xE8; i.ki.dwExtraInfo = kTag; }
            in[1].ki.dwFlags = KEYEVENTF_KEYUP; SendInput(2, in, sizeof(INPUT));
            g_active = true;
          }
          PostMessageW(g_win, WM_AT_STEP, (WPARAM)(Down(VK_SHIFT) ? -1 : 1), 0);
          return 1;
        }
      } else if (g_active) {
        if (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) { if (!down) PostMessageW(g_win, WM_AT_COMMIT, 0, 0); }
        else if (vk == VK_ESCAPE) { if (down) PostMessageW(g_win, WM_AT_CANCEL, 0, 0); return 1; }
        else if (vk == VK_RETURN || vk == VK_SPACE) { if (down) PostMessageW(g_win, WM_AT_COMMIT, 0, 0); return 1; }
        else if (vk == VK_DELETE) { if (down) PostMessageW(g_win, WM_AT_CLOSE, 0, 0); return 1; }
        else if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN) { if (down) PostMessageW(g_win, WM_AT_MOVE, vk, 0); return 1; }
        else if (vk == VK_TAB) return 1;
      }
    }
  }
  return CallNextHookEx(g_hook, code, wp, lp);
}

void Loop(HANDLE ready) {
  SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);   // a slow hook delays every key press
  MSG msg; PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
  WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"DGNAltTab"; wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassExW(&wc);
  D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d);
  DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_dw));
  g_win = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"Auradesktop Switcher", WS_POPUP,
                          0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
  if (g_win && g_d2d && g_dw) {
    const DWORD round = 2; DwmSetWindowAttribute(g_win, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof round);
    g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyProc, wc.hInstance, 0);
    if (!g_hook) Log::d("alt+tab: keyboard hook install failed: %lu", GetLastError());
  }
  SetEvent(ready);
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
  if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
  if (g_win) { End(); DestroyWindow(g_win); g_win = nullptr; }
  if (g_d2d) { g_d2d->Release(); g_d2d = nullptr; }
  if (g_dw) { g_dw->Release(); g_dw = nullptr; }
}

void SetEnabled(bool on) {
  if (S().selftest) return;
  if (on && !g_thread.joinable()) {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = std::thread(Loop, ready); g_threadId = GetThreadId(g_thread.native_handle());
    WaitForSingleObject(ready, 3000); CloseHandle(ready);
  } else if (!on && g_thread.joinable()) {
    PostThreadMessageW(g_threadId, WM_QUIT, 0, 0); g_thread.join();
  }
}

int ThemeNo(const std::string& t) { return t == "light" ? 4 : t == "gaussian" ? 2 : t == "glass-white" ? 3 : t == "glass" ? 1 : 0; }

void RegisterAltTab(App& app) {
  g_theme = ThemeNo(app.cfg.getStr("uiTheme", "dark"));
  app.cfg.onChange([&app](const std::string& k, const Json& v) {
    if (k == "altTab") SetEnabled(v.is_boolean() && v.get<bool>());
    else if (k == "uiTheme") g_theme = ThemeNo(app.cfg.getStr("uiTheme", "dark"));
  });
  if (app.cfg.getBool("altTab", false)) SetEnabled(true);
}
}  // namespace
}  // namespace dgn
DGN_REGISTER(alttab, dgn::RegisterAltTab);
