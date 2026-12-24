// selftest_step1.exe: the checks of step 1. Everything runs off screen (every real HWND is shifted by -24000 px), with a fake
// desktop backend (cursor, window list, foreground, taskbar) and a fake two-display layout. The real cursor is never moved,
// the real taskbar / appbar never touched. Output: a table on stdout and D:\deskglass-native\.verify\step1\results.json.
//   selftest_step1.exe                       run everything
//   The pages come from <exe folder>\ui; an exe built somewhere else needs DGN_UI_DIR=<repo>\ui.
//   selftest_step1.exe --single-probe <mutex> [signal]     child mode for the single-instance check
//   selftest_step1.exe --tb-watchdog ...     child mode for the watchdog check (same as Auradesktop.exe)
#include "app.h"
#include "core/geometry.h"
#include "core/cfg_api.h"
#include "platform/window_impl.h"
#include <wincodec.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <set>
#include <cstdio>

namespace fs = std::filesystem;
using namespace dgn;

// ------------------------------------------------------------------ result table
struct Chk { std::string name; bool ok; std::string detail; };
static std::vector<Chk> g_res;
static Json g_metrics = Json::object();
static void Ck(const std::string& name, bool ok, const std::string& detail = "") {
  g_res.push_back({name, ok, detail});
  printf("[%s] %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : "  -- ", detail.c_str()); fflush(stdout);
}
static std::string Hex(unsigned v) { char b[32]; snprintf(b, sizeof b, "0x%x", v); return b; }

// ------------------------------------------------------------------ fake desktop
static const HMONITOR kMon1 = (HMONITOR)(intptr_t)0x1001, kMon2 = (HMONITOR)(intptr_t)0x1002;
static std::vector<Display> FakeDisplays() {
  Display a; a.id = 1001; a.bounds = {0, 0, 1920, 1080}; a.workArea = {0, 0, 1920, 1040}; a.scale = 1.25; a.primary = true; a.mon = kMon1;
  Display b; b.id = 1002; b.bounds = {1920, 0, 1600, 900}; b.workArea = {1920, 0, 1600, 900}; b.scale = 1.0; b.primary = false; b.mon = kMon2;
  return {a, b};
}
struct Fake : PlatformBackend {
  std::vector<RawWin> raw; FgSnapshot fg; bool fsBusy = false; POINT cur{-5000, -5000}; bool down = false;
  int tbState = 2; bool tbVisible = true; int hideCalls = 0, restoreCalls = 0, lastRestore = -99, reserveCalls = 0, releaseCalls = 0, bottomCalls = 0, peekCalls = 0;
  std::map<HWND, uint32_t> aff; int excludeCalls = 0;
  std::vector<RawWin> rawWindows() override { return raw; }
  FgSnapshot foreground() override { return fg; }
  bool fullscreenBusy() override { return fsBusy; }
  HMONITOR monitorAt(int x, int) override { return x < 1920 ? kMon1 : kMon2; }
  POINT cursor() override { return cur; }
  bool leftDown() override { return down; }
  int taskbarState() override { return tbState; }
  bool taskbarVisible() override { return tbVisible; }
  int hideTaskbar(int prev, bool have) override { hideCalls++; int p = have ? prev : tbState; tbVisible = false; tbState |= 1; return p; }
  void restoreTaskbar(int prev, bool have) override { restoreCalls++; lastRestore = have ? prev : -1; tbVisible = true; tbState = prev; }
  void reserveTop(HWND, Rect, int) override { reserveCalls++; }
  void releaseBar(HWND) override { releaseCalls++; }
  void sendToBottom(HWND h) override { bottomCalls++; SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE); }
  void excludeFromCapture(HWND h, bool on) override { excludeCalls++; aff[h] = on ? 0x11 : 0; }
  uint32_t captureAffinity(HWND h) override { auto it = aff.find(h); return it == aff.end() ? 0 : it->second; }
  void keepThroughPeek(HWND) override { peekCalls++; }
  int pushBelow(uint32_t, Rect, int) override { return 0; }
  long long nowMs() override { return (long long)GetTickCount64(); }
};
static Fake* g_fake = nullptr;

// ------------------------------------------------------------------ page reports
static std::map<std::string, Json> g_rep; static std::vector<std::string> g_pingSeen;
static bool WaitRep(const std::string& n, int ms = 15000) { return PumpUntil([&] { return g_rep.count(n) > 0; }, ms); }
static Json Rep(const std::string& n) { auto it = g_rep.find(n); return it == g_rep.end() ? Json(nullptr) : it->second; }

// ------------------------------------------------------------------ helpers
static std::wstring SelfPath() { wchar_t b[MAX_PATH]; GetModuleFileNameW(nullptr, b, MAX_PATH); return b; }
static std::wstring WClass(HWND h) { wchar_t b[128]; int n = GetClassNameW(h, b, 128); return std::wstring(b, n > 0 ? n : 0); }
static LONG_PTR Ex(HWND h) { return GetWindowLongPtrW(h, GWL_EXSTYLE); }
static bool Near(int a, int b, int t = 2) { return std::abs(a - b) <= t; }
static std::string RectS(const Rect& r) { return std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.w) + "x" + std::to_string(r.h); }
static Rect RealRect(HWND h) { RECT r; GetWindowRect(h, &r); return {r.left, r.top, r.right - r.left, r.bottom - r.top}; }
static bool SameRect(Rect a, Rect b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.w, b.w) && Near(a.h, b.h); }
static Rect Shifted(Rect r) { r.x += S().shift.x; r.y += S().shift.y; return r; }
static bool Visible(Window* w) { return w && w->alive() && IsWindowVisible(w->hwnd()); }
static std::string Slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::ostringstream o; o << f.rdbuf(); return o.str(); }
static std::string FileHash(const fs::path& p) { std::string s = Slurp(p); uint64_t h = 1469598103934665603ull; for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; } return std::to_string(s.size()) + ":" + std::to_string(h); }
static HWND FindVisibleBacker() {
  HWND found = nullptr;
  EnumWindows([](HWND h, LPARAM lp) -> BOOL { DWORD pid; GetWindowThreadProcessId(h, &pid); if (pid == GetCurrentProcessId() && WClass(h) == L"DGNativeBacker" && IsWindowVisible(h)) *(HWND*)lp = h; return TRUE; }, (LPARAM)&found);
  return found;
}

static int RunChild(const std::wstring& args, DWORD timeoutMs) {
  std::wstring cl = L"\"" + SelfPath() + L"\" " + args; STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
  if (!CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
  DWORD w = WaitForSingleObject(pi.hProcess, timeoutMs); DWORD code = 99; if (w == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 98);   // our own child
  CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return (int)code;
}

// pixels of a PNG through WIC (BGRA)
static bool LoadPng(const std::wstring& path, UINT& w, UINT& h, std::vector<BYTE>& px) {
  IWICImagingFactory* f = nullptr; if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
  IWICBitmapDecoder* d = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr; bool ok = false;
  if (SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
      SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
    cv->GetSize(&w, &h); px.resize((size_t)w * h * 4); ok = SUCCEEDED(cv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()));
  }
  if (cv) cv->Release();
  if (fr) fr->Release();
  if (d) d->Release();
  f->Release(); return ok;
}

// process tree memory (our process + every descendant: the WebView2 runtime)
static Json TreeMemory() {
  DWORD self = GetCurrentProcessId(); std::map<DWORD, DWORD> parent;
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); PROCESSENTRY32W e{sizeof e};
  if (Process32FirstW(s, &e)) do { parent[e.th32ProcessID] = e.th32ParentProcessID; } while (Process32NextW(s, &e));
  CloseHandle(s);
  std::set<DWORD> tree{self}; bool grew = true;
  while (grew) { grew = false; for (auto& p : parent) if (!tree.count(p.first) && tree.count(p.second)) { tree.insert(p.first); grew = true; } }
  double priv = 0, ws = 0, own = 0; int n = 0;
  for (DWORD pid : tree) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) continue;
    PROCESS_MEMORY_COUNTERS_EX c{sizeof c}; if (GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&c, sizeof c)) { priv += c.PrivateUsage / 1048576.0; ws += c.WorkingSetSize / 1048576.0; if (pid == self) own = c.PrivateUsage / 1048576.0; n++; }
    CloseHandle(h);
  }
  return Json{{"processes", n}, {"privateMB", std::round(priv * 10) / 10}, {"workingSetMB", std::round(ws * 10) / 10}, {"ownPrivateMB", std::round(own * 10) / 10}};
}

// the key paths of window.dg (golden for the shim). The Electron preload.js this was once read from no longer exists, so this is
// a snapshot of the shim in platform/dg_shim.cpp taken on 2026-12-23: a name removed from the shim fails the test.
static const char* kDgSurface[] = {
  "cfg.get", "cfg.all", "cfg.set", "cfg.onChange", "media.cmd", "media.last", "media.open", "media.on", "ignoreMouse", "hitRects", "glassRects", "launch", "icon", "appList",
  "launchpad", "pathOf", "pin", "unpin", "autostart.get", "autostart.set", "log", "admin.get", "admin.set", "openSettings", "dockExtra", "displays", "dockMenu", "onDockMenu",
  "dockMenuDo", "running", "onRunning", "activate", "onLevel", "fg", "onFg", "menubarMenu", "menubarMenuDo", "onMbTuck", "onMbOutside", "vol.get", "vol.set", "vol.mute", "vol.on",
  "notifList", "island.state", "island.onClose", "outDev.list", "outDev.set", "ime.on", "ime.toggle", "privacy.get", "privacy.apps", "privacy.on", "apps.get", "apps.on",
  "apps.vol", "apps.mute", "pv.windows", "pv.activate", "pv.close", "pv.state", "pv.onDismiss", "pv.inside", "pv.cards", "pv.onThumbs", "pv.onPeeking", "widgetsSize",
  "widgetsActive", "widgetsMode", "wdPerf", "wdWeather", "wdDrag", "wdBounds", "widgetsFullSize", "wall.get", "wall.onChange", "wall.onMove", "mbExpand", "bright.get",
  "bright.set", "netInfo", "startup.list", "startup.open", "startup.action", "sys", "onWinFocus", "onPeek", "onOverlay", "update.info", "update.check", "update.download",
  "update.apply", "update.onProgress", "launchpadDone", "onLaunchpadHide", "onLaunchpadShow",
};

static std::wstring g_verify, g_profile;

// ------------------------------------------------------------------ A: pure logic and config
static void StageConfig() {
  fs::path dir = fs::path(g_profile) / L"cfgtest"; std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir);
  std::string path = U8((dir / L"config.json").wstring());
  {
    Config c; ConfigInit(c, path, "C:\\Windows");
    Ck("config: defaults", c.getInt("dockSize") == 52 && c.getStr("taskbar") == "off" && c.getBool("showDock") && c.get("pinned").size() == 3 && c.getStr("widgetsSide") == "right" && c.getStr("uiTheme") == "gaussian" && c.get("tbPrev").is_null(),
       "dockSize=" + std::to_string(c.getInt("dockSize")) + " keys=" + std::to_string(c.all().size()));
    int fired = 0; std::string lastK; Json lastV; int id = c.onChange([&](const std::string& k, const Json& v) { fired++; lastK = k; lastV = v; });
    c.set("dockSize", 40); c.set("taskbar", "blur");
    Ck("config: set persists atomically and fires onChange", fired == 2 && lastK == "taskbar" && lastV == "blur" && fs::exists(dir / L"config.json") && !fs::exists(dir / L"config.json.tmp"));
    c.setQuiet("tbPrev", 3); Ck("config: setQuiet does not notify", fired == 2);
    c.removeListener(id); c.set("dockSize", 41); Ck("config: removeListener", fired == 2);
    Config c2; ConfigInit(c2, path, "C:\\Windows"); bool loaded = ConfigLoad(c2);
    Ck("config: reload from disk", loaded && c2.getInt("dockSize") == 41 && c2.getStr("taskbar") == "blur" && c2.getInt("tbPrev") == 3 && c2.getBool("capturableV1"));
  }
  {
    std::ofstream(dir / L"c2.json") << R"({"dockSize": 99, "hideFromCapture": true, "myExtra": [1,2]})";
    Config c; ConfigInit(c, U8((dir / L"c2.json").wstring()), "C:\\Windows"); bool ok = ConfigLoad(c);
    Ck("config: dockSize clamped to 36..54, hideFromCapture reset once, unknown keys kept", ok && c.getInt("dockSize") == 54 && !c.getBool("hideFromCapture") && c.get("myExtra").size() == 2);
    std::ofstream(dir / L"bad.json") << "{ not json";
    Config d; ConfigInit(d, U8((dir / L"bad.json").wstring()), "C:\\Windows");
    Ck("config: corrupt file -> defaults, no crash", !ConfigLoad(d) && d.getInt("dockSize") == 52);
  }
  {
    fs::path src = dir / L"electron.json"; std::ofstream(src, std::ios::binary) << "\xEF\xBB\xBF" << R"({"dockSize": 44, "taskbar": "acrylic", "pinned": [{"name":"X","target":"C:\\x.exe"}], "futureKey": 7})";
    std::string h0 = FileHash(src); Config c; ConfigInit(c, U8((dir / L"imp.json").wstring()), "C:\\Windows");
    int n = ConfigImport(c, U8(src.wstring()));
    Ck("config: Electron import (BOM) copies keys, keeps defaults for the rest, source unchanged", n == 4 && c.getInt("dockSize") == 44 && c.getStr("taskbar") == "acrylic" && c.get("pinned").size() == 1 && c.getInt("futureKey") == 7 && !c.getBool("showWidgets", true) && FileHash(src) == h0 && fs::exists(dir / L"imp.json"));
    wchar_t ap[MAX_PATH]; DWORD l = GetEnvironmentVariableW(L"APPDATA", ap, MAX_PATH); fs::path real = fs::path(std::wstring(ap, l)) / L"deskglass" / L"config.json";
    if (fs::exists(real)) {
      std::string rh = FileHash(real); Config e; ConfigInit(e, U8((dir / L"real-import.json").wstring()), "C:\\Windows"); int k = ConfigImport(e, U8(real.wstring()));
      Ck("config: import of the real Electron config.json (read only)", k > 5 && FileHash(real) == rh && e.get("pinned").is_array(), std::to_string(k) + " keys, pinned=" + std::to_string(e.get("pinned").size()));
    } else Ck("config: import of the real Electron config.json (read only)", true, "no Electron config on this machine: skipped");
  }
}
static void StageLogic() {
  std::vector<RawWin> raw; auto mk = [](HWND h, Rect rc, uint32_t style, uint32_t ex, uint32_t pid) { RawWin r; r.h = h; r.rc = rc; r.style = style; r.exStyle = ex; r.pid = pid; r.mon = kMon1; r.monRect = {0, 0, 1920, 1080}; r.cls = L"Chrome_WidgetWin_1"; r.exe = L"C:\\a\\app.exe"; return r; };
  raw.push_back(mk((HWND)1, {0, 0, 1920, 1040}, 0xC00000, 0, 10));
  raw.push_back(mk((HWND)2, {0, 0, 300, 300}, 0xC00000, WS_EX_TOOLWINDOW, 10));
  raw.push_back(mk((HWND)3, {0, 0, 300, 300}, 0xC00000, WS_EX_TRANSPARENT, 10));
  raw.push_back(mk((HWND)4, {0, 0, 300, 300}, 0xC00000, 0, 77));
  raw.push_back(mk((HWND)5, {0, 0, 20, 20}, 0xC00000, 0, 10));
  RawWin sh = mk((HWND)6, {0, 0, 1920, 40}, 0, 0, 10); sh.cls = L"Shell_TrayWnd"; raw.push_back(sh);
  RawWin cl = mk((HWND)7, {0, 0, 900, 900}, 0xC00000, 0, 10); cl.cloaked = true; raw.push_back(cl);
  raw.push_back(mk((HWND)8, {0, 0, 900, 900}, 0xC00000, 0, 77));
  auto z = FilterZ(raw, 77, (HWND)8);
  Ck("logic: z-order filter (tool / click-through / own / tiny / shell / cloaked dropped, own settings window kept)", z.size() == 2 && z[0].h == (HWND)1 && z[0].main && z[1].h == (HWND)8, "kept=" + std::to_string(z.size()));
  FullscreenInput in; in.displays = FakeDisplays();
  in.haveFg = true; in.fgExe = L"C:\\g\\game.exe"; in.fgRect = Rect{0, 0, 1920, 1080};
  auto fs1 = DecideFullscreen(in); Ck("logic: borderless fullscreen window covers display 1", fs1 && *fs1 == 1001);
  in.fgRect = Rect{1920, 0, 1600, 900}; in.busy = true; auto fs2 = DecideFullscreen(in); Ck("logic: fullscreen on display 2 (nearest display)", fs2 && *fs2 == 1002);
  in.fgMaximized = true; in.fgRect = Rect{0, 0, 1920, 1040}; in.haveFg = false; Ck("logic: a merely maximised window is not fullscreen", !DecideFullscreen(in));
  {
    FullscreenInput m = in; m.haveFg = true; m.fgExe = L"C:\\g\\game.exe"; m.fgMaximized = true; m.fgRect = Rect{0, 0, 1920, 1080};
    m.busy = false; Ck("logic: framed maximised window covering the display (taskbar hidden) is not fullscreen", !DecideFullscreen(m));
    m.busy = true; Ck("logic: same while the shell reports busy", !DecideFullscreen(m));
    m.fgFrameless = true; auto f1 = DecideFullscreen(m); Ck("logic: frameless maximised window covering the display is fullscreen (busy)", f1 && *f1 == 1001);
    m.busy = false; auto f2 = DecideFullscreen(m); Ck("logic: frameless maximised window covering the display is fullscreen", f2 && *f2 == 1001);
    m.fgRect = Rect{0, 0, 1920, 1040}; Ck("logic: frameless maximised window leaving the taskbar area is not fullscreen", !DecideFullscreen(m));
  }
  in.fgMaximized = false; in.haveFg = true; in.fgExe = L"C:\\Windows\\explorer.exe"; in.busy = false; in.fgRect = Rect{0, 0, 1920, 1080}; Ck("logic: explorer.exe full-size window ignored", !DecideFullscreen(in));
  CrashPolicy cp; auto a1 = cp.onFailure(1000); cp.rebuilding = false; auto a2 = cp.onFailure(20000); CrashPolicy cp2; cp2.onFailure(0); cp2.rebuilding = false; auto a3 = cp2.onFailure(61000);
  Ck("logic: crash policy (rebuild once, give up on a 2nd crash within 60 s, rebuild again after)", a1 == CrashPolicy::Rebuild && a2 == CrashPolicy::GiveUp && a3 == CrashPolicy::Rebuild);
  Ck("logic: screenshot tool names", IsShotToolExe(L"C:\\Windows\\System32\\SnippingTool.exe") && IsShotToolExe(L"D:\\x\\Snipaste.exe") && !IsShotToolExe(L"C:\\a\\notepad.exe"));
  Display d = FakeDisplays()[0]; Rect dr = geo::DockRect(d), br = geo::BarRect(d, false, 0), ir = geo::IslandRect(d, true);
  Ck("logic: window geometry at 125 % (dock 1920x425 at the bottom of the work area, bar 1920x50, island 575x240 centred)",
     dr.w == 1920 && dr.h == 425 && dr.y == 1040 - 425 && br.w == 1920 && br.h == 50 && ir.w == 575 && ir.h == 240 && Near(ir.x, (1920 - 575) / 2, 1) && ir.y == 40, "dock " + RectS(dr) + " bar " + RectS(br) + " island " + RectS(ir));
}

// another process (the user's running app) owning a message window: it must never be signalled by the test
static bool ForeignMsgWindow() {
  for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"DGNativeMsg", nullptr)) != nullptr;) { DWORD pid; GetWindowThreadProcessId(h, &pid); if (pid != GetCurrentProcessId()) return true; }
  return false;
}

// ------------------------------------------------------------------ main run
static int RunAll() {
  // without the pages every bridge / click-through / capture check fails one by one: stop with the reason instead
  if (!fs::exists(fs::path(ResolveUiDir()) / L"selftest.html")) { printf("selftest.html not found in %s (set DGN_UI_DIR=<repo>\\ui)\n", U8(ResolveUiDir()).c_str()); return 2; }
  std::wstring base = L"D:\\deskglass-native"; g_profile = base + L"\\.test-profile\\step1"; g_verify = base + L"\\.verify\\step1";
  { wchar_t e[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"DGN_DATA_DIR", e, MAX_PATH); if (n && n < MAX_PATH) g_profile = std::wstring(e, n); else SetEnvironmentVariableW(L"DGN_DATA_DIR", g_profile.c_str()); }
  std::error_code ec; fs::create_directories(g_verify, ec); fs::create_directories(g_profile, ec);
  fs::remove(fs::path(g_profile) / L"config.json", ec); fs::remove(fs::path(g_profile) / L"Auradesktop-lag.log", ec);
  fs::remove(fs::path(g_verify) / L"overlay.png", ec);
  StageConfig(); StageLogic();

  // ---- core with fake displays and a fake desktop backend
  Core core; CoreOpts o; o.selftest = true; o.shift = POINT{-24000, 0};   // importElectron left at its default on purpose
  WmSetDisplayProvider(core.wm, FakeDisplays);
  // no config.json of our own (removed above) and %APPDATA% pointing at a fake Electron config, only while InitCore runs
  const fs::path fakeAp = fs::path(g_profile) / L"fake-appdata";
  for (const wchar_t* nm : {L"DeskGlass", L"deskglass"}) { fs::create_directories(fakeAp / nm, ec); std::ofstream(fakeAp / nm / L"config.json", std::ios::binary) << R"({"dockSize": 44, "electronOnlyKey": 7})"; }
  wchar_t realAp[MAX_PATH]{}; GetEnvironmentVariableW(L"APPDATA", realAp, MAX_PATH); SetEnvironmentVariableW(L"APPDATA", fakeAp.c_str());
  bool ok = InitCore(core, o);
  SetEnvironmentVariableW(L"APPDATA", realAp);
  Ck("core: services, config, message window, WebView2 environment", ok && EnvReady());
  Ck("config: fresh start does not import the Electron config", core.cfg.getInt("dockSize") == 52 && core.cfg.get("electronOnlyKey").is_null(), "dockSize=" + std::to_string(core.cfg.getInt("dockSize")));
  if (!ok) return 2;
  auto fk = std::make_unique<Fake>(); g_fake = fk.get(); core.plat.p->be = std::move(fk);
  std::vector<std::string> logLines; log::Capture(&logLines, true);
  core.bridge.onSend("st:report", [](Window&, const Json& a) { if (a.size() >= 2 && a[0].is_string()) g_rep[a[0].get<std::string>()] = a[1]; });
  core.bridge.onSend("st:ping", [](Window&, const Json& a) { g_pingSeen.push_back(a.dump()); });
  core.bridge.on("st:echo", [](Window&, const Json& a, Reply r) { r(a); });
  StartCore(core, false);
  Shell& sh = *core.shell; WindowManager& wm = core.wm; Config& cfg = core.cfg;

  // ---- shell windows
  bool allReady = PumpUntil([&] { for (Window* w : wm.allWindows()) if (!w->ready()) return false; return !wm.allWindows().empty(); }, 25000);
  Ck("shell: always-on windows created and their pages loaded (2 docks, 2 menu bars, island, widgets)", allReady && wm.all("dock").size() == 2 && wm.all("menubar").size() == 2 && wm.all("island").size() == 1 && wm.all("widgets").size() == 1,
     "windows=" + std::to_string(wm.allWindows().size()));
  cfg.set("showWidgets", true);                                    // off by default: turn it on so the widget path is exercised
  PumpFor(600);
  {
    Window* d1 = sh.dockOn(1001); Window* d2 = sh.dockOn(1002); Window* b1 = sh.barOn(1001); Window* b2 = sh.barOn(1002);
    auto ds = FakeDisplays();
    bool geoOk = d1 && d2 && b1 && b2 && SameRect(d1->boundsPx(), geo::DockRect(ds[0])) && SameRect(d2->boundsPx(), geo::DockRect(ds[1])) && SameRect(b1->boundsPx(), geo::BarRect(ds[0], false, 0)) && SameRect(b2->boundsPx(), geo::BarRect(ds[1], false, 0)) &&
      sh.island() && SameRect(sh.island()->boundsPx(), geo::IslandRect(ds[0], true));
    Ck("shell: logical bounds follow the layout rules per display", geoOk, d1 ? ("dock1 " + RectS(d1->boundsPx())) : "no dock");
    bool real = d1 && SameRect(RealRect(d1->hwnd()), Shifted(d1->boundsPx())) && RealRect(d1->hwnd()).x < -20000;
    Ck("window: real HWND is placed off screen (logical + shift), nothing on the real desktop", real, d1 ? RectS(RealRect(d1->hwnd())) : "");
    bool vis = Visible(d1) && Visible(d2) && Visible(b1) && Visible(b2) && Visible(sh.island()) && Visible(sh.widgets());
    Ck("shell: applyVisibility shows dock / menu bar / island / widgets by config", vis);
    const LONG_PTR want = WS_EX_LAYERED | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
    Ck("window: overlay styles (layered, no-redirection-bitmap, tool window, no-activate, topmost)", d1 && (Ex(d1->hwnd()) & want) == want, d1 ? Hex((unsigned)Ex(d1->hwnd())) : "");
    Window* wd = sh.widgets();
    Ck("shell: widgets window sits at the bottom of the z-order (not topmost)", wd && !(Ex(wd->hwnd()) & WS_EX_TOPMOST) && g_fake->bottomCalls > 0);
    Ck("shell: taskbar hidden at start, previous state remembered", g_fake->hideCalls >= 1 && cfg.get("tbPrev").is_number() && !g_fake->tbVisible);
    { int before = g_fake->restoreCalls; bool vis = sh.prepareHandover();
      Ck("update: handover gives the taskbar back synchronously (before the new build starts), tbPrev cleared", vis && g_fake->tbVisible && g_fake->restoreCalls == before + 1 && cfg.get("tbPrev").is_null());
      sh.applyTaskbarVisibility(); }
    Ck("shell: menu bar appbar reserve / release requested", g_fake->reserveCalls + g_fake->releaseCalls > 0);
    Ck("shell: overlays excluded from Aero Peek", g_fake->peekCalls >= 4);
  }

  // ---- WindowManager + page + bridge, with a test window of its own
  WindowOpts to; Window* tw = wm.create("selftest", 1001, Rect{500, 300, 400, 300}, "selftest.html", to);
  Ck("wm: create returns a window; alive, not yet visible, registered", tw && tw->alive() && !IsWindowVisible(tw->hwnd()) && wm.get("selftest") == tw && wm.all("selftest").size() == 1 && tw->kind() == "selftest" && tw->displayId() == 1001);
  bool rep = tw && WaitRep("ready", 20000);
  Ck("wm: page loads over https://dg.local (virtual host) and runs the dg shim", rep && tw->ready() && tw->p->navOk);
  if (tw) {
    Ck("composition: window is a layered, no-redirection-bitmap host with a composition controller", tw->p->cc && tw->p->target && (Ex(tw->hwnd()) & WS_EX_LAYERED) && (Ex(tw->hwnd()) & WS_EX_NOREDIRECTIONBITMAP));
    tw->show(true); bool s1 = IsWindowVisible(tw->hwnd()) && tw->visible(); tw->hide(); bool h = !IsWindowVisible(tw->hwnd()) && !tw->visible(); tw->show(true);
    Ck("wm: show / hide drive the HWND", s1 && h && IsWindowVisible(tw->hwnd()));
  }
  Ck("bridge: invoke channel with a registered handler (round trip, JSON values)", Rep("echo") == Json::array({1, "two", Json{{"a", 3}}}), Rep("echo").dump());
  Ck("bridge: unknown invoke channel answers null (page never hangs)", g_rep.count("unknown") && Rep("unknown").is_null());
  Ck("bridge: fire-and-forget channel (onSend)", !g_pingSeen.empty() && g_pingSeen[0] == "[7]");
  Ck("bridge: stub answers until the owning step registers (running)", Rep("stub").is_object() && Rep("stub").contains("pins"));
  Ck("bridge: cfg:get / cfg:all / cfg:set through dg.cfg", Rep("cfg.get") == 52 && Rep("cfg.all.pinned") == true && Rep("cfg.set") == true && Rep("cfg.get2") == 44 && cfg.getInt("dockSize") == 44, Rep("cfg.get").dump() + "/" + Rep("cfg.get2").dump());
  bool chg = PumpUntil([&] { return g_rep.count("cfg.changed") > 0; }, 4000);
  Ck("bridge: cfg:changed broadcast reaches the page (dg.cfg.onChange)", chg && Rep("cfg.changed") == Json::array({"dockSize", 44}), Rep("cfg.changed").dump());
  Ck("bridge: config file on disk updated by the page's cfg.set", Json::parse(Slurp(fs::path(g_profile) / L"config.json"), nullptr, false).value("dockSize", 0) == 44);
  Ck("bridge: dg.displays() lists both fake displays", Rep("displays") == 2);
  {
    std::set<std::string> gold(std::begin(kDgSurface), std::end(kDgSurface)); std::set<std::string> got; for (auto& p : Rep("surface")) got.insert(p.get<std::string>());
    std::string missing; for (auto& g : gold) if (!got.count(g)) missing += g + " ";
    Ck("bridge: dg surface contains every function of the Electron preload.js", !gold.empty() && missing.empty(), std::to_string(gold.size()) + " expected paths, " + std::to_string(got.size()) + " in the shim" + (missing.empty() ? "" : ", missing: " + missing));
  }
  core.bridge.broadcast("selftest", "st:evt", Json{{"n", 1}}); core.bridge.broadcastAll("st:all", Json("hi")); core.bridge.broadcastArgs("st:args", {Json(1), Json("b")}); if (tw) tw->sendArgs("st:two", {Json(1), Json(2)});
  bool ev = PumpUntil([&] { return g_rep.count("evt:st:evt") && g_rep.count("evt:st:all") && g_rep.count("evt:st:args") && g_rep.count("evt:st:two"); }, 5000);
  Ck("bridge: broadcast(kind) / broadcastAll / broadcastArgs / Window::sendArgs reach the page as events",
     ev && Rep("evt:st:evt") == Json::array({Json{{"n", 1}}}) && Rep("evt:st:all") == Json::array({"hi"}) && Rep("evt:st:args") == Json::array({1, "b"}) && Rep("evt:st:two") == Json::array({1, 2}));
  core.bridge.broadcast("dock", "st:dockonly", Json(1)); PumpFor(300);
  Ck("bridge: broadcast(kind) does not reach other kinds", !g_rep.count("evt:st:dockonly"));
  Ck("bridge: has()", core.bridge.has("st:echo") && !core.bridge.has("st:nope"));

  // ---- click-through
  if (tw) {
    bool hr = PumpUntil([&] { return tw->hitRects().size() == 1; }, 3000);
    Ck("click-through: page hit rects (css px) reach the window", hr && tw->hitRects()[0].x == 20 && tw->hitRects()[0].w == 100, hr ? RectS(tw->hitRects()[0]) : "none");
    double s = tw->scale(); POINT in{500 + (int)(70 * s), 300 + (int)(70 * s)}, outRect{500 + (int)(250 * s), 300 + (int)(250 * s)}, away{10, 10};
    POINT inReal{in.x + S().shift.x, in.y + S().shift.y};
    g_fake->cur = in; bool a = PumpUntil([&] { return !tw->ignoreMouse(); }, 2000);
    HWND wi = WindowFromPoint(inReal); bool wfp = wi == tw->hwnd() || GetAncestor(wi, GA_ROOT) == tw->hwnd();
    Ck("click-through: pointer over a hit rect -> window takes the mouse (WS_EX_TRANSPARENT off, WindowFromPoint is the overlay)", a && !(Ex(tw->hwnd()) & WS_EX_TRANSPARENT) && wfp, "wfp=" + std::to_string(wfp));
    g_fake->cur = outRect; bool b = PumpUntil([&] { return tw->ignoreMouse(); }, 2000);
    POINT outReal{outRect.x + S().shift.x, outRect.y + S().shift.y}; HWND wf = WindowFromPoint(outReal);
    Ck("click-through: pointer in the window but outside every rect -> click-through (WS_EX_TRANSPARENT on, WindowFromPoint skips the overlay)", b && (Ex(tw->hwnd()) & WS_EX_TRANSPARENT) && wf != tw->hwnd(), "wfp class=" + (wf ? U8(WClass(wf)) : std::string("none")));
    g_fake->cur = in; PumpUntil([&] { return !tw->ignoreMouse(); }, 2000); g_fake->cur = away; bool c = PumpUntil([&] { return tw->ignoreMouse(); }, 2000);
    Ck("click-through: pointer far away -> click-through again (slow poll)", c);
    tw->setIgnoreMouse(false); bool m1 = !(Ex(tw->hwnd()) & WS_EX_TRANSPARENT); tw->setIgnoreMouse(true); bool m2 = (Ex(tw->hwnd()) & WS_EX_TRANSPARENT) != 0;
    Ck("click-through: setIgnoreMouse toggles WS_EX_TRANSPARENT directly", m1 && m2);
  }

  // ---- transparent composition overlay: CapturePreview with alpha
  if (tw) {
    std::wstring png = g_verify + L"\\overlay.png"; bool done = false, capOk = false; tw->capturePng(png, [&](bool k) { capOk = k; done = true; });
    PumpUntil([&] { return done; }, 15000);
    UINT w = 0, h = 0; std::vector<BYTE> px; bool dec = capOk && LoadPng(png, w, h, px);
    auto at = [&](UINT x, UINT y) { const BYTE* p = &px[((size_t)y * w + x) * 4]; return std::array<int, 4>{p[0], p[1], p[2], p[3]}; };
    if (dec) {
      UINT sx = (UINT)(w / 400.0 * 70), sy = (UINT)(h / 300.0 * 70); auto box = at(std::min(sx, w - 1), std::min(sy, h - 1)); auto bg = at(w - 5, h - 5);
      Ck("composition: transparent window - page background alpha 0, red box opaque (CapturePreview PNG)", bg[3] == 0 && box[3] == 255 && box[2] > 200 && box[1] < 40, "bg a=" + std::to_string(bg[3]) + " box bgra=" + std::to_string(box[0]) + "," + std::to_string(box[1]) + "," + std::to_string(box[2]) + "," + std::to_string(box[3]) + " size " + std::to_string(w) + "x" + std::to_string(h));
    } else Ck("composition: transparent window - page background alpha 0, red box opaque (CapturePreview PNG)", false, "capture failed");
  }

  // ---- WindowManager: destroy, timers, display change
  {
    WindowOpts o2; Window* t2 = wm.create("selftest2", 0, Rect{100, 100, 200, 120}, "selftest.html", o2); HWND hw = t2 ? t2->hwnd() : nullptr;
    PumpUntil([&] { return t2 && t2->ready(); }, 15000); bool hiddenCb = false; if (t2) { t2->setOnHidden([&] { hiddenCb = true; }); t2->show(); t2->hide(); }
    size_t before = wm.allWindows().size(); wm.destroy(t2); bool gone1 = wm.all("selftest2").empty() && wm.allWindows().size() == before - 1; PumpFor(250);
    Ck("wm: destroy unregisters the window at once and its HWND shortly after (deferred delete)", gone1 && hw && !IsWindow(hw) && hiddenCb);
    int ticks = 0; int id = wm.onTick(30, [&] { ticks++; }); int once = 0; wm.after(30, [&] { once++; }); PumpFor(300); wm.cancelTick(id); int t1 = ticks; PumpFor(150);
    Ck("wm: onTick repeats, after fires once, cancelTick stops", t1 >= 4 && once == 1 && ticks == t1, "ticks=" + std::to_string(t1) + " once=" + std::to_string(once));
    int dc = 0; wm.onDisplaysChanged([&] { dc++; }); PostMessageW(MsgHwnd(), WM_DISPLAYCHANGE, 0, 0); PumpFor(100);
    Ck("wm: WM_DISPLAYCHANGE notifies onDisplaysChanged listeners", dc == 1);
    Ck("wm: displays / primary / target", wm.displays().size() == 2 && wm.primaryDisplay().id == 1001 && wm.targetDisplay().id == 1001);
    cfg.set("display", 1002); Ck("wm: targetDisplay follows cfg 'display'", wm.targetDisplay().id == 1002); cfg.set("display", "primary");
    PumpFor(900);
  }

  // ---- config -> shell side effects
  {
    cfg.set("showIsland", false); bool a = !Visible(sh.island()); cfg.set("showIsland", true); bool b = Visible(sh.island());
    Ck("shell: showIsland toggles the island window", a && b);
    cfg.set("showMenubar", false); bool c = !Visible(sh.barOn(1001)) && !Visible(sh.barOn(1002)); cfg.set("showMenubar", true); bool d = Visible(sh.barOn(1001)) && Visible(sh.barOn(1002));
    Ck("shell: showMenubar toggles every menu bar", c && d);
    cfg.set("showDock", false); bool hidden = PumpUntil([&] { return !Visible(sh.dockOn(1001)) && !Visible(sh.dockOn(1002)); }, 3000); bool restored = g_fake->restoreCalls >= 1; cfg.set("showDock", true); bool shown = PumpUntil([&] { return Visible(sh.dockOn(1001)) && Visible(sh.dockOn(1002)); }, 3000);
    Ck("shell: showDock hides / shows the docks (after the 450 ms out animation) and gives the taskbar back while off", hidden && shown && restored, "restoreCalls=" + std::to_string(g_fake->restoreCalls));
    PumpFor(400); Ck("shell: taskbar hidden again when the dock is back", g_fake->hideCalls >= 2 && !g_fake->tbVisible);
    cfg.set("hideFromCapture", true); int visCount = 0, ex = 0; for (Window* w : wm.allWindows()) if (w->visible()) { visCount++; if (g_fake->captureAffinity(w->hwnd()) == 0x11) ex++; }
    Ck("shell: hideFromCapture excludes every visible window from screen capture", visCount >= 6 && ex == visCount, std::to_string(ex) + "/" + std::to_string(visCount));
    cfg.set("hideFromCapture", false); int ex2 = 0; for (Window* w : wm.allWindows()) if (g_fake->captureAffinity(w->hwnd()) == 0x11) ex2++;
    Ck("shell: hideFromCapture off clears the exclusion", ex2 == 0);
  }

  // ---- fullscreen / maximised decisions through the whole shell
  {
    FgSnapshot g; g.have = true; g.h = (HWND)0x5000; g.pid = 4242; g.exe = L"C:\\games\\game.exe"; g.title = L"game"; g.cls = L"GameWnd"; g.rc = Rect{0, 0, 1920, 1080}; g.maximized = false;
    g_fake->fg = g; g_fake->fsBusy = true; sh.checkFullscreen();
    Ck("shell: fullscreen app on the target display -> island hidden, fsDisplays set", sh.fsHidden && sh.fsDisplays.count(1001) && !Visible(sh.island()));
    bool dh = PumpUntil([&] { return !Visible(sh.dockOn(1001)); }, 3000); bool d2s = Visible(sh.dockOn(1002)); Ck("shell: only the dock on that display steps aside", dh && d2s);
    g_fake->fg = FgSnapshot(); g_fake->fsBusy = false; sh.checkFullscreen();
    bool back = sh.fsDisplays.empty() && !sh.fsHidden && Visible(sh.island()) && PumpUntil([&] { return Visible(sh.dockOn(1001)); }, 3000);
    Ck("shell: fullscreen ends -> everything comes back", back);
    RawWin r; r.h = (HWND)0x6000; r.visible = true; r.pid = 4242; r.style = 0xC00000 | WS_THICKFRAME; r.rc = Rect{0, 0, 1920, 1040}; r.max = true; r.mon = kMon1; r.monRect = {0, 0, 1920, 1080}; r.cls = L"Chrome_WidgetWin_1"; r.exe = L"C:\\x\\app.exe";
    g_fake->raw = {r}; PumpFor(200); sh.checkFullscreen();
    Ck("shell: a maximised window on the target display tucks the menu bar (maxHidden)", sh.maxHidden && sh.fsDisplays.empty());
    g_fake->raw.clear(); PumpFor(200); sh.checkFullscreen(); PumpFor(200); sh.checkFullscreen(); sh.checkFullscreen();
    Ck("shell: maximised window gone -> bar comes back after two clean checks (hysteresis)", !sh.maxHidden);
  }

  // ---- glass
  {
    int id = core.glass.create("selftest"); HWND bh = core.glass.hwnd(id); Window* d1 = sh.dockOn(1001);
    core.glass.place(id, Rect{2000, 300, 300, 100}, 24, d1->hwnd()); core.glass.show(id, true);
    Ck("glass: backer window created (class DGNativeBacker, click-through), placed and shown", bh && WClass(bh) == L"DGNativeBacker" && IsWindowVisible(bh) && (Ex(bh) & WS_EX_TRANSPARENT) && SameRect(RealRect(bh), Shifted(Rect{2000, 300, 300, 100})), bh ? RectS(RealRect(bh)) : "");
    core.glass.below(id, d1->hwnd()); Ck("glass: z-order directly under the overlay that owns it", GetWindow(d1->hwnd(), GW_HWNDNEXT) == bh);
    core.glass.setCapture(id, true); DWORD af = 0; GetWindowDisplayAffinity(bh, &af); bool capEx = af == WDA_EXCLUDEFROMCAPTURE; core.glass.setCapture(id, false);
    core.glass.show(id, false); bool hid = !IsWindowVisible(bh); core.glass.destroy(id); Ck("glass: capture exclusion, hide, destroy", capEx && hid && !IsWindow(bh));
    cfg.set("uiTheme", "glass"); PumpFor(150);
    BridgeReceive(*d1, "glass-rects\n0\n[{\"dock\":{\"l\":100,\"t\":200,\"w\":300,\"h\":80,\"r\":24}}]");
    HWND found = GetWindow(d1->hwnd(), GW_HWNDNEXT);
    bool isBacker = found && WClass(found) == L"DGNativeBacker" && IsWindowVisible(found);
    Rect wb = d1->boundsPx(); double s = d1->scale(); Rect want{wb.x + (int)std::lround(100 * s), wb.y + (int)std::lround(200 * s), (int)std::lround(300 * s), (int)std::lround(80 * s)};
    Ck("glass: shell turns a page glass-rect (theme glass) into a placed backer under the dock", isBacker && SameRect(RealRect(found), Shifted(want)), isBacker ? RectS(RealRect(found)) : (found ? U8(WClass(found)) + " " + RectS(RealRect(found)) : "no backer"));
    cfg.set("uiTheme", "dark"); bool gone = PumpUntil([&] { return FindVisibleBacker() == nullptr; }, 4000);
    Ck("glass: leaving the glass theme hides the backers", gone);
  }

  // ---- tray
  {
    TrayAdd(sh); NOTIFYICONIDENTIFIER id{sizeof id}; id.hWnd = MsgHwnd(); id.uID = 1; RECT rc{}; HRESULT hr = Shell_NotifyIconGetRect(&id, &rc);
    Ck("tray: icon added to the notification area", SUCCEEDED(hr), "hr=" + Hex((unsigned)hr));
    auto model = sh.trayModel(); HMENU m = BuildTrayMenu(model);
    Ck("tray: menu model (settings, 3 toggles, autostart, hide taskbar, quit) -> native menu", model.size() == 10 && (int)GetMenuItemCount(m) == 10 && model.front().id == "settings" && model.back().id == "quit" && std::all_of(model.begin(), model.end(), [](const TrayItem& t) { return t.sub.empty(); }), "items=" + std::to_string(model.size()));
    UINT first = GetMenuItemID(m, 0); Ck("tray: menu id -> command mapping", TrayCommandFor(first) == "settings"); DestroyMenu(m);
    sh.note.erase("settings"); SendMessageW(MsgHwnd(), WM_APP + 1, 1, WM_LBUTTONUP);
    Ck("tray: left click requests the settings window (hook point)", sh.note.count("settings") > 0);
    cfg.set("showWidgets", true);                                  // the toggle starts from "on" (the default is off)
    sh.onTrayCommand("toggle:showWidgets"); bool a = !cfg.getBool("showWidgets") && !Visible(sh.widgets()); sh.onTrayCommand("toggle:showWidgets"); bool b = cfg.getBool("showWidgets") && Visible(sh.widgets());
    Ck("tray: toggle command flips the config and the window", a && b);
    TrayRemove(); HRESULT hr2 = Shell_NotifyIconGetRect(&id, &rc); Ck("tray: icon removed", FAILED(hr2));
  }

  // ---- single instance
  {
    std::wstring name = L"Local\\DGN-selftest-single-" + std::to_wstring(GetCurrentProcessId()); HANDLE h1 = nullptr, h2 = nullptr;
    bool first = AcquireSingleInstance(name, &h1), second = AcquireSingleInstance(name, &h2);
    Ck("single-instance: first start owns the mutex, a second one is refused", first && !second);
    int code = RunChild(L"--single-probe " + name, 10000); Ck("single-instance: a second process is refused (exit 3)", code == 3, "exit=" + std::to_string(code));
    // SignalFirstInstance posts to every DGNativeMsg window: with the real app running that would open its settings window
    if (ForeignMsgWindow()) Ck("single-instance: the refused process asks the running one to open settings (WM_APP+2)", true, "another instance is running: skipped");
    else {
      sh.note.erase("settings"); int code2 = RunChild(L"--single-probe " + name + L" signal", 10000); bool sig = PumpUntil([&] { return sh.note.count("settings") > 0; }, 3000);
      Ck("single-instance: the refused process asks the running one to open settings (WM_APP+2)", code2 == 3 && sig, "exit=" + std::to_string(code2));
    }
    CloseHandle(h1); int code3 = RunChild(L"--single-probe " + name, 10000); Ck("single-instance: mutex free again once the owner is gone (exit 0)", code3 == 0, "exit=" + std::to_string(code3));
  }

  // ---- watchdog (dry run: a marker file instead of touching the real taskbar)
  {
    std::wstring marker = g_verify + L"\\watchdog.marker"; DeleteFileW(marker.c_str());
    std::wstring cmd = L"cmd.exe /c ping -n 4 127.0.0.1 >nul"; STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
    bool st = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
    std::wstring cl = L"\"" + SelfPath() + L"\" --tb-watchdog " + std::to_wstring(st ? pi.dwProcessId : 0) + L" 1 --dry \"" + marker + L"\""; STARTUPINFOW s2{sizeof s2}; PROCESS_INFORMATION p2{};
    bool st2 = CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &s2, &p2) != 0;
    PumpFor(500); bool early = fs::exists(marker);
    DWORD w = st2 ? WaitForSingleObject(p2.hProcess, 15000) : WAIT_FAILED; std::string txt = Slurp(marker);
    Ck("watchdog: waits while the parent lives, then restores the taskbar state (dry marker 'restore 1') and exits", st && st2 && !early && w == WAIT_OBJECT_0 && txt == "restore 1", "early=" + std::to_string(early) + " marker='" + txt + "'");
    if (st) { WaitForSingleObject(pi.hProcess, 5000); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    if (st2) { CloseHandle(p2.hThread); CloseHandle(p2.hProcess); }
  }

  // ---- memory and size (idle: nothing is asked of the windows)
  {
    g_fake->cur = POINT{-5000, -5000}; PumpFor(6000); Json mem = TreeMemory(); g_metrics["idleSelftest8Windows"] = mem;
    fs::path exe = fs::path(base) / L"dist" / L"Auradesktop.exe"; double mb = fs::exists(exe) ? (double)fs::file_size(exe) / 1048576.0 : 0; g_metrics["exeMB"] = std::round(mb * 100) / 100;
    Ck("metrics: exe size and idle private memory measured", mb > 0 && mem["privateMB"].get<double>() > 0, "exe " + std::to_string(mb) + " MB; process tree " + mem.dump());
    Ck("metrics: our own process stays small (private < 60 MB with 8 windows)", mem["ownPrivateMB"].get<double>() < 60, std::to_string(mem["ownPrivateMB"].get<double>()) + " MB");
    int slow = (int)std::count_if(logLines.begin(), logLines.end(), [](const std::string& l) { return l.rfind("hitTest", 0) == 0; });
    Ck("metrics: no slow click-through poll (>12 ms) ticks during the run", slow == 0, std::to_string(slow) + " slow ticks");
  }

  // ---- crash recovery of the shared renderer
  {
    Window* isl = sh.island(); int rb0 = sh.rebuilds; sh.onProcessFailed(*isl, 1);
    bool reb = PumpUntil([&] { return sh.rebuilds == rb0 + 1 && sh.island() && sh.island()->ready() && sh.dockOn(1001) && sh.dockOn(1001)->ready(); }, 25000);
    Ck("crash: renderer gone -> every overlay rebuilt once, pages reload", reb && sh.note["crash"] == "rebuilt" && wm.all("dock").size() == 2 && wm.all("menubar").size() == 2, "rebuilds=" + std::to_string(sh.rebuilds));
    PumpFor(400); Ck("crash: rebuilt windows are shown again", Visible(sh.dockOn(1001)) && Visible(sh.island()));
    sh.onProcessFailed(*sh.island(), 1); PumpFor(300);
    Ck("crash: a second crash within 60 s -> give up (no rebuild loop)", sh.note["crash"] == "gaveup" && wm.all("dock").empty() && sh.crash.gaveUp);
  }

  // ---- shutdown
  ShutdownCore(core);
  Ck("shutdown: taskbar given back, tbPrev cleared, all windows gone, environment released", g_fake->restoreCalls >= 2 && cfg.get("tbPrev").is_null() && wm.allWindows().empty() && !EnvReady(), "restoreCalls=" + std::to_string(g_fake->restoreCalls));
  Ck("log: no handler exceptions logged", std::none_of(logLines.begin(), logLines.end(), [](const std::string& l) { return l.find("threw") != std::string::npos; }));
  bool noKids = PumpUntil([&] { return TreeMemory()["processes"].get<int>() <= 1; }, 15000);
  Ck("shutdown: no WebView2 child process left running", noKids);
  g_fake = nullptr;

  int fails = 0; Json arr = Json::array(); for (auto& c : g_res) { if (!c.ok) fails++; arr.push_back(Json{{"name", c.name}, {"pass", c.ok}, {"detail", c.detail}}); }
  Json out{{"pass", (int)g_res.size() - fails}, {"fail", fails}, {"checks", arr}, {"metrics", g_metrics}};
  std::ofstream(fs::path(g_verify) / L"results.json") << out.dump(2);
  printf("\n%d passed, %d failed\n%s\n", (int)g_res.size() - fails, fails, g_metrics.dump().c_str());
  return fails ? 1 : 0;
}

int wmain(int argc, wchar_t** argv) {
  for (int i = 1; i < argc; i++) {
    std::wstring a = argv[i];
    if (a == L"--tb-watchdog") return RunTaskbarWatchdog(argc - (i - 1), argv + (i - 1));
    if (a == L"--single-probe" && i + 1 < argc) { HANDLE h = nullptr; bool got = AcquireSingleInstance(argv[i + 1], &h); if (!got && i + 2 < argc && std::wstring(argv[i + 2]) == L"signal") SignalFirstInstance(); return got ? 0 : 3; }
  }
  return RunAll();
}
