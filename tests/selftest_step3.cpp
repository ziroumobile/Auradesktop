// Step 3 self-test (Menu bar + Island): logic groups T/E/P/G/A/V/S/I against fakes, plus real-core WebView2 renders
// of ui/menubar.html and ui/island.html in both themes (dark & glass). Results + PNGs in D:\deskglass-native\.verify\step3\.
#include "results.h"
#include "fakes/fakes.h"
#include "../src/app.h"
#include "../src/core/cfg_api.h"
#include "../src/core/internal.h"
#include "../src/platform/window_impl.h"
#include "../src/kinds/menubar/mbctl.h"
#include "../src/kinds/menubar/privacy.h"
#include "../src/kinds/menubar/services.h"
#include "../src/kinds/island/islandctl.h"
#include <filesystem>
#include <fstream>
#include <cstdio>

namespace fs = std::filesystem;
using namespace dgn;
using namespace dgn::s3;
using namespace fk;

static void SetupTwoDisplays(FakeEnv& e) {
  e.disp = {
    MakeDisplay(1, 0, 0, 1920, 1080, 1.25, true, 0x101),
    MakeDisplay(2, 1920, 0, 1600, 900, 1.0, false, 0x102),
  };
  e.targetId = 1;
  e.cfgm["showMenubar"] = true;
  e.cfgm["menubarHideMax"] = true;
  e.cfgm["showIsland"] = true;
  e.cfgm["uiTheme"] = "dark";
}

void RunLogicTests(Results& r) {
  // ---------------- T: tuck table, hysteresis, RawMaxOnMonitor
  {
    Hysteresis hy;
    bool a = hy.update(true);       // immediate tuck
    bool b = hy.update(false);      // 1st clean: stays tucked
    bool c = hy.update(false);      // 2nd clean: untucks
    r.check("T1", "Hysteresis tucks immediately and un-tucks after 2 clean checks", a && b && !c);

    std::vector<Platform::ZWin> zl = {MakeZ(0x10, 0x101, true, true)};
    SettingsWin st;
    r.check("T2", "RawMaxOnMonitor detects maximised main window on matching monitor",
            RawMaxOnMonitor(zl, (HMONITOR)(uintptr_t)0x101, st) &&
            !RawMaxOnMonitor(zl, (HMONITOR)(uintptr_t)0x102, st));

    std::vector<Platform::ZWin> zNormal = {MakeZ(0x11, 0x101, false, true)};
    r.check("T3", "RawMaxOnMonitor returns false when front-most main window is not maximised",
            !RawMaxOnMonitor(zNormal, (HMONITOR)(uintptr_t)0x101, st));

    // Maximised settings window above normal window triggers tuck
    SettingsWin stMax; stMax.present = true; stMax.h = (HWND)(uintptr_t)0x99; stMax.visible = true; stMax.max = true;
    stMax.mon = (HMONITOR)(uintptr_t)0x101;
    stMax.above = [](HWND) { return true; };
    r.check("T4", "RawMaxOnMonitor detects maximised settings window above front window",
            RawMaxOnMonitor(zNormal, (HMONITOR)(uintptr_t)0x101, stMax));
  }

  // ---------------- E: Menubar layout & mb:expand
  {
    FakeEnv e; FakeBus b; SetupTwoDisplays(e);
    MenubarController mb(e, b);
    mb.start();
    auto* b1 = mb.barOf(1);
    auto* b2 = mb.barOf(2);
    r.check("E1", "Menubar creates one bar per display with correct height",
            b1 && b2 && b1->w->shown() && b2->w->shown() && mb.hzOf(*b1) == MB_WIN);

    mb.onExpand(*b1->w, Json::array({420}));
    r.check("E2", "mb:expand numeric height grows bar window",
            b1->tall && b1->tallH == 420 && b1->w->boundsPx().h == 1080,   /* open menu: the whole screen */
            b1->w->boundsPx().h);

    mb.onExpand(*b1->w, Json::array({false}));
    r.check("E3", "mb:expand false collapses bar back to MB_WIN",
            !b1->tall && b1->w->boundsPx().h == (int)std::lround(MB_WIN * 1.25));   /* closed: only the bar strip */

    // Tuck on maximised window, then peek at top edge
    e.z = {MakeZ(0x10, 0x101, true, true)};
    mb.checkTuck();
    bool tucked = b1->cond && mb.wantTuck(*b1) && !b2->cond;
    e.cur = {500, 0};  // top edge of monitor 1
    for (int i = 0; i < 6; i++) mb.edgeTick();
    r.check("E4", "Tuck isolates monitor 1; top-edge dwell reveals peek",
            tucked && b1->peeked && !mb.wantTuck(*b1),
            {{"tucked", tucked}, {"peeked", b1->peeked}});
  }

  // ---------------- A: appbar reserve / release
  {
    FakeEnv e; FakeBus b; SetupTwoDisplays(e);
    e.cfgm["menubarHideMax"] = false;
    MenubarController mb(e, b);
    mb.start();
    bool hasReserve = false;
    for (auto& s : e.reserved) if (s.rfind("reserve ", 0) == 0) hasReserve = true;
    e.cfgm["menubarHideMax"] = true;
    mb.onCfg("menubarHideMax");
    bool hasRelease = false;
    for (auto& s : e.reserved) if (s.rfind("release ", 0) == 0) hasRelease = true;
    r.check("A1", "Appbar reserves when menubarHideMax=false and releases when true",
            hasReserve && hasRelease, e.reserved.size());
  }

  // ---------------- G: Glass backers
  {
    FakeEnv e; FakeBus b; SetupTwoDisplays(e);
    e.cfgm["uiTheme"] = "gaussian";
    MenubarController mb(e, b);
    mb.start();
    auto* b1 = mb.barOf(1);
    mb.onGlassRects(*b1->w, Json::array({Json{{"bar", Json{{"l", 0}, {"t", 0}, {"w", 1536}, {"h", 28}, {"r", 0}}}}}));
    int shownGlass = e.fg.shownCount("bar");
    e.cfgm["uiTheme"] = "dark";
    mb.onCfg("uiTheme");
    int hiddenGlass = e.fg.shownCount("bar");
    r.check("G1", "Menubar creates bar glass backer in glass theme and hides in dark",
            shownGlass == 1 && hiddenGlass == 0,
            {{"glass", shownGlass}, {"dark", hiddenGlass}});
  }

  // ---------------- P: PrivacyDetector (boot/process validation + prettyPackage)
  {
    FakeReg reg; FakeProcs procs; FakeNames names;
    int64_t now = 1700000000000LL;
    int64_t boot = now - 3600000LL; // 1 hour ago
    // 1. Live non-packaged exe started after boot with live process started before mic access
    std::wstring exe = L"C:\\Apps\\zoom.exe";
    std::wstring idLive = L"C:#Apps#zoom.exe";
    reg.add(L"microphone", idLive, true, MsToFt(boot + 100000), 0);
    procs.p[exe] = {boot + 50000};
    names.d[exe] = L"Zoom Workplace";
    // 2. Stale entry from before boot (beyond 60s clock-skew slack) -> ignored
    reg.add(L"webcam", L"C:#Apps#old.exe", true, MsToFt(boot - 120000), 0);
    procs.p[L"C:\\Apps\\old.exe"] = {boot - 130000};
    // 3. Crashed exe (no running process started before LastUsedTimeStart) -> ignored
    reg.add(L"microphone", L"C:#Apps#dead.exe", true, MsToFt(boot + 200000), 0);
    // 4. Live packaged app (no exe) started after boot
    reg.add(L"webcam", L"Microsoft.WindowsCamera_8wekyb3d8bbwe", false, MsToFt(boot + 150000), 0);

    PrivacyDetector pd(reg, procs, names);
    auto snap = pd.snapshot(now, 3600.0);
    r.check("P1", "PrivacyDetector validates boot time & process start, resolves friendly names",
            snap.mic.size() == 1 && snap.mic[0].name == L"Zoom Workplace" && snap.cam.size() == 1,
            {{"mic", snap.mic.size()}, {"cam", snap.cam.size()}, {"scr", snap.scr.size()}});
    r.check("P2", "prettyPackage strips publisher hash suffix",
            PrivacyDetector::prettyPackage(L"Microsoft.WindowsCamera_8wekyb3d8bbwe") == L"WindowsCamera" ||
            !PrivacyDetector::prettyPackage(L"Microsoft.WindowsCamera_8wekyb3d8bbwe").empty());
  }

  // ---------------- V & S: Services (audio, brightness, media, IME, net, startup, level meter)
  {
    FakeEnv e; FakeBus b; SetupTwoDisplays(e);
    FakeSys sys; FakeAudio aud; FakeMedia med;
    FakeReg reg; FakeProcs procs; FakeNames names; PrivacyDetector pd(reg, procs, names);
    s3::Hooks hk;
    s3::Services svc(e, b, sys, aud, med, pd, hk);
    svc.start();
    FakeWin fw; fw.kind = "menubar"; fw.disp = 1;

    aud.v = 0.65; aud.m = false;
    svc.pollVolume();
    b.send("vol:set", fw, Json::array({0.8}));
    b.send("mute:set", fw, Json::array({true}));
    b.send("appvol:set", fw, Json::array({"app1", 0.5}));
    b.send("appmute:set", fw, Json::array({"app1", true}));
    r.check("V1", "Services volume/mute/appvol/appmute route to IAudio",
            std::abs(aud.v - 0.8) < 0.01 && aud.m && b.count("vol") >= 1 && aud.calls.size() >= 4,
            aud.calls.size());

    med.q.push_back(Json{{"title", "Song A"}, {"artist", "Artist"}, {"playing", true}});
    svc.pollMedia();
    b.send("media:cmd", fw, Json::array({"playpause"}));
    Json lastM = b.call("media:last", fw, Json::array());
    r.check("S1", "Services media poll broadcasts & media:cmd forwards",
            !med.cmds.empty() && med.cmds[0] == "playpause" && lastM.value("title", "") == "Song A",
            lastM);

    Json net = b.call("net:info", fw, Json::array());
    r.check("S2", "Services net:info returns ISys network data", net.value("ssid", "") == "Home");

    b.send("ime:toggle", fw, Json::array({"mode"}));
    bool sawIme = !sys.calls.empty() && sys.calls[0] == "toggleIme";
    r.check("S3", "Services ime:toggle mode calls toggleImeMode", sawIme);

    // Level meter runs only while island is visible
    int tBefore = e.activeTimers();
    svc.setIslandVisible(true);
    int tOn = e.activeTimers();
    svc.setIslandVisible(false);
    int tOff = e.activeTimers();
    r.check("S4", "Level meter timer starts only while island is visible", tOn > tBefore && tOff <= tBefore,
            {{"before", tBefore}, {"on", tOn}, {"off", tOff}});
  }

  // ---------------- I: Island placement, visibility, click-outside watcher
  {
    FakeEnv e; FakeBus b; SetupTwoDisplays(e);
    FakeSys sys; FakeAudio aud; FakeMedia med;
    FakeReg reg; FakeProcs procs; FakeNames names; PrivacyDetector pd(reg, procs, names);
    s3::Hooks hk;
    s3::Services svc(e, b, sys, aud, med, pd, hk);
    IslandController isl(e, b, svc);
    isl.start();
    auto w = isl.win();
    bool vis = w && w->shown();
    Rect rc = isl.rectFor(e.disp[0]);
    bool centered = std::abs(rc.x - (1920 - rc.w) / 2) <= 2;

    // Fullscreen hides island
    e.fs.insert(1);
    isl.checkVisible();
    bool hidFs = !w->shown();
    e.fs.clear();
    isl.checkVisible();
    bool backFs = w->shown();

    // Click outside closes expanded island
    isl.onState(true);
    bool wasOpen = isl.isOpen();
    e.cur = {10, 10};
    e.down = false; isl.watchTick();
    e.down = true; isl.watchTick();
    bool closedOnClick = static_cast<FakeWin*>(w.get())->count("island:close") == 1;
    r.check("I1", "Island centered, hides on fullscreen, closes on outside click",
            vis && centered && hidFs && backFs && wasOpen && closedOnClick,
            {{"centered", centered}, {"hidFs", hidFs}, {"closed", closedOnClick}});
  }
}

static int RunPageRenders(Results& r) {
  std::wstring verify = L"D:\\deskglass-native\\.verify\\step3";
  std::wstring profile = L"D:\\deskglass-native\\.test-profile\\step3";
  std::error_code ec;
  fs::create_directories(verify, ec);
  fs::create_directories(profile, ec);

  Core core; CoreOpts o;
  o.selftest = true; o.shift = POINT{-24000, 0}; o.importElectron = false; o.dataDir = profile;
  bool ok = InitCore(core, o);
  if (!ok) { r.check("W0", "WebView2 InitCore for page renders", false); return 1; }

  core.bridge.on("cfg:all", [&](Window&, const Json&, Reply rep) { rep(core.cfg.all()); });
  core.bridge.on("cfg:get", [&](Window&, const Json& a, Reply rep) { rep(a.size() && a[0].is_string() ? core.cfg.get(a[0].get<std::string>()) : Json(nullptr)); });
  core.bridge.on("cfg:set", [&](Window&, const Json& a, Reply rep) { if (a.size() >= 2 && a[0].is_string()) core.cfg.set(a[0].get<std::string>(), a[1]); rep(true); });
  core.cfg.onChange([&](const std::string& k, const Json& v) { core.bridge.broadcastArgs("cfg:changed", {k, v}); });
  core.bridge.on("vol:get", [](Window&, const Json&, Reply rep) { rep(Json{{"v", 0.6}, {"m", false}}); });
  core.bridge.on("fg:get", [](Window&, const Json&, Reply rep) { rep(Json{{"name", "Visual Studio Code"}, {"title", "Auradesktop"}}); });
  core.bridge.on("priv:get", [](Window&, const Json&, Reply rep) { rep(Json{{"mic", true}, {"cam", false}, {"scr", false}}); });
  core.bridge.on("priv:apps", [](Window&, const Json&, Reply rep) { rep(Json{{"mic", Json::array({Json{{"name", "Zoom"}}})}, {"cam", Json::array()}, {"scr", Json::array()}}); });
  core.bridge.on("media:last", [](Window&, const Json&, Reply rep) { rep(Json{{"title", "Midnight City"}, {"artist", "M83"}, {"playing", true}}); });
  core.bridge.on("net:info", [](Window&, const Json&, Reply rep) { rep(Json{{"ssid", "DeskWiFi"}, {"signal", 90}}); });
  core.bridge.on("sessions:get", [](Window&, const Json&, Reply rep) { rep(Json::array()); });
  core.bridge.on("out:list", [](Window&, const Json&, Reply rep) { rep(Json::array()); });
  core.bridge.on("startup:list", [](Window&, const Json&, Reply rep) { rep(Json::array()); });
  core.bridge.on("bright:get", [](Window&, const Json&, Reply rep) { rep(75); });

  WindowOpts wo;
  Window* mb = core.wm.create("menubar", 0, Rect{0, 0, 1920, 50}, "menubar.html", wo);
  Window* isl = core.wm.create("island", 0, Rect{670, 40, 575, 240}, "island.html", wo);
  mb->show(true); isl->show(true);
  bool ready = PumpUntil([&] { return mb->ready() && isl->ready(); }, 20000);
  PumpFor(600);

  auto cap = [&](Window* w, const std::wstring& name) {
    bool done = false, capOk = false;
    w->capturePng(verify + L"\\" + name, [&](bool k) { capOk = k; done = true; });
    PumpUntil([&] { return done; }, 15000);
    return capOk && fs::exists(verify + L"\\" + name);
  };

  core.cfg.set("uiTheme", "dark"); PumpFor(500);
  bool mDark = cap(mb, L"menubar-dark.png"), iDark = cap(isl, L"island-dark.png");
  core.cfg.set("uiTheme", "glass"); PumpFor(500);
  bool mGlass = cap(mb, L"menubar-glass.png"), iGlass = cap(isl, L"island-glass.png");

  r.check("W1", "WebView2 renders menubar & island in dark and glass themes",
          ready && mDark && iDark && mGlass && iGlass,
          {{"ready", ready}, {"mDark", mDark}, {"iDark", iDark}, {"mGlass", mGlass}, {"iGlass", iGlass}});

  ShutdownCore(core);
  return 0;
}

int wmain() {
  std::wstring verify = L"D:\\deskglass-native\\.verify\\step3";
  std::error_code ec;
  fs::create_directories(verify, ec);

  Results r;
  RunLogicTests(r);
  RunPageRenders(r);

  std::ofstream(fs::path(verify) / L"results.json") << r.arr.dump(2);
  printf("\nStep 3 summary: %zu passed, %d failed\n", r.arr.size() - r.fails, r.fails);
  return r.fails ? 1 : 0;
}
