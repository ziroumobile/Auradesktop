#include "startpanel.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <sddl.h>
#include <wrl/client.h>
#include <algorithm>
#include <thread>
#include "core/registry.h"
#include "core/internal.h"
#include "platform/game.h"
#include "../settings/ui_service.h"
#include "winkey_logic.h"

namespace dgn {
namespace {
// ---------------- keyboard hook: its own thread, installed only while the setting is on
constexpr UINT WM_HOOK_MASK = WM_APP + 1;     // hook thread: send the dummy key
constexpr UINT WM_HOOK_TOGGLE = WM_APP + 78;  // main thread: open / close the panel
constexpr ULONG_PTR kTag = 0x41555241;        // marks our dummy key
HHOOK g_hook = nullptr; std::thread g_thread; DWORD g_threadId = 0; HWND g_msgWin = nullptr;
winkey::State g_key; bool g_masked = false;   // hook thread only

// timing of one open, logged once the page reports its first frame (ms since the Win release)
LONGLONG Ticks() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
double MsSince(LONGLONG t0) { static const double f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x.QuadPart / 1000.0; }(); return (Ticks() - t0) / f; }
struct Timing { LONGLONG release = 0; double received = 0, placed = 0, shown = 0, front = 0; bool cold = false; } g_time;

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool g_visible = false;

// false = leave this press to Windows: a game (no input is injected then), a fullscreen app, or the native Start / search is open
bool MayIntercept(const char** why = nullptr) {
  auto deny = [&](const char* r) { if (why) *why = r; return false; };
  // If our Start panel is already open, always intercept Win so pressing Win again closes ours instead of opening Windows Start
  if (g_visible) return true;
  // Leave exclusive D3D fullscreen to Windows; borderless windowed apps/games still allow our Start panel (zero input injection on bare Win)
  QUERY_USER_NOTIFICATION_STATE st{}; const bool have = SUCCEEDED(SHQueryUserNotificationState(&st));
  if (have && st == QUNS_RUNNING_D3D_FULL_SCREEN) return deny("d3d_fs");
  HWND h = GetForegroundWindow(); if (!h) return true;
  DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
  if (pid == GetCurrentProcessId()) return true;
  std::wstring exe;
  if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
    wchar_t b[1040]; DWORD n = 1040; if (QueryFullProcessImageNameW(p, 0, b, &n)) exe.assign(b, n); CloseHandle(p);
  }
  std::wstring low = exe; if (!low.empty()) CharLowerBuffW(low.data(), (DWORD)low.size());
  for (const wchar_t* k : {L"\\startmenuexperiencehost.exe", L"\\searchhost.exe"}) if (low.find(k) != std::wstring::npos) return deny("native_start");
  return true;
}

// Swallow-based bare Win key interception:
// - Bare Win DOWN/UP are swallowed (return 1) so Windows NEVER sees a bare Win tap (zero native Start flash!).
// - If another key is pressed while Win is held, we replay Win DOWN (tagged kTag) first so Win+R / Win+E / Win+Shift+S / etc. work natively.
bool g_winHeld = false, g_winReplayed = false;
uint32_t g_winVk = 0;
ULONGLONG g_winDownAt = 0;

void SendWinKey(uint32_t vk, bool down) {
  INPUT in{};
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = (WORD)vk;
  in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
  in.ki.dwExtraInfo = kTag;
  SendInput(1, &in, sizeof(INPUT));
}

LRESULT CALLBACK KeyProc(int code, WPARAM wp, LPARAM lp) {
  if (code == HC_ACTION) {
    const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
    const bool down = !(k->flags & LLKHF_UP);
    const bool injected = (k->flags & LLKHF_INJECTED) != 0;
    const bool ours = k->dwExtraInfo == kTag;
    const uint32_t vk = k->vkCode;
    const ULONGLONG now = GetTickCount64();

    if (ours) return CallNextHookEx(g_hook, code, wp, lp);

    const bool isWin = (vk == winkey::kLWin || vk == winkey::kRWin);

    // Safety timeout: never leave Win state stuck if a release event was lost (UAC / Win+L / elevated window)
    if (g_winHeld && now - g_winDownAt > winkey::kStaleMs && !isWin) {
      g_winHeld = false;
      g_winReplayed = false;
    }

    if (isWin && !injected) {
      if (down) {
        if (g_winHeld && vk == g_winVk) {
          // Auto-repeat while holding Win: keep swallowing if we haven't replayed it as a combo
          return g_winReplayed ? CallNextHookEx(g_hook, code, wp, lp) : 1;
        }
        const bool otherHeld = Down(VK_SHIFT) || Down(VK_CONTROL) || Down(VK_MENU) || Down(vk == VK_LWIN ? VK_RWIN : VK_LWIN);
        const char* why = nullptr;
        if (!otherHeld && MayIntercept(&why)) {
          g_winHeld = true;
          g_winReplayed = false;
          g_winVk = vk;
          g_winDownAt = now;
          return 1; // swallow Win DOWN — Windows will NOT see it unless a combo key follows
        }
        if (why) Log::d("start panel: Win passed through to Windows (why=%s)", why);
      } else if (g_winHeld && vk == g_winVk) {
        const bool wasCombo = g_winReplayed;
        g_winHeld = false;
        g_winReplayed = false;
        if (wasCombo) {
          // Combo ended: let Windows see the matching Win UP
          return CallNextHookEx(g_hook, code, wp, lp);
        }
        // Bare Win press completed: toggle OUR Start panel and swallow Win UP
        PostMessageW(g_msgWin, WM_HOOK_TOGGLE, 0, (LPARAM)Ticks());
        return 1;
      }
    } else if (g_winHeld && !g_winReplayed && down) {
      // A non-Win key was pressed while holding Win -> replay Win DOWN so Win+<key> works natively
      g_winReplayed = true;
      SendWinKey(g_winVk, true);
    }
  }
  return CallNextHookEx(g_hook, code, wp, lp);
}

void SendMask() {}

void HookLoop(HANDLE ready) {
  MSG msg; PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);   // make the queue before anyone posts WM_QUIT
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);  // a slow hook delays every key press
  g_key = winkey::State{}; g_masked = false;
  g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyProc, GetModuleHandleW(nullptr), 0);
  if (!g_hook) Log::d("start panel: keyboard hook install failed: %lu", GetLastError());
  SetEvent(ready);
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) { if (!msg.hwnd && msg.message == WM_HOOK_MASK) SendMask(); else DispatchMessageW(&msg); }
  if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = nullptr; }
}

// ---------------- panel
std::unique_ptr<PageHost> g_sp; bool g_wantShow = false;
bool g_painted = false;
int g_dog = 0; ULONGLONG g_openedAt = 0, g_closedAt = 0; HWND g_prevFg = nullptr;

std::string CurrentTheme() {
  Json v = UiService::I().app->cfg.get("uiTheme");
  return v.is_string() ? v.get<std::string>() : "dark";
}
std::string g_lastTheme;
void ApplyBackdrop(bool force = false) {
  if (!g_sp) return;
  const std::string t = CurrentTheme();
  if (!force && t == g_lastTheme) return;
  g_lastTheme = t;
  const int mode = (t == "gaussian") ? 2 : (t == "glass-white") ? 3 : (t == "glass") ? 1 : 0;
  g_sp->setBackdrop(mode);
}

// name and account picture for the bottom bar, as the native Start menu shows them
std::string Base64Of(const std::string& in) {
  static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out; out.reserve((in.size() + 2) / 3 * 4);
  for (size_t i = 0; i < in.size(); i += 3) {
    uint32_t v = (uint8_t)in[i] << 16; if (i + 1 < in.size()) v |= (uint8_t)in[i + 1] << 8; if (i + 2 < in.size()) v |= (uint8_t)in[i + 2];
    out += k[v >> 18]; out += k[(v >> 12) & 63]; out += i + 1 < in.size() ? k[(v >> 6) & 63] : '='; out += i + 2 < in.size() ? k[v & 63] : '=';
  }
  return out;
}
std::string AccountPicture() {
  std::wstring sid; HANDLE t = nullptr;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
    BYTE buf[256]; DWORD n = 0; LPWSTR s = nullptr;
    if (GetTokenInformation(t, TokenUser, buf, sizeof buf, &n) && ConvertSidToStringSidW(((TOKEN_USER*)buf)->User.Sid, &s)) { sid = s; LocalFree(s); }
    CloseHandle(t);
  }
  if (sid.empty()) return {};
  const std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AccountPicture\\Users\\" + sid;
  wchar_t path[600]; DWORD n = sizeof path;
  if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"Image96", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path, &n) != ERROR_SUCCESS) return {};
  HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return {};
  const DWORD size = GetFileSize(h, nullptr); std::string data; DWORD got = 0;
  if (size && size < 1000000) { data.resize(size); if (!ReadFile(h, data.data(), size, &got, nullptr) || got != size) data.clear(); }
  CloseHandle(h);
  if (data.empty()) return {};
  return std::string("data:image/") + ((uint8_t)data[0] == 0x89 ? "png" : (uint8_t)data[0] == 'B' ? "bmp" : "jpeg") + ";base64," + Base64Of(data);
}
Json UserInfo() {
  wchar_t name[256] = L""; ULONG n = 256; bool ok = false;
  if (HMODULE m = LoadLibraryExW(L"secur32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {   // the full name, when the account has one
    using F = BOOLEAN(WINAPI*)(int, LPWSTR, PULONG);
    if (auto f = (F)GetProcAddress(m, "GetUserNameExW")) ok = f(3 /*NameDisplay*/, name, &n) && name[0];
    FreeLibrary(m);
  }
  if (!ok) { DWORD d = 256; if (!GetUserNameW(name, &d)) name[0] = 0; }
  return {{"name", U8(name)}, {"avatar", AccountPicture()}};
}

Json RecentItems() {
  Json out = Json::array();
  wchar_t dir[MAX_PATH]{};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_RECENT, nullptr, 0, dir))) return out;
  struct Rec { std::wstring lnkPath, displayName; ULONGLONG ft; };
  std::vector<Rec> recs;
  WIN32_FIND_DATAW fd{};
  std::wstring pat = std::wstring(dir) + L"\\*.lnk";
  HANDLE hf = FindFirstFileW(pat.c_str(), &fd);
  if (hf == INVALID_HANDLE_VALUE) return out;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    std::wstring fn = fd.cFileName;
    if (fn.size() <= 4) continue;
    std::wstring name = fn.substr(0, fn.size() - 4);
    ULONGLONG ft = ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
    recs.push_back({std::wstring(dir) + L"\\" + fn, std::move(name), ft});
  } while (FindNextFileW(hf, &fd));
  FindClose(hf);
  std::sort(recs.begin(), recs.end(), [](const Rec& a, const Rec& b) { return a.ft > b.ft; });

  Microsoft::WRL::ComPtr<IShellLinkW> sl;
  Microsoft::WRL::ComPtr<IPersistFile> pf;
  CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl));
  if (sl) sl.As(&pf);

  std::vector<std::wstring> seen;
  for (auto& r : recs) {
    if (out.size() >= 18) break;
    std::wstring target = r.lnkPath;
    if (pf && sl && SUCCEEDED(pf->Load(r.lnkPath.c_str(), STGM_READ))) {
      wchar_t tp[MAX_PATH]{};
      if (SUCCEEDED(sl->GetPath(tp, MAX_PATH, nullptr, SLGP_RAWPATH)) && tp[0]) {
        DWORD attr = GetFileAttributesW(tp);
        if (attr == INVALID_FILE_ATTRIBUTES) continue;
        target = tp;
      }
    }
    std::wstring low = target;
    CharLowerBuffW(low.data(), (DWORD)low.size());
    if (std::find(seen.begin(), seen.end(), low) != seen.end()) continue;
    seen.push_back(low);
    long long ms = r.ft > 116444736000000000ULL ? (long long)((r.ft - 116444736000000000ULL) / 10000ULL) : 0;
    out.push_back({{"name", U8(r.displayName)}, {"target", U8(target)}, {"timeMs", ms}, {"file", true}});
  }
  return out;
}

// restore: give the keyboard back to the window that had it (Esc, Win again); not after launching or clicking elsewhere
void Hide(bool restore) {
  g_wantShow = false;
  if (g_dog) { Cancel(g_dog); g_dog = 0; }
  if (!g_sp || !g_visible) return;
  g_visible = false;
  g_closedAt = GetTickCount64();
  const bool front = GetForegroundWindow() == g_sp->hwnd();
  g_sp->send("start:hide", Json::array());   // the page resets itself now, so the next open only has to show it
  if (restore && front && IsWindow(g_prevFg) && IsWindowVisible(g_prevFg)) SetForegroundWindow(g_prevFg);
  ShowWindow(g_sp->hwnd(), SW_HIDE);
}

// A background process is often refused the foreground: borrow the front window's input state (as the island search does).
void ForceForeground(HWND h) {
  const HWND fg = GetForegroundWindow(); if (fg == h) return;
  INPUT nudge{}; nudge.type = INPUT_MOUSE; nudge.mi.dwFlags = MOUSEEVENTF_MOVE;   // a zero move counts as our input
  SendInput(1, &nudge, sizeof nudge);
  if (SetForegroundWindow(h) && GetForegroundWindow() == h) { SetFocus(h); return; }   // usually enough, and never waits on the other app
  // attaching to a hung program's input would stall us with it
  const DWORD me = GetCurrentThreadId(), ft = fg && !IsHungAppWindow(fg) ? GetWindowThreadProcessId(fg, nullptr) : 0;
  const bool att = ft && ft != me && AttachThreadInput(me, ft, TRUE);
  BringWindowToTop(h); SetForegroundWindow(h); SetFocus(h);
  if (att) AttachThreadInput(me, ft, FALSE);
}

LRESULT Hook(PageHost&, UINT m, WPARAM wp, LPARAM, LRESULT& out) {
  if (m == WM_ACTIVATE && LOWORD(wp) == WA_INACTIVE && g_visible && GetTickCount64() - g_openedAt > 250) Hide(false);   // click outside / alt-tab
  if (m == WM_MOUSEACTIVATE) { out = MA_ACTIVATE; return true; }
  if (m == WM_CLOSE) { Hide(true); out = 0; return true; }
  return false;
}

void Place(HWND h);
void Create() {
  auto& S = UiService::I();
  HostOpts o; o.title = L"Auradesktop Start"; o.style = WS_POPUP | WS_CLIPCHILDREN; o.exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TOOLWINDOW;
  o.topmost = true; o.transparentPage = true; o.composition = true; o.page = "start.html"; o.name = "start"; o.px = {0, 0, 864, 820};
  g_sp = std::make_unique<PageHost>(o, S.ch); g_sp->setHook(Hook); S.add(g_sp.get());
  BOOL dark = 1; DwmSetWindowAttribute(g_sp->hwnd(), 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
  ApplyBackdrop(true);
  Place(g_sp->hwnd());
}
void Destroy() { Hide(false); if (g_sp) { UiService::I().remove(g_sp.get()); g_sp.reset(); } }

// bottom centre of the primary display, above the Dock when it sits at the bottom
void Place(HWND h) {
  auto& S = UiService::I();
  const Display d = S.app->wm.primaryDisplay();
  const double sc = d.scale > 0 ? d.scale : 1.0; auto& c = S.app->cfg;
  double gap = 12;
  if (c.getBool("showDock", true) && c.getStr("dockPos", "bottom") == "bottom") gap = c.getInt("dockSize", 52) + c.getInt("dockBottom", 6) + 28;
  const int top = d.workArea.y + (int)(40 * sc), bottom = std::min(d.workArea.y + d.workArea.h, d.bounds.y + d.bounds.h - (int)(gap * sc));
  const int w = std::min((int)(864 * sc), d.workArea.w - (int)(16 * sc)), ht = std::min((int)(820 * sc), bottom - top);
  SetWindowPos(h, HWND_TOPMOST, d.bounds.x + (d.bounds.w - w) / 2, bottom - ht, w, ht, SWP_NOACTIVATE);
}

void Open() {
  if (!g_sp) Create();
  g_wantShow = true;
  const HWND h = g_sp->hwnd(), fg = GetForegroundWindow(); if (fg != h) g_prevFg = fg;
  g_sp->onLoaded([h] {
    if (!g_sp || g_sp->hwnd() != h || !g_wantShow) return;
    g_wantShow = false; g_visible = true; g_openedAt = GetTickCount64();
    ApplyBackdrop();
    Place(h); g_time.placed = MsSince(g_time.release);
    ShowWindow(h, SW_SHOW); g_time.shown = MsSince(g_time.release);
    ForceForeground(h); g_sp->focusPage(); g_time.front = MsSince(g_time.release);
    g_painted = false; 
    g_sp->send("start:show", CurrentTheme());
    After(1200, [h] {   // a panel that never drew would sit there invisible and still take clicks: never leave it up
      if (g_sp && g_sp->hwnd() == h && g_visible && !g_painted) { Destroy(); }
    });
    After(120, [h] { if (g_sp && g_sp->hwnd() == h && g_visible && GetForegroundWindow() != h) { ForceForeground(h); g_sp->focusPage(); } });
    if (!g_dog) g_dog = Every(300, [] {   // only while open: without the focus there is no "clicked outside" message
      if (g_visible && g_sp && GetForegroundWindow() != g_sp->hwnd() && GetTickCount64() - g_openedAt > 800) Hide(false);
    });
  });
}
void Toggle() { if (g_visible) Hide(true); else if (g_wantShow) g_wantShow = false; else Open(); }

LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_HOOK_TOGGLE) {
    if (g_thread.joinable()) {
      if (!g_visible) { g_time = Timing{}; g_time.release = (LONGLONG)lp; g_time.received = MsSince(g_time.release); g_time.cold = !g_sp || !g_sp->loaded(); }
      Toggle();
    }
    return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

void SetEnabled(bool on) {
  if (S().selftest) return;
  if (on && !g_thread.joinable()) {
    if (!g_msgWin) {
      WNDCLASSEXW wc{sizeof wc}; wc.lpfnWndProc = MsgProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"DGNStartPanelMsg";
      RegisterClassExW(&wc);
      g_msgWin = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    }
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = std::thread(HookLoop, ready); g_threadId = GetThreadId(g_thread.native_handle());
    WaitForSingleObject(ready, 2000); CloseHandle(ready);
  } else if (!on) {
    if (g_thread.joinable()) { PostThreadMessageW(g_threadId, WM_QUIT, 0, 0); g_thread.join(); }
    Destroy();
  }
}

void Power(const std::string& what) {
  if (what == "lock") LockWorkStation();
  else if (what == "restart") ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
  else if (what == "shutdown") ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
  else if (what == "sleep") std::thread([] {   // blocks until the machine wakes up
    HANDLE t = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &t)) {
      TOKEN_PRIVILEGES tp{}; tp.PrivilegeCount = 1; tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
      if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &tp.Privileges[0].Luid)) AdjustTokenPrivileges(t, FALSE, &tp, 0, nullptr, nullptr);
      CloseHandle(t);
    }
    if (HMODULE m = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
      using F = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
      if (auto f = (F)GetProcAddress(m, "SetSuspendState")) f(FALSE, FALSE, FALSE);
    }
  }).detach();
}
}  // namespace

void ToggleStartPanel() {
  // Clicking the Dock Start button while open first triggers WA_INACTIVE -> Hide() right before the click event fires:
  // ignore that bounce so the second click cleanly closes instead of immediately reopening.
  if (!g_visible && GetTickCount64() - g_closedAt < 350) return;
  if (!g_visible) { g_time = Timing{}; g_time.release = Ticks(); g_time.cold = !g_sp || !g_sp->loaded(); }
  Toggle();
}

void RegisterStartPanel(App& app) {
  auto& S = UiService::I(); S.app = &app; auto& C = S.ch;
  GetHooks().startPanelVisible = [] { return g_visible; };
  C.on("start:toggle", [](PageHost*, const Json&, Reply) {
    if (!g_visible) { g_time = Timing{}; g_time.release = Ticks(); g_time.cold = !g_sp || !g_sp->loaded(); }
    Toggle(); }, false, false);
  C.on("start:close", [](PageHost*, const Json& a, Reply) {
    const bool restore = a.size() && a[0].is_boolean() && a[0].get<bool>();
    if (!restore) AllowSetForegroundWindow(ASFW_ANY);   // what was just launched may come to the front
    Hide(restore); }, false, false);
  C.on("start:user", [](PageHost*, const Json&, Reply r) { static const Json u = UserInfo(); R(r, u); }, true, false);
  C.on("start:recent", [](PageHost*, const Json&, Reply r) {
    auto out = std::make_shared<Json>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread([out, done] {
      CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
      try { *out = RecentItems(); } catch (...) { *out = Json::array(); }
      CoUninitialize();
      done->store(true);
    }).detach();
    auto poll = std::make_shared<std::function<void()>>();
    *poll = [out, done, r, poll] {
      if (!done->load()) { After(30, *poll); return; }
      R(r, *out);
    };
    After(15, *poll);
  }, true, false);
  C.on("start:painted", [](PageHost* from, const Json&, Reply) {
    if (from != g_sp.get()) return;
    g_painted = true; 
    if (!g_time.release) return;
    Log::d("start panel open (ms after Win release): received %.1f, placed %.1f, shown %.1f, foreground %.1f, painted %.1f%s",
           g_time.received, g_time.placed, g_time.shown, g_time.front, MsSince(g_time.release), g_time.cold ? " (first load)" : "");
    g_time.release = 0; }, false, false);
  C.on("start:power", [](PageHost* from, const Json& a, Reply) {
    if (!from || from != g_sp.get() || !a.size() || !a[0].is_string()) return;
    const std::string what = a[0].get<std::string>(); Hide(false); Power(what); }, false, false);
  C.on("start:act", [](PageHost* from, const Json& a, Reply) {
    if (!from || from != g_sp.get() || a.size() < 2 || !a[0].is_string() || !a[1].is_string()) return;
    const std::string act = a[0].get<std::string>();
    const std::wstring target = W(a[1].get<std::string>());
    if (act == "uninstall") {
      Hide(false);
      ShellExecuteW(nullptr, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL);
      return;
    }
    if (target.empty()) return;
    if (act == "admin") {
      Hide(false);
      AllowSetForegroundWindow(ASFW_ANY);
      std::wstring dir;
      size_t sl = target.find_last_of(L"\\/");
      if (sl != std::wstring::npos && sl >= 2) dir = target.substr(0, sl);
      ShellExecuteW(nullptr, L"runas", target.c_str(), nullptr, dir.empty() ? nullptr : dir.c_str(), SW_SHOWNORMAL);
    } else if (act == "locate") {
      Hide(false);
      std::wstring path = target;
      if (path.size() > 4 && _wcsicmp(path.c_str() + path.size() - 4, L".lnk") == 0) {
        Microsoft::WRL::ComPtr<IShellLinkW> sl;
        Microsoft::WRL::ComPtr<IPersistFile> pf;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl))) &&
            SUCCEEDED(sl.As(&pf)) && SUCCEEDED(pf->Load(path.c_str(), STGM_READ))) {
          wchar_t tp[MAX_PATH]{};
          if (SUCCEEDED(sl->GetPath(tp, MAX_PATH, nullptr, SLGP_RAWPATH)) && tp[0] && GetFileAttributesW(tp) != INVALID_FILE_ATTRIBUTES) {
            path = tp;
          }
        }
      }
      std::wstring param = L"/select,\"" + path + L"\"";
      ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    }
  }, false, false);
  app.cfg.onChange([](const std::string& k, const Json& v) {
    if (k == "startPanel") { const bool on = v.is_boolean() && v.get<bool>(); SetEnabled(on); if (on && g_thread.joinable() && !g_sp) Create(); }
    else if (k == "uiTheme") ApplyBackdrop();
  });
  if (app.cfg.getBool("startPanel", false)) {
    SetEnabled(true);
    After(1500, [] { if (g_thread.joinable() && !g_sp) Create(); });   // loaded in the background so the first press is quick
  }
}
}  // namespace dgn
DGN_REGISTER(startpanel, dgn::RegisterStartPanel);
