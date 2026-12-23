// Step 2 self-test (Dock): runs against the REAL Step 1 core (Config, Window, Bridge, WindowManager, Platform, Glass)
// with FakeOs implementing DockOs, a fake 2-display provider, and a fake desktop backend. Everything runs offscreen (-24000 px).
#include "../src/app.h"
#include "../src/core/cfg_api.h"
#include "../src/core/internal.h"
#include "../src/platform/window_impl.h"
#include "../src/kinds/dock/dock.h"
#include "../src/kinds/dock/dock_logic.h"
#include "../src/kinds/dock/dock_controller.h"
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstring>
#include <cmath>

namespace fs = std::filesystem;
using namespace dgn;
using namespace dgn::dock;

// ------------------------------------------------------------------ result table
struct Chk { std::string name; bool ok; std::string detail; };
static std::vector<Chk> g_res;
static void Ck(const std::string& name, bool ok, const std::string& detail = "") {
  g_res.push_back({name, ok, detail});
  printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : "  -- ", detail.c_str());
  fflush(stdout);
}

static bool Near(int a, int b, int t = 2) { return std::abs(a - b) <= t; }
static bool SameRect(Rect a, Rect b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.w, b.w) && Near(a.h, b.h); }
static Rect RealRect(HWND h) { RECT r; GetWindowRect(h, &r); return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }
static std::wstring WClass(HWND h) { wchar_t b[128]; int n = GetClassNameW(h, b, 128); return std::wstring(b, n > 0 ? n : 0); }
static std::string RectS(const Rect& r) { return std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.w) + "x" + std::to_string(r.h); }

// ------------------------------------------------------------------ fake displays + platform backend
static const HMONITOR kMon1 = (HMONITOR)(intptr_t)0x2001, kMon2 = (HMONITOR)(intptr_t)0x2002;
static std::vector<Display> FakeDisplays() {
  Display a; a.id = 1001; a.bounds = {0, 0, 1920, 1080}; a.workArea = {0, 0, 1920, 1040}; a.scale = 1.25; a.primary = true; a.mon = kMon1;
  Display b; b.id = 1002; b.bounds = {1920, 0, 1600, 900}; b.workArea = {1920, 0, 1600, 900}; b.scale = 1.0; b.primary = false; b.mon = kMon2;
  return {a, b};
}
struct FakePlat : PlatformBackend {
  std::vector<dgn::RawWin> raw; FgSnapshot fg; bool fsBusy = false; POINT cur{-5000, -5000}; bool down = false;
  int tbState = 2; bool tbVisible = true;
  std::vector<dgn::RawWin> rawWindows() override { return raw; }
  FgSnapshot foreground() override { return fg; }
  bool fullscreenBusy() override { return fsBusy; }
  HMONITOR monitorAt(int x, int) override { return x < 1920 ? kMon1 : kMon2; }
  POINT cursor() override { return cur; }
  bool leftDown() override { return down; }
  int taskbarState() override { return tbState; }
  bool taskbarVisible() override { return tbVisible; }
  int hideTaskbar(int prev, bool have) override { tbVisible = false; return have ? prev : tbState; }
  void restoreTaskbar(int prev, bool) override { tbVisible = true; tbState = prev; }
  void reserveTop(HWND, Rect, int) override {}
  void releaseBar(HWND) override {}
  void sendToBottom(HWND h) override { SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE); }
  void excludeFromCapture(HWND, bool) override {}
  uint32_t captureAffinity(HWND) override { return 0; }
  void keepThroughPeek(HWND) override {}
  int pushBelow(uint32_t, Rect, int) override { return 0; }
  long long nowMs() override { return (long long)GetTickCount64(); }
};

// ------------------------------------------------------------------ FakeOs (DockOs logic seam)
struct FakeOs : DockOs {
  std::vector<dock::RawWin> wins;
  std::map<std::string, std::string> descMap;
  std::map<std::string, ShortcutInfo> shortcuts;
  std::optional<std::vector<std::string>> pinFiles;
  std::vector<uint8_t> blob;
  std::vector<StoreApp> storeApps;
  std::vector<std::function<void()>> queue;
  std::function<void(const std::vector<int64_t>&, std::function<void(ThumbResult)>)> thumbHook;
  std::vector<int64_t> lastActivated, lastClosed;
  std::vector<std::string> launched;
  int iconCalls = 0, peekCalls = 0, peekOn = 0, peekOff = 0, dlCalls = 0, trashCalls = 0, thumbCalls = 0;
  int64_t peekTarget = 0;
  bool peekResult = true;
  POINT cur{-5000, -5000};
  bool down = false;

  uint32_t selfPid() override { return 9999; }
  std::vector<dock::RawWin> enumWindows() override { return wins; }
  void activate(const std::vector<int64_t>& h, bool) override { lastActivated = h; }
  void closeWindows(const std::vector<int64_t>& h) override { lastClosed = h; }
  void descriptions(const std::vector<std::string>& exes, std::function<void(std::map<std::string, std::string>)> cb) override {
    std::map<std::string, std::string> m;
    for (auto& e : exes) if (descMap.count(e)) m[e] = descMap[e];
    queue.push_back([cb, m] { cb(m); });
  }
  ShortcutInfo readShortcut(const std::string& lnk) override {
    auto it = shortcuts.find(lnk);
    return it == shortcuts.end() ? ShortcutInfo{} : it->second;
  }
  bool fileExists(const std::string&) override { return true; }
  std::string iconDataUrl(const std::string&, int) override {
    iconCalls++;
    return "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==";
  }
  std::string pngFileDataUrl(const std::string&) override {
    return "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";
  }
  std::optional<std::vector<std::string>> taskbarPinFiles() override { return pinFiles; }
  std::vector<uint8_t> taskbandBlob() override { return blob; }
  void queryStoreApps(const std::vector<std::string>&, std::function<void(std::vector<StoreApp>)> cb) override {
    auto s = storeApps;
    queue.push_back([cb, s] { cb(s); });
  }
  void launch(const std::string& t) override { launched.push_back(t); }
  void openRecycleBin() override { trashCalls++; }
  void openDownloads() override { dlCalls++; }
  bool peekLive(bool on, int64_t target, int64_t) override {
    peekCalls++;
    if (on) { peekOn++; peekTarget = target; } else { peekOff++; }
    return peekResult;
  }
  void captureThumbs(const std::vector<int64_t>& hw, std::function<void(ThumbResult)> cb) override {
    thumbCalls++;
    if (thumbHook) { thumbHook(hw, std::move(cb)); return; }
    ThumbResult r; r.listed = (int)hw.size();
    for (auto id : hw) r.thumbs[id] = "data:image/jpeg;base64,T_" + std::to_string(id);
    queue.push_back([cb, r] { cb(r); });
  }
  POINT cursor() override { return cur; }
  bool leftDown() override { return down; }
  void noteForeground() override {}
  std::string sysRoot() override { return "C:\\Windows"; }
  void pump() override {
    auto q = std::move(queue);
    queue.clear();
    for (auto& f : q) f();
  }
};

static std::vector<uint8_t> Utf16Blob(const std::vector<std::string>& items) {
  std::vector<uint8_t> out;
  for (auto& s : items) {
    out.push_back(0); out.push_back(0);
    for (char c : s) { out.push_back((uint8_t)c); out.push_back(0); }
    out.push_back(0); out.push_back(0);
  }
  return out;
}

static void StageLogic() {
  Ck("logic: LowerAscii & BaseName",
     LowerAscii("C:\\Foo\\BAR.EXE") == "c:\\foo\\bar.exe" && BaseName("C:\\Foo\\bar.exe") == "bar.exe");

  std::vector<dock::RawWin> rw = {
    {1, "C:\\App\\chrome.exe", false, "Tab A"},
    {2, "C:\\App\\chrome.exe", false, "Tab B"},
    {3, "C:\\Windows\\System32\\ApplicationFrameHost.exe", true, "Settings"},
    {4, "C:\\Windows\\System32\\ApplicationFrameHost.exe", true, "Calculator"},
    {5, "C:\\Windows\\SystemApps\\SearchHost.exe", false, "Search"},
  };
  auto gs = GroupWindows(rw);
  Ck("logic: GroupWindows groups regular by exe, Store frame by exe+title, skips shell host",
     gs.size() == 3 && gs[0].hwnds.size() == 2 && gs[1].title == "Settings" && gs[2].title == "Calculator",
     "groups=" + std::to_string(gs.size()));

  Ck("logic: FriendlyName prefers description, uses title for host/helper",
     FriendlyName("Google Chrome", "chrome", "Tab A") == "Google Chrome" &&
     FriendlyName("Application Frame Host", "applicationframehost", "Settings") == "Settings");

  auto blob = Utf16Blob({"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", "Chrome.lnk"});
  auto ids = ExtractAumids(blob);
  int64_t posCalc = BlobFind(blob, "Microsoft.WindowsCalculator_8wekyb3d8bbwe!App");
  int64_t posChr = BlobFind(blob, "Chrome.lnk");
  Ck("logic: ExtractAumids & BlobFind parse UTF-16LE Taskband blob",
     !ids.empty() && posCalc >= 0 && posChr > posCalc,
     "aumids=" + std::to_string(ids.size()));

  Lru<int> lru(3);
  lru.put("a", 1); lru.put("b", 2); lru.put("c", 3);
  lru.touch("a");  // a is now newest; b is oldest
  lru.put("d", 4); // evicts b
  Ck("logic: Lru eviction obeys touch recency",
     lru.size() == 3 && lru.has("a") && !lru.has("b") && lru.has("c") && lru.has("d"));
}

static int RunAll() {
  std::wstring verify = L"D:\\deskglass-native\\.verify\\step2";
  std::wstring profile = L"D:\\deskglass-native\\.test-profile\\step2";
  std::error_code ec;
  fs::create_directories(verify, ec);
  fs::create_directories(profile, ec);
  fs::remove(fs::path(profile) / L"config.json", ec);

  StageLogic();

  // ---- Real Step 1 Core (without Shell::start, so DockController owns dock windows & channels directly)
  Core core; CoreOpts o;
  o.selftest = true; o.shift = POINT{-24000, 0}; o.importElectron = false; o.dataDir = profile;
  WmSetDisplayProvider(core.wm, FakeDisplays);
  bool ok = InitCore(core, o);
  Ck("core: real Step 1 InitCore (WebView2 env, Config, WindowManager, Glass)", ok && EnvReady());
  if (!ok) return 2;

  auto fp = std::make_unique<FakePlat>(); FakePlat* plat = fp.get();
  core.plat.p->be = std::move(fp);

  // Stub cfg channels + broadcast (normally registered by Shell::registerChannels / onConfigChanged)
  core.bridge.on("cfg:all", [&](Window&, const Json&, Reply r) { r(core.cfg.all()); });
  core.bridge.on("cfg:get", [&](Window&, const Json& a, Reply r) { r(a.size() && a[0].is_string() ? core.cfg.get(a[0].get<std::string>()) : Json(nullptr)); });
  core.bridge.on("cfg:set", [&](Window&, const Json& a, Reply r) { if (a.size() >= 2 && a[0].is_string()) core.cfg.set(a[0].get<std::string>(), a[1]); r(true); });
  core.cfg.onChange([&](const std::string& k, const Json& v) { core.bridge.broadcastArgs("cfg:changed", {k, v}); });
  core.cfg.setQuiet("showDock", true);
  core.cfg.setQuiet("dockAll", true);
  core.cfg.setQuiet("dockRunning", true);
  core.cfg.setQuiet("dockPreview", true);
  core.cfg.setQuiet("dockAutoHide", false);
  core.cfg.setQuiet("dockFromTaskbar", true);
  core.cfg.setQuiet("uiTheme", "dark");

  FakeOs os;
  int64_t fakeNow = 10000;
  DockController ctl(core.app, os, [&] { return fakeNow; });
  ctl.start();

  // 1. Per-display dock windows & layout
  auto ds = FakeDisplays();
  bool ready = PumpUntil([&] {
    if (ctl.docks.size() != 2) return false;
    for (auto& d : ctl.docks) if (!d->w->ready()) return false;
    return true;
  }, 20000);
  Ck("dock: per-display windows created, pages loaded over https://dg.local/dock.html",
     ready && ctl.docks.size() == 2,
     "docks=" + std::to_string(ctl.docks.size()));

  auto dw1 = ctl.docks[0];
  auto dw2 = ctl.docks[1];
  if (dw1->display != 1001) std::swap(dw1, dw2);
  Ck("dock: real HWND bounds match dockRect (shifted offscreen)",
     SameRect(dw1->w->boundsPx(), ctl.dockRect(ds[0])) &&
     RealRect(dw1->w->hwnd()).x < -20000,
     RectS(RealRect(dw1->w->hwnd())));

  core.cfg.set("dockAll", false);
  Ck("dock: dockAll=false keeps only target display dock", ctl.docks.size() == 1);
  core.cfg.set("dockAll", true);
  PumpUntil([&] { return ctl.docks.size() == 2 && ctl.docks[0]->w->ready() && ctl.docks[1]->w->ready(); }, 15000);
  Ck("dock: dockAll=true recreates secondary dock", ctl.docks.size() == 2);
  dw1 = ctl.docks[0]; dw2 = ctl.docks[1];
  if (dw1->display != 1001) std::swap(dw1, dw2);

  // 2. Running apps polling + descriptions + pin/unpin
  os.wins = {
    {101, "C:\\Apps\\code.exe", false, "main.cpp"},
    {102, "C:\\Apps\\code.exe", false, "dock.h"},
    {201, "C:\\Apps\\note.exe", false, "notes.txt"},
  };
  os.descMap["C:\\Apps\\code.exe"] = "Visual Studio Code";
  os.descMap["C:\\Apps\\note.exe"] = "Notepad";
  ctl.pollRunning(true);
  ctl.tick();  // run async descriptions callback
  Ck("dock: pollRunning groups windows & resolves FileDescription",
     ctl.groups.size() == 2 && ctl.running.size() == 2 &&
     ctl.running[0]["name"] == "Visual Studio Code" && ctl.running[0]["n"] == 2,
     ctl.running.dump());

  // 3. Icon LRU cache bound (64)
  for (int i = 0; i < 70; i++) ctl.iconOf("C:\\Fake\\app" + std::to_string(i) + ".exe");
  Ck("dock: icon cache bounded to kIconMax (64)", ctl.icons.size() == kIconMax, "size=" + std::to_string(ctl.icons.size()));

  // 4. Taskbar pin sync with Store AUMID interleaving
  os.pinFiles = std::vector<std::string>{"C:\\Pins\\Chrome.lnk"};
  os.storeApps = {{"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", "Calculator", "C:\\logo.png", "C:\\calc.exe"}};
  os.blob = Utf16Blob({"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", "Chrome.lnk"});
  bool pinDone = false;
  ctl.syncTaskbarPins([&] { pinDone = true; });
  ctl.tick();
  Json pinned = core.cfg.get("pinned");
  Ck("dock: syncTaskbarPins interleaves Store app before Chrome.lnk",
     pinDone && pinned.is_array() && pinned.size() == 2 &&
     pinned[0]["name"] == "Calculator" && pinned[1]["name"] == "Chrome",
     pinned.dump());

  // 5. Preview card + flags.pv + Aero peek dwell (250 ms) & 3-miss end
  BridgeReceive(*dw1->w, "pv:state\n0\n[true]");
  Ck("dock: pv:state sets dw->pv and Window::flags.pv", dw1->pv && dw1->w->flags.pv);
  BridgeReceive(*dw1->w, "pv:cards\n0\n[[{\"id\":101,\"l\":10,\"t\":10,\"r\":200,\"b\":140}],{\"l\":0,\"t\":0,\"r\":220,\"b\":160}]");
  Rect wb = dw1->w->boundsPx(); double sc = dw1->w->scale();
  os.cur = {wb.x + (int)(50 * sc), wb.y + (int)(50 * sc)};
  ctl.peekStep();
  fakeNow += 200; ctl.peekStep();
  bool notYet = !ctl.livePeek;
  fakeNow += 60; ctl.peekStep();
  bool started = ctl.livePeek && os.peekOn == 1 && os.peekTarget == 101;
  fakeNow += 160; ctl.peekStep();
  bool reasserted = os.peekOn == 2;
  os.cur = {-5000, -5000};
  ctl.peekStep(); ctl.peekStep(); ctl.peekStep();
  bool ended = !ctl.livePeek && os.peekOff == 1;
  Ck("dock: Aero peek dwell 250ms, re-assert 150ms, ends after 3 misses",
     notYet && started && reasserted && ended,
     "on=" + std::to_string(os.peekOn) + " off=" + std::to_string(os.peekOff));

  // 6. Fullscreen skipped while pv card is open, applies when closed
  FgSnapshot fg; fg.have = true; fg.h = (HWND)0x5555; fg.exe = L"C:\\games\\game.exe"; fg.rc = {0, 0, 1920, 1080};
  plat->fg = fg; plat->fsBusy = true;
  ctl.checkFullscreen();
  bool skippedWhilePv = ctl.fsDisplays.empty();
  BridgeReceive(*dw1->w, "pv:state\n0\n[false]");
  ctl.checkFullscreen();
  bool hidOnFs = ctl.fsDisplays.count(1001) == 1 && !ctl.fsDisplays.count(1002);
  plat->fg = FgSnapshot(); plat->fsBusy = false;
  ctl.checkFullscreen();
  Ck("dock: fullscreen skipped while card open, hides only target dock after close",
     skippedWhilePv && hidOnFs && ctl.fsDisplays.empty());

  // 7. Thumbnails: timeout (6s) does not block later refresh
  os.thumbHook = [](const std::vector<int64_t>&, std::function<void(ThumbResult)>) { /* hang on purpose */ };
  fakeNow += 2000;
  std::string codeKey = ctl.groups[0].key;
  BridgeReceive(*dw1->w, "pv:windows\n1\n" + Json::array({codeKey, true}).dump());
  int callsBefore = os.thumbCalls;
  fakeNow += 6100; ctl.tick();  // trigger 6 s timeout
  os.thumbHook = nullptr;
  BridgeReceive(*dw1->w, "pv:windows\n2\n" + Json::array({codeKey, true}).dump());
  ctl.tick();
  Ck("dock: thumbnail capture 6s timeout recovers for next refresh",
     os.thumbCalls == callsBefore + 1 && ctl.thumbCache.count(101) > 0,
     "calls=" + std::to_string(os.thumbCalls) + " cached=" + std::to_string(ctl.thumbCache.size()));

  // 8. Context menu action execution
  bool lpCalled = false;
  hooks().launchpad = [&](bool open) { lpCalled = open; };
  BridgeReceive(*dw1->w, "dock:menu\n0\n[{\"kind\":\"lp\"},{\"x\":10,\"y\":10}]");
  BridgeReceive(*dw1->w, "dock:menu:do\n0\n[0]");
  Ck("dock: context menu 'lp' invokes launchpad hook", lpCalled);

  // 9. Glass backers via real Bridge & real DGNativeBacker under dock HWND
  core.cfg.set("uiTheme", "glass");
  fakeNow += 500; ctl.tick();
  BridgeReceive(*dw1->w, "glass-rects\n0\n[{\"dock\":{\"l\":100,\"t\":200,\"w\":400,\"h\":68,\"r\":22}}]");
  HWND below = GetWindow(dw1->w->hwnd(), GW_HWNDNEXT);
  bool isBacker = below && WClass(below) == L"DGNativeBacker" && IsWindowVisible(below);
  core.cfg.set("uiTheme", "dark");
  Ck("dock: real DGNativeBacker placed directly under dock in glass theme and hidden in dark",
     isBacker && (!dw1->bk.count("dock") || !dw1->bk["dock"].shown),
     isBacker ? RectS(RealRect(below)) : "no backer");

  // 10. Real WebView2 renders of ui/dock.html in dark & glass themes
  core.cfg.set("uiTheme", "dark");
  PumpFor(600);
  bool capDarkDone = false, capDarkOk = false;
  dw1->w->capturePng(verify + L"\\dock-dark.png", [&](bool k) { capDarkOk = k; capDarkDone = true; });
  PumpUntil([&] { return capDarkDone; }, 15000);

  core.cfg.set("uiTheme", "glass");
  PumpFor(600);
  bool capGlassDone = false, capGlassOk = false;
  dw1->w->capturePng(verify + L"\\dock-glass.png", [&](bool k) { capGlassOk = k; capGlassDone = true; });
  PumpUntil([&] { return capGlassDone; }, 15000);
  Ck("dock: WebView2 render PNGs captured (dark + glass)",
     capDarkOk && capGlassOk && fs::exists(verify + L"\\dock-dark.png") && fs::exists(verify + L"\\dock-glass.png"));

  // Cleanup
  for (auto& d : std::vector<std::shared_ptr<DockController::DockWin>>(ctl.docks)) {
    for (auto& kv : d->bk) if (kv.second.id) core.glass.destroy(kv.second.id);
    if (d->w && d->w->alive()) core.wm.destroy(d->w);
  }
  ctl.docks.clear();
  PumpFor(250);
  ShutdownCore(core);

  int fails = 0; Json arr = Json::array();
  for (auto& c : g_res) { if (!c.ok) fails++; arr.push_back({{"name", c.name}, {"pass", c.ok}, {"detail", c.detail}}); }
  std::ofstream(fs::path(verify) / L"results.json") << Json{{"pass", (int)g_res.size() - fails}, {"fail", fails}, {"checks", arr}}.dump(2);
  printf("\nStep 2 summary: %d passed, %d failed\n", (int)g_res.size() - fails, fails);
  return fails ? 1 : 0;
}

int wmain() { return RunAll(); }
