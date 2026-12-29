#include <thread>
#include <cstdio>
#include "adapter.h"
#include "sysinfo.h"
#include "../../core/registry.h"
#include <shellapi.h>
#include <map>

namespace dgn::s3 {
Integration& GlobalIntegration() { static Integration i; return i; }

namespace {
struct RealWin : IWin {
  Window* w; bool shown_ = false;
  explicit RealWin(Window* w_) : w(w_) {}
  int64_t displayId() const override { return w->displayId(); }
  HWND hwnd() const override { return w->hwnd(); }
  void setBoundsPx(Rect r) override { w->setBoundsPx(r); }
  Rect boundsPx() const override { return w->boundsPx(); }
  void show() override { w->show(true); shown_ = true; }
  void hide() override { w->hide(); shown_ = false; }
  bool shown() const override { return shown_; }
  void send(const std::string& ch, const Json& p) override { w->send(ch, p); }
  std::vector<Rect> hitRectsDip() const override { return w->hitRects(); }
  bool alive() const override { return w->alive(); }
};

struct RealEnv;
}  // namespace

struct Shared::Impl {
  App& app; std::map<Window*, std::shared_ptr<RealWin>> wins; std::map<int, std::shared_ptr<bool>> timers; int nextTimer = 1;
  explicit Impl(App& a) : app(a) {}
  std::shared_ptr<RealWin> wrap(Window* w) { auto& s = wins[w]; if (!s) s = std::make_shared<RealWin>(w); return s; }
};

namespace {
struct RealEnv : IEnv {
  Shared::Impl& I; struct G : IGlass {
    Glass& g; explicit G(Glass& g_) : g(g_) {}
    int create(const std::string& k) override { return g.create(k); }
    void place(int id, Rect px, double r, HWND u) override { g.place(id, px, r, u); }
    void show(int id, bool on) override { g.show(id, on); }
    void destroy(int id) override { g.destroy(id); }
  } glass_;
  explicit RealEnv(Shared::Impl& i) : I(i), glass_(i.app.glass) {}
  std::vector<Display> displays() override { return I.app.wm.displays(); }
  Display target() override { return I.app.wm.targetDisplay(); }
  std::shared_ptr<IWin> createWindow(const std::string& kind, int64_t id, Rect px, const std::string& page) override {
    Window* w = I.app.wm.create(kind, id, px, page); return w ? I.wrap(w) : nullptr;
  }
  void destroyWindow(const std::shared_ptr<IWin>& w) override {
    auto* rw = static_cast<RealWin*>(w.get()); if (!rw) return; Window* raw = rw->w; I.wins.erase(raw); I.app.wm.destroy(raw);
  }
  std::vector<Platform::ZWin> zWindows() override { return I.app.plat.zWindows(); }
  SettingsWin settings() override {
    SettingsWin s; Window* w = I.app.wm.get("settings"); if (!w || !w->alive()) return s;
    HWND h = w->hwnd(); if (!h || !IsWindow(h)) return s;
    s.present = true; s.h = h; s.visible = IsWindowVisible(h) && !IsIconic(h); s.max = IsZoomed(h) != FALSE; s.mon = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    s.above = [h](HWND other) { for (HWND p = GetWindow(h, GW_HWNDPREV); p; p = GetWindow(p, GW_HWNDPREV)) if (p == other) return false; return true; };
    return s;
  }
  bool fullscreenOn(int64_t id) override { return I.app.plat.fullscreenOn(id); }
  void reserveTop(HWND h, Rect rc, int hp) override { I.app.plat.reserveTop(h, rc, hp); }
  void releaseBar(HWND h) override { I.app.plat.releaseBar(h); }
  POINT cursor() override { POINT p{}; GetCursorPos(&p); return p; }
  bool leftDown() override { return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0; }
  Json cfg(const std::string& k) override { return I.app.cfg.get(k); }
  int every(int ms, std::function<void()> fn) override {
    int id = I.nextTimer++; auto alive = std::make_shared<bool>(true); I.timers[id] = alive;
    I.app.wm.onTick(ms, [alive, fn] { if (*alive) fn(); }); return id;
  }
  void cancel(int id) override { auto it = I.timers.find(id); if (it != I.timers.end()) { *it->second = false; I.timers.erase(it); } }
  IGlass& glass() override { return glass_; }
  void log(const std::string& s) override { Log::d("%s", s.c_str()); }
};

struct RealBus : IBus {
  Shared::Impl& I; explicit RealBus(Shared::Impl& i) : I(i) {}
  void on(const std::string& ch, Fn fn) override {
    Shared::Impl* p = &I;
    I.app.bridge.on(ch, [p, fn](Window& w, const Json& a, Reply r) { auto rw = p->wrap(&w); fn(*rw, a, r); });
  }
  void onSend(const std::string& ch, SendFn fn) override {
    Shared::Impl* p = &I;
    I.app.bridge.onSend(ch, [p, fn](Window& w, const Json& a) { auto rw = p->wrap(&w); fn(*rw, a); });
  }
  void broadcast(const std::string& kind, const std::string& ch, const Json& p) override { I.app.bridge.broadcast(kind, ch, p); }
  void broadcastAll(const std::string& ch, const Json& p) override { I.app.bridge.broadcastAll(ch, p); }
};
}  // namespace

static std::unique_ptr<RealEnv> g_env; static std::unique_ptr<RealBus> g_bus; static std::unique_ptr<PrivacyDetector> g_priv; static std::unique_ptr<Services> g_svc;
Shared::Shared(App& a) : impl(std::make_unique<Impl>(a)) { g_env = std::make_unique<RealEnv>(*impl); g_bus = std::make_unique<RealBus>(*impl); }
IEnv& Shared::env() { return *g_env; }
IBus& Shared::bus() { return *g_bus; }

static void RestartSelf() {
  auto& hk = GetHooks();
  if (hk.prepareHandover) { try { hk.prepareHandover(); } catch (...) {} }
  wchar_t exe[MAX_PATH]{};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring p = exe;
  std::wstring dir = p.substr(0, p.find_last_of(L"\\/"));
  std::wstring target = dir + L"\\Auradesktop.exe";
  if (GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES) target = p;
  DWORD pid = GetCurrentProcessId();
  // Wait until this exact PID finishes exiting (up to 15s) before launching the new instance,
  // avoiding the single-instance mutex race that previously aborted restarts.
  std::wstring ps = L"-NoProfile -WindowStyle Hidden -Command \"Wait-Process -Id " + std::to_wstring(pid) +
                    L" -Timeout 60 -ErrorAction SilentlyContinue; Start-Sleep -Milliseconds 300; Start-Process -FilePath '" + target + L"'; " +
                    // the new one did not come up (or died at once): try once more
                    L"Start-Sleep -Seconds 4; if (-not (Get-Process Auradesktop -ErrorAction SilentlyContinue)) { Start-Process -FilePath '" + target + L"' }\"";
  ShellExecuteW(nullptr, L"open", L"powershell.exe", ps.c_str(), dir.c_str(), SW_HIDE);
  // A shutdown that hangs would leave the restart waiting for ever: end this process after 8 s. (A clean exit gets
  // there first.)
  std::thread([] {
    Sleep(8000);
    TerminateProcess(GetCurrentProcess(), 0);
  }).detach();
}

static void DoSystemSleep() {
  using SuspendFn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);
  HMODULE m = LoadLibraryW(L"powrprof.dll");
  if (!m) return;
  if (auto fn = (SuspendFn)GetProcAddress(m, "SetSuspendState")) fn(FALSE, FALSE, FALSE);
  FreeLibrary(m);
}

static void DoBarMenu(const std::string& act) {
  auto& g = GlobalIntegration(); auto& hk = GetHooks();
  if (act == "launchpad") { if (g.openLaunchpad) g.openLaunchpad(); else if (hk.openLaunchpad) hk.openLaunchpad(); }
  else if (act == "start") RealSys().pressWinKey();
  else if (act == "settings") { if (g.openSettings) g.openSettings(); else if (hk.openSettings) hk.openSettings(); }
  else if (act == "restart") { RestartSelf(); if (g.quit) g.quit(); else if (hk.quit) hk.quit(); else PostQuitMessage(0); }
  else if (act == "quit") { if (g.quit) g.quit(); else if (hk.quit) hk.quit(); else PostQuitMessage(0); }
  else if (act == "sleep") { DoSystemSleep(); }
  else if (act == "lock") { LockWorkStation(); }
  else if (act == "sys-restart") {
    if (MessageBoxW(nullptr, L"\u78ba\u5b9a\u8981\u91cd\u65b0\u555f\u52d5\u96fb\u8166\u55ce\uff1f", L"Auradesktop", MB_OKCANCEL | MB_ICONQUESTION | MB_TOPMOST) == IDOK)
      ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
  }
  else if (act == "sys-shutdown") {
    if (MessageBoxW(nullptr, L"\u78ba\u5b9a\u8981\u95dc\u9589\u96fb\u8166\u55ce\uff1f", L"Auradesktop", MB_OKCANCEL | MB_ICONQUESTION | MB_TOPMOST) == IDOK)
      ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
  }
  else if (act == "logout") {
    if (MessageBoxW(nullptr, L"\u78ba\u5b9a\u8981\u767b\u51fa\u76ee\u524d\u4f7f\u7528\u8005\u55ce\uff1f", L"Auradesktop", MB_OKCANCEL | MB_ICONQUESTION | MB_TOPMOST) == IDOK)
      ExitWindowsEx(EWX_LOGOFF, 0);
  }
}

static void PopupBarMenu(HWND owner) {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, 2, L"Windows \u958b\u59cb\u9078\u55ae");        // Windows 開始選單
  AppendMenuW(m, MF_STRING, 3, L"Auradesktop \u63a7\u5236\u4ecb\u9762\u2026");  // Auradesktop 控制介面…
  AppendMenuW(m, MF_STRING, 5, L"\u91cd\u65b0\u555f\u52d5 Auradesktop");      // 重新啟動 Auradesktop
  AppendMenuW(m, MF_STRING, 4, L"\u96e2\u958b Auradesktop");                  // 離開 Auradesktop
  POINT p; GetCursorPos(&p);
  int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, owner, nullptr); DestroyMenu(m);
  if (c == 2) DoBarMenu("start");
  else if (c == 3) DoBarMenu("settings");
  else if (c == 5) DoBarMenu("restart");
  else if (c == 4) DoBarMenu("quit");
}

void Shared::ensureServices() {
  if (svc) return;
  g_priv = std::make_unique<PrivacyDetector>(RealReg(), RealProcs(), RealNames());
  Hooks h; h.showBarMenu = PopupBarMenu; h.barMenuDo = DoBarMenu;
  h.barVisible = [this] { return mb ? mb->anyShown() : true; };
  h.barTucked = [this] { return mb ? mb->primaryCond() : false; };
  h.pageAsked = [this](IWin& w) { if (mb) mb->resend(w); };
  g_svc = std::make_unique<Services>(*g_env, *g_bus, RealSys(), RealAudio(), RealMedia(), *g_priv, h);
  svc = g_svc.get(); svc->start();
}

Shared& GetShared(App& a) { static std::unique_ptr<Shared> s; if (!s) s = std::make_unique<Shared>(a); return *s; }
}  // namespace dgn::s3
