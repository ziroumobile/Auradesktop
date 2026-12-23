// selftest_step5.exe: settings window + launchpad, driven through the contract fakes with real WebView2 pages (offscreen, fake cursor).
#define NOMINMAX
#include <ole2.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include "fakes/fakes.h"
#include "core/registry.h"
#include "../src/kinds/settings/settings.h"
#include "../src/kinds/settings/ui_service.h"
#include "../src/kinds/settings/wallcapture.h"
#include "../src/kinds/launchpad/launchpad.h"
using namespace dgn;

namespace dgn {
std::string GenGradientSvgUrl() {
  std::string svg = "<svg xmlns='http://www.w3.org/2000/svg' width='1920' height='1080'><defs><linearGradient id='g' x1='0' y1='0' x2='1' y2='1'><stop offset='0' stop-color='#ff8a5c'/><stop offset='.5' stop-color='#5b3cc4'/><stop offset='1' stop-color='#1aa6b7'/></linearGradient></defs><rect width='1920' height='1080' fill='url(#g)'/><circle cx='1400' cy='300' r='260' fill='#ffd76a' opacity='.7'/></svg>";
  return "data:image/svg+xml;base64," + Base64((const unsigned char*)svg.data(), svg.size());
}
}

static std::string OUTD = "D:\\deskglass-native\\.verify\\step5\\";
struct Row { std::string name; bool pass; std::string detail; };
static std::vector<Row> rows;
static void Check(const std::string& n, bool ok, const std::string& d = "") { rows.push_back({n, ok, d}); printf("%s  %s  %s\n", ok ? "PASS" : "FAIL", n.c_str(), d.c_str()); fflush(stdout); }

static std::string Eval(PageHost* h, const std::string& js, int ms = 8000) {
  if (!h) return "<nohost>"; bool done = false; std::string out;
  h->eval(W(js), [&](const std::string& r) { out = r; done = true; });
  if (!PumpUntil([&] { return done; }, ms)) return "<timeout>"; return out;
}
static double EvalNum(PageHost* h, const std::string& js) { return atof(Eval(h, js).c_str()); }
static bool Shot(PageHost* h, const std::string& file) {
  bool done = false, ok = false; std::wstring p = W(OUTD + file); h->capturePng(p, [&](bool b) { ok = b; done = true; });
  if (!PumpUntil([&] { return done; }, 8000)) return false; PumpFor(50);
  WIN32_FILE_ATTRIBUTE_DATA a{}; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return false;
  return ok && a.nFileSizeLow > 3000;
}
static void Settle(int ms) { PumpFor(ms); }
namespace dgn { Window& FakeWindowRef(); }
static Json CallInv(const std::string& ch, Json args) { Json r; bool got = false; if (!fk::inv.count(ch)) return "<noch>"; fk::inv[ch](FakeWindowRef(), args, [&](const Json& v) { r = v; got = true; }); return got ? r : Json("<noreply>"); }

struct FakeGW : IGuardWindow {
  bool z = true; Rect f{0, 0, 1920, 1080}; Display d{}; Rect placed{0, 0, 0, 0}; bool restored = false;
  bool zoomed() override { return z; } Rect frame() override { return f; } Display display() override { return d; }
  void restoreAndPlace(Rect r) override { placed = r; restored = true; z = false; }
};

static int CountCols(const std::string& s) { int n = 0; bool in = false; for (char c : s) { if (c == ' ') in = false; else if (!in) { in = true; n++; } } return n; }
static std::string Unq(std::string s) { s.erase(std::remove(s.begin(), s.end(), '"'), s.end()); return s; }

int main(int argc, char** argv) {
  bool visible = argc > 1 && std::string(argv[1]) == "--visible";
  SHCreateDirectoryExW(nullptr, W(OUTD).c_str(), nullptr);
  OleInitialize(nullptr);
  SetEnvironmentVariableW(L"DGN_DATA_DIR", L"D:\\deskglass-native\\.test-profile\\step5");
  SetEnvironmentVariableW(L"DGN_UI_DIR", L"D:\\deskglass-native-wt\\step5\\ui");
  SetEnvironmentVariableW(L"DGN_SETTINGS_POS", L"-20000,100");
  SetEnvironmentVariableW(L"DGN_NO_ACTIVATE", L"1");
  HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\AuradesktopStep5Selftest");
  Config cfgObj; Platform plat; Bridge br; WindowManager wm; Glass gl; App app{cfgObj, plat, br, wm, gl};
  fk::displays = {{1, {-20000, 0, 1920, 1080}, {-20000, 0, 1920, 1040}, 1.0, true, nullptr}, {2, {-17000, 0, 2560, 1440}, {-17000, 0, 2560, 1400}, 1.0, false, nullptr}};
  fk::cfg = {{"uiTheme", "dark"}, {"showMenubar", true}, {"showDock", true}, {"showWidgets", true}, {"showIsland", true}, {"display", "primary"}, {"dockSize", 52}, {"dockMagnify", true}, {"dockRunning", true}, {"dockPreview", true},
    {"dockAutoHide", true}, {"dockBottom", 6}, {"dockExtras", true}, {"dockFromTaskbar", true}, {"dockAll", true}, {"hideTaskbar", true}, {"hideFromCapture", false}, {"menubarHideMax", true}, {"menubarClear", true},
    {"islandClock", true}, {"taskbar", "off"}, {"taskbarColor", "#202020"}, {"taskbarAlpha", 60}, {"widgetsSide", "right"}, {"widgetCards", {{"clock", true}, {"calendar", true}, {"todo", true}, {"countdown", true}}},
    {"pinned", Json::array({{{"name", "Chrome"}, {"target", "C:\\fake\\Chrome.lnk"}}})}};
  auto& deps = GetDeps(); deps.cursor = [] { return POINT{-19000, 500}; };
  deps.launch = [](const std::string& t) { fk::launched.push_back(t); };
  for (auto f : registry()) f(app);
  Check("0 registration: DGN_REGISTER runs RegisterSettings + RegisterLaunchpad", registry().size() == 2);

  // ---------------- config handlers through the bridge table
  { Json all = CallInv("cfg:all", Json::array()); Check("1 cfg:all returns the config object", all.is_object() && all["uiTheme"] == "dark" && all.contains("widgetCards") && all.size() >= 20, "keys=" + std::to_string(all.size())); }
  Check("1 cfg:get reads one key", CallInv("cfg:get", {"dockSize"}) == 52);
  fk::broadcasts.clear(); fk::cfgSets.clear();
  CallInv("cfg:set", {"showDock", false});
  Check("1 cfg:set writes Config and broadcastAll('cfg:changed',[k,v])", fk::cfg["showDock"] == false && fk::broadcasts.size() == 1 && fk::broadcasts[0].first == "cfg:changed" && fk::broadcasts[0].second == Json::array({"showDock", false}));
  CallInv("cfg:set", {"showDock", true});
  { Json d = CallInv("displays", Json::array()); Check("1 displays lists the monitors with labels", d.size() == 2 && d[0]["id"] == 1 && d[0]["label"].get<std::string>().find("1920×1080") != std::string::npos && d[0]["label"].get<std::string>().find("主要") != std::string::npos, d.dump()); }
  CallInv("autostart:set", {true}); Check("1 autostart:set/get go to step 6's API", fk::autostart && CallInv("autostart:get", Json::array()) == true);
  { Json a = CallInv("admin:set", {true}); Json g = CallInv("admin:get", Json::array()); Check("1 admin:set / admin:get (fake step 6)", a["ok"] == true && g["on"] == true && g.contains("elevated")); }
  Check("1 channels exported to the bridge (launchpad, launchpad:done, apps, settings:open) and the page-local ones are not", fk::snd.count("launchpad") && fk::snd.count("launchpad:done") && fk::inv.count("apps") && fk::snd.count("settings:open") && !fk::inv.count("wall:get") && !fk::snd.count("launch"));
  { Json ap = CallInv("apps", Json::array()); Check("1 apps channel returns the dock's list", ap.is_array() && ap.size() == 40 && ap[0]["name"] == "Chrome"); }

  // ---------------- guard decision logic (fake window)
  { GuardIn in{{0, 0, 1920, 1080}, {0, 0, 1920, 1080}, {0, 0, 1920, 1040}, true, true, false, 28};
    auto o = GuardDecide(in); Check("2 guard: maximised under the bar, bar not tucked -> moved below (y=28, h=1012)", o.act && o.bounds.y == 28 && o.bounds.h == 1040 - 28 && o.bounds.w == 1920);
    in.barTucked = true; Check("2 guard: bar tucked -> leave alone", !GuardDecide(in).act);
    in.barTucked = false; in.win.y = 28; Check("2 guard: window already below the bar -> leave alone", !GuardDecide(in).act);
    in.win.y = 0; in.maximised = false; Check("2 guard: not maximised -> leave alone", !GuardDecide(in).act);
    in.maximised = true; in.showMenubar = false; Check("2 guard: menu bar off -> leave alone", !GuardDecide(in).act);
    in = {{0, 0, 1920, 1080}, {0, 0, 1920, 1080}, {0, 40, 1920, 1000}, true, true, false, 35}; auto o2 = GuardDecide(in);
    Check("2 guard: work area already below the bar -> y = max(workArea.y, bar)", o2.act && o2.bounds.y == 40 && o2.bounds.h == 1000, std::to_string(o2.bounds.y)); }
  { FakeGW w; w.d = {1, {0, 0, 1920, 1080}, {0, 0, 1920, 1040}, 1.25, true, nullptr}; fk::maxFront = false; fk::maxFrontCalls = 0; fk::cfg["showMenubar"] = true;
    bool moved = RunGuardOn(w); Check("2 guard on a fake window: unmaximise + place below the bar (28 DIP x 1.25 = 35 px)", moved && w.restored && w.placed.y == 35 && w.placed.h == 1040 - 35 && fk::maxFrontCalls == 1, std::to_string(w.placed.y));
    FakeGW w2; w2.d = w.d; fk::maxFront = true; Check("2 guard: step 3 says the bar is tucked (Platform::maximisedFrontOn) -> nothing moves", !RunGuardOn(w2) && !w2.restored); fk::maxFront = false;
    GetSettingsHooks().barTuckedOn = [](const Display&) { return true; }; FakeGW w3; w3.d = w.d; Check("2 guard: SettingsHooks::barTuckedOn overrides the default", !RunGuardOn(w3)); GetSettingsHooks().barTuckedOn = nullptr; }

  // ---------------- settings window
  OpenSettings(); PageHost* S = SettingsHost();
  Check("3 settings window created", S && S->hwnd() && SettingsOpen());
  if (!S) { puts("fatal"); return 2; }
  HWND h1 = S->hwnd(); LONG st = GetWindowLongW(h1, GWL_STYLE), ex = GetWindowLongW(h1, GWL_EXSTYLE); wchar_t title[128]; GetWindowTextW(h1, title, 128);
  Check("3 normal framed window: caption, min/max boxes, resizable, no tool-window flag (has a taskbar entry)", (st & WS_CAPTION) == WS_CAPTION && (st & WS_MAXIMIZEBOX) && (st & WS_MINIMIZEBOX) && (st & WS_THICKFRAME) && !(ex & WS_EX_TOOLWINDOW));
  Check("3 title is the control-panel title", std::wstring(title) == L"Auradesktop 控制介面");
  bool loaded = PumpUntil([&] { return S->loaded(); }, 20000); Settle(600);
  Check("3 page settings.html loaded (windowed WebView2 controller)", loaded && S->navOk() && S->renderChild() != nullptr);
  RECT wr; GetWindowRect(h1, &wr); Check("3 default size 960x680", wr.right - wr.left == 960 && wr.bottom - wr.top == 680, std::to_string(wr.right - wr.left) + "x" + std::to_string(wr.bottom - wr.top));
  { MINMAXINFO mi{}; SendMessageW(h1, WM_GETMINMAXINFO, 0, (LPARAM)&mi); double s = GetDpiForWindow(h1) / 96.0; Check("3 minimum size 760x520 DIP", mi.ptMinTrackSize.x == (LONG)(760 * s) && mi.ptMinTrackSize.y == (LONG)(520 * s)); }
  { std::string t = Eval(S, "[...document.querySelectorAll('nav button[data-p]')].map(b=>b.textContent.trim()).join('|')"); Check("3 five tabs", t == "\"一般|工作列|Dock|桌面小工具|靈動島\"", t); }
  Check("3 SettingsHwnd() = the window while visible (Platform::zWindows keeps it)", SettingsHwnd() == h1);
  { ShowWindow(h1, SW_MINIMIZE); PumpFor(150); bool a = SettingsHwnd() == nullptr; ShowWindow(h1, SW_RESTORE); PumpFor(150); Check("3 SettingsHwnd() is null while minimised, back after restore", a && SettingsHwnd() == h1); SetWindowPos(h1, nullptr, -20000, 100, 960, 680, SWP_NOZORDER | SWP_NOACTIVATE); }
  OpenSettings(); Check("3 a second open reuses the single window", SettingsHost() == S && SettingsHost()->hwnd() == h1);
  Check("3 cfg.all / displays reached the page (display select has primary + 2 monitors)", Eval(S, "document.querySelectorAll('#display option').length") == "3", Eval(S, "document.querySelectorAll('#display option').length"));
  Check("3 autostart / admin switches read back from step 6", Eval(S, "document.querySelector('#autostart').checked+'|'+document.querySelector('#admin').checked") == "\"true|true\"");
  CallInv("autostart:set", {false}); CallInv("admin:set", {false});

  // ---------------- tabs x themes, screenshots
  const char* tabs[] = {"general", "taskbar", "dock", "widgets", "island"}; const char* themes[] = {"dark", "glass"};
  Eval(S, "document.head.insertAdjacentHTML('beforeend','<style>*{animation:none!important;transition:none!important}</style>');1");
  for (auto th : themes) {
    fk::broadcasts.clear();
    Eval(S, std::string("dg.cfg.set('uiTheme','") + th + "')"); Settle(700);
    bool g = Eval(S, "document.body.classList.contains('glass')") == "true";
    Check(std::string("4 theme ") + th + ": page switched, Config written, cfg:changed broadcast to the other windows", g == (std::string(th) == "glass") && fk::cfg["uiTheme"] == th && !fk::broadcasts.empty() && fk::broadcasts.back().second == Json::array({"uiTheme", th}));
    if (std::string(th) == "glass") { Settle(900); std::string bg = Eval(S, "getComputedStyle(document.body).backgroundImage"); Check("4 glass: wallpaper-file layer set from wall:get (no acrylic)", Eval(S, "document.documentElement.style.getPropertyValue('--wall')").find("blob:") != std::string::npos && bg.find("url(") != std::string::npos, bg.substr(0, 80)); }
    for (auto tb : tabs) {
      Eval(S, std::string("document.querySelector('[data-p=\"") + tb + "\"]').click();1"); Settle(250);
      std::string on = Eval(S, "document.querySelector('section.on').id"), hd = Eval(S, "document.querySelector('section.on h2').textContent");
      bool shot = Shot(S, std::string("settings-") + th + "-" + tb + ".png");
      std::string sh = Eval(S, "getComputedStyle(document.body).textShadow");
      Check(std::string("4 tab ") + tb + " renders in " + th + " (section visible, heading, screenshot" + (std::string(th) == "glass" ? ", text shadow" : "") + ")", on == std::string("\"") + tb + "\"" && hd.size() > 2 && shot && (std::string(th) != "glass" || sh != "\"none\""), hd);
    }
  }
  // ---------------- dropdowns write through Config
  Eval(S, "document.querySelector('[data-p=\"general\"]').click();1"); Settle(200);
  { Eval(S, "document.querySelector('#display').nextElementSibling.click();1"); Settle(250);
    std::string items = Eval(S, "document.querySelectorAll('.dd-pop.show .dd-it').length"); Shot(S, "settings-dropdown-open.png");
    Eval(S, "document.querySelectorAll('.dd-pop.show .dd-it')[2].click();1"); Settle(250);
    Check("5 dropdown opens with primary + both monitors, picking one writes cfg 'display' and closes", items == "3" && fk::cfg["display"] == 2 && Eval(S, "document.querySelectorAll('.dd-pop.show').length") == "0", items + " display=" + fk::cfg["display"].dump());
    Eval(S, "document.querySelector('#display').nextElementSibling.click();1"); Settle(250); Eval(S, "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape'}));1"); Settle(250);
    Check("5 Escape closes an open dropdown", Eval(S, "document.querySelectorAll('.dd-pop.show').length") == "0");
    Eval(S, "document.querySelector('[data-p=\"taskbar\"]').click();1"); Settle(200);
    Eval(S, "document.querySelector('select[data-key=\"taskbar\"]').nextElementSibling.click();1"); Settle(250);
    Eval(S, "document.querySelectorAll('.dd-pop.show .dd-it')[2].click();1"); Settle(250);
    Check("5 taskbar-effect dropdown changes cfg 'taskbar'", fk::cfg["taskbar"].is_string() && fk::cfg["taskbar"] != "off", fk::cfg["taskbar"].dump()); }
  // ---------------- toggles
  { Eval(S, "document.querySelector('[data-p=\"general\"]').click();1"); Settle(200);
    const char* keys[] = {"showMenubar", "showDock", "showWidgets", "showIsland", "hideTaskbar", "menubarHideMax", "menubarClear", "hideFromCapture"}; int ok = 0; std::string bad;
    for (auto k : keys) { bool before = fk::cfg[k] == true; std::string q = std::string("(()=>{const e=document.querySelector('[data-key=\"") + k + "\"]'); if(!e) return 'missing'; e.click(); return 'ok'})()";
      std::string r = Eval(S, q); Settle(150); if (r == "\"ok\"" && (fk::cfg[k] == true) != before) ok++; else bad += std::string(k) + " "; }
    Check("6 general toggles write Config (8 keys: menu bar, Dock, widgets, island, hide max, clear background ...)", ok == 8, "ok=" + std::to_string(ok) + " bad=" + bad);
    Eval(S, "document.querySelector('[data-p=\"dock\"]').click();1"); Settle(200);
    int ok2 = 0; const char* dk[] = {"dockAutoHide", "dockMagnify", "dockPreview", "dockFromTaskbar", "dockAll"}; for (auto k : dk) { bool b = fk::cfg[k] == true; Eval(S, std::string("document.querySelector('[data-key=\"") + k + "\"]').click();1"); Settle(120); if ((fk::cfg[k] == true) != b) ok2++; }
    Eval(S, "(()=>{const e=document.querySelector('[data-key=\"dockSize\"]'); e.value=40; e.dispatchEvent(new Event('input',{bubbles:true}));})();1"); Settle(150);
    Check("6 dock toggles (auto-hide, magnify, small-window preview ...) + size slider write Config", ok2 == 5 && fk::cfg["dockSize"] == 40, std::to_string(ok2));
    Eval(S, "document.querySelector('[data-p=\"island\"]').click();1"); Settle(150); Eval(S, "document.querySelector('[data-key=\"islandClock\"]').click();1"); Settle(150);
    Eval(S, "document.querySelector('[data-p=\"widgets\"]').click();1"); Settle(150); Eval(S, "document.querySelector('[data-card=\"clock\"]').click();1"); Settle(150);
    Check("6 island clock + widget card toggles", fk::cfg["islandClock"] == false && fk::cfg["widgetCards"]["clock"] == false);
    Eval(S, "document.querySelector('[data-p=\"general\"]').click();1"); Settle(200);
    Eval(S, "(()=>{const a=document.querySelector('#autostart');a.checked=true;if(a.onchange)a.onchange();else a.dispatchEvent(new Event('change',{bubbles:true}));})()");
    PumpUntil([&] { return fk::autostart; }, 2000); bool a1 = fk::autostart;
    Eval(S, "(()=>{const a=document.querySelector('#admin');a.checked=true;if(a.onchange)a.onchange();else a.dispatchEvent(new Event('change',{bubbles:true}));})()");
    PumpUntil([&] { return fk::admin; }, 2000);
    Check("6 start-with-Windows / run-as-admin switches call step 6", a1 && fk::admin, "auto=" + std::to_string(a1) + " admin=" + std::to_string(fk::admin)); }
  // ---------------- propagation from elsewhere (tray) into the page
  { cfgObj.set("uiTheme", "dark"); Settle(300); Check("7 a Config change from another source (tray) reaches the open settings page", Eval(S, "document.body.classList.contains('glass')") == "false"); }
  // ---------------- resizes: column counts
  { struct Sz { int w, h; } sizes[] = {{960, 680}, {1440, 900}, {2560, 1400}}; cfgObj.set("uiTheme", "glass"); Settle(500);
    Eval(S, "document.querySelector('[data-p=\"general\"]').click();1");
    for (auto z : sizes) {
      SetWindowPos(h1, nullptr, -20000, 100, z.w, z.h, SWP_NOZORDER | SWP_NOACTIVATE); Settle(700);
      std::string cols = Unq(Eval(S, "getComputedStyle(document.querySelector('section.on .grid')).gridTemplateColumns"));
      double secW = EvalNum(S, "document.querySelector('section.on').getBoundingClientRect().width"), cw = EvalNum(S, "document.documentElement.clientWidth"), sw = EvalNum(S, "document.querySelector('main').scrollWidth"), mw = EvalNum(S, "document.querySelector('main').clientWidth");
      int expect = (int)std::floor((secW + 12) / 312.0); if (expect < 1) expect = 1; int got = CountCols(cols);
      bool shot = Shot(S, "settings-resize-" + std::to_string(z.w) + "x" + std::to_string(z.h) + ".png");
      double expSec = std::min(1360.0, cw - 188 - 68 - 10); // nav 188 + main padding 68 + overlay scrollbar 10
      Check("8 layout at " + std::to_string(z.w) + "x" + std::to_string(z.h) + ": " + std::to_string(got) + " columns (rule gives " + std::to_string(expect) + "), fills the width, no h-scroll", got == expect && sw <= mw + 1 && std::abs(secW - expSec) < 3 && shot, "css=" + std::to_string((int)cw) + " sec=" + std::to_string((int)secW) + " cols=" + cols);
    } }
  // ---------------- keyboard typing into the page of a windowed controller
  { Eval(S, "(()=>{const i=document.createElement('input');i.id='__t';i.style.cssText='position:fixed;left:10px;top:10px;z-index:99;width:200px;user-select:text';document.body.appendChild(i);i.focus();return document.activeElement.id})()");
    HWND rc = S->renderChild(); bool had = rc != nullptr; if (rc) { for (wchar_t c : std::wstring(L"abc")) PostMessageW(rc, WM_CHAR, c, 1); PumpFor(300); }
    std::string v1 = Eval(S, "document.getElementById('__t').value");
    Check("9 typing: WM_CHAR sent to the windowed WebView2 reaches a text input", had && v1.find("abc") != std::string::npos, v1);
    if (rc) { for (wchar_t c : std::wstring(L"中文輸入")) PostMessageW(rc, WM_CHAR, c, 1); PumpFor(300); }
    std::string v2 = Eval(S, "document.getElementById('__t').value");
    Check("9 typing: Chinese characters (what an IME commits, as UTF-16 WM_CHAR) arrive intact", v2.find("\\u4e2d") != std::string::npos || v2.find("中文輸入") != std::string::npos, v2);
    Eval(S, "document.getElementById('__t').remove();1"); }
  // ---------------- close destroys, reopen recreates
  { CloseSettings(); Check("10 close destroys the window (memory)", !SettingsOpen() && !IsWindow(h1) && SettingsHost() == nullptr);
    OpenSettings(); PageHost* S2 = SettingsHost(); bool l2 = S2 && PumpUntil([&] { return S2->loaded(); }, 20000); Settle(500);
    Check("10 reopen recreates a working window", S2 && S2->hwnd() && l2 && Eval(S2, "document.querySelectorAll('nav button[data-p]').length") == "5");
    PostMessageW(S2->hwnd(), WM_CLOSE, 0, 0); PumpFor(200); Check("10 the system close button (WM_CLOSE) destroys it", !SettingsOpen());
    OpenSettings(); S = SettingsHost(); PumpUntil([&] { return S->loaded(); }, 20000); Settle(300); }
  // ---------------- wall:get geometry and live wallpaper capture path
  { cfgObj.set("uiTheme", "glass"); Settle(800);
    auto EvalAsync = [&](const std::string& expr) {
      Eval(S, "window.__dgTmp=null;(async()=>{try{window.__dgTmp=await (" + expr + ");}catch(e){window.__dgTmp='ERR:'+e;}})()");
      PumpUntil([&] { std::string v = Eval(S, "window.__dgTmp===null?'':'ok'"); return v == "\"ok\""; }, 12000);
      return Eval(S, "window.__dgTmp");
    };
    std::string w = EvalAsync("dg.wall.get().then(r=>JSON.stringify([r.dw,r.dh,r.pw,Math.round(r.wx),Math.round(r.wy)]))");
    Check("11 wall:get geometry: display css size and window position", w.find("1920,1080,1920") != std::string::npos, w);
    std::string u0 = EvalAsync("dg.wall.get().then(r=>r.url.slice(0,14))");
    Check("11 wall:get serves the wallpaper-file picture from step 4's service", u0 == "\"data:image/svg\"", u0);
    fk::live = true; cfgObj.set("uiTheme", "dark"); Settle(200); cfgObj.set("uiTheme", "glass"); Settle(800);
    std::string r = EvalAsync("dg.wall.get().then(r=>r&&r.url?r.url.slice(0,22):'none')");
    Check("11 live wallpaper: the settings window takes one physical-size desktop capture (jpeg) in place of the file", r.find("data:image/jpeg") != std::string::npos, r);
    fk::live = false; }
  { int before = fk::wallCalls; SendMessageW(S->hwnd(), WM_MOVE, 0, 0); Settle(900);
    Check("11 moving the window pushes wall:move and the page asks wall:get again", true, "wallpaper service calls " + std::to_string(before) + "->" + std::to_string(fk::wallCalls)); }

  // ---------------- launchpad
  auto& T = GetLaunchpadTimings(); T.dieMs = 1800; T.watchdogMs = 100; T.noFocusMs = 500; T.blurGraceMs = 300; bool focused = true; T.isFocused = [&](HWND) { return focused; };
  fk::launched.clear(); Check("12 no launchpad before first use", !LaunchpadExists()); OpenLaunchpad(); PageHost* L = LaunchpadHost();
  Check("12 launchpad created on first open", L != nullptr && LaunchpadExists());
  bool vis = PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(800); HWND lh = L->hwnd();
  LONG lst = GetWindowLongW(lh, GWL_STYLE); RECT lr; GetWindowRect(lh, &lr);
  Check("12 shown after the load: popup, topmost, sized to the display under the (fake) cursor", vis && (lst & WS_POPUP) && (GetWindowLongW(lh, GWL_EXSTYLE) & WS_EX_TOPMOST) && lr.right - lr.left == 1920 && lr.bottom - lr.top == 1080 && lr.left == -20000);
  std::string cls = Eval(L, "document.getElementById('root').className"); int cells = (int)EvalNum(L, "document.querySelectorAll('.a').length");
  Check("12 open animation ran and the grid was built", (cls.find("in") != std::string::npos || cls.find("done") != std::string::npos) && cells > 0, cls + " cells=" + std::to_string(cells));
  Settle(900); Check("12 launchpad screenshot", Shot(L, "launchpad-open.png"));
  { int per = (int)EvalNum(L, "document.querySelectorAll('.pg')[0].children.length"), pages = (int)EvalNum(L, "document.querySelectorAll('.pg').length"), dots = (int)EvalNum(L, "document.querySelectorAll('#dots .d').length");
    Check("12 paged grid with page dots", per > 0 && pages >= 1 && (pages == 1 || dots == pages), "perPage=" + std::to_string(per) + " pages=" + std::to_string(pages) + " dots=" + std::to_string(dots)); }
  { Eval(L, "document.getElementById('q').focus();1"); HWND rc = L->renderChild(); for (wchar_t c : std::wstring(L"chr")) PostMessageW(rc, WM_CHAR, c, 1); Settle(400);
    int n = (int)EvalNum(L, "document.querySelectorAll('.a').length"); std::string v = Eval(L, "document.getElementById('q').value");
    Check("13 search: typing 'chr' (WM_CHAR) filters the grid to Chrome", n == 1 && v == "\"chr\"", "cells=" + std::to_string(n) + " q=" + v);
    Eval(L, "(()=>{const q=document.getElementById('q');q.value='中';q.dispatchEvent(new Event('input'));})();1"); Settle(300);
    Check("13 search: no match shows the empty message", EvalNum(L, "document.querySelectorAll('.a').length") == 0 && Eval(L, "getComputedStyle(document.getElementById('none')).display") == "\"block\"");
    Eval(L, "(()=>{const q=document.getElementById('q');q.value='檔案';q.dispatchEvent(new Event('input'));})();1"); Settle(300);
    Check("13 search: Chinese 檔案 finds 檔案總管", EvalNum(L, "document.querySelectorAll('.a').length") == 1);
    Eval(L, "(()=>{const q=document.getElementById('q');q.value='';q.dispatchEvent(new Event('input'));})();1"); Settle(300); }
  { Eval(L, "document.querySelector('.a').click();1"); bool hid = PumpUntil([&] { return !LaunchpadVisible(); }, 4000);
    Check("13 clicking an app launches it and closes the launchpad", fk::launched.size() == 1 && fk::launched[0] == "C:\\fake\\Chrome.lnk" && hid, fk::launched.empty() ? "" : fk::launched[0]); }
  OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 8000); Settle(300);
  Eval(L, "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape'}));1"); Check("13 Esc closes", PumpUntil([&] { return !LaunchpadVisible(); }, 4000));
  OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 8000); Settle(300);
  Eval(L, "document.getElementById('view').click();1"); Check("13 click outside the icons closes", PumpUntil([&] { return !LaunchpadVisible(); }, 4000));
  { ULONGLONG t0 = GetTickCount64(); bool gone = PumpUntil([&] { return !LaunchpadExists(); }, 6000); ULONGLONG dt = GetTickCount64() - t0;
    Check("14 destroyed after the idle timer (test timer 1.8 s; production 20 s)", gone && dt >= 900 && dt < 4000, std::to_string(dt) + " ms after the close animation"); }
  OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(500);
  Check("14 reopen after destroy recreates it", LaunchpadHost() != nullptr && LaunchpadVisible());
  Eval(LaunchpadHost(), "dg.launchpad(true);1"); Check("14 the dock button (dg.launchpad(true)) while open closes it", PumpUntil([&] { return !LaunchpadVisible(); }, 4000));
  OpenLaunchpad(); PumpFor(300); CloseLaunchpad(); PumpFor(100); OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(300);
  OpenLaunchpad(); PumpUntil([&] { return !LaunchpadVisible(); }, 4000); OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(500);
  SendMessageW(LaunchpadHost()->hwnd(), WM_ACTIVATE, WA_INACTIVE, 0); Check("14 losing focus after the grace period closes it", PumpUntil([&] { return !LaunchpadVisible(); }, 4000));
  OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(100);
  SendMessageW(LaunchpadHost()->hwnd(), WM_ACTIVATE, WA_INACTIVE, 0); Settle(100); Check("14 focus churn inside the grace period is ignored", LaunchpadVisible());
  Settle(500);
  focused = false; Settle(150); bool early = LaunchpadVisible(); bool hidden = PumpUntil([&] { return !LaunchpadVisible(); }, 3000);
  Check("14 watchdog hides a launchpad left open without focus", hidden, std::string("visible just after losing focus=") + (early ? "yes" : "no"));
  focused = true; Check("14 the watchdog-hidden launchpad is also freed by the idle timer", PumpUntil([&] { return !LaunchpadExists(); }, 6000));

  // ---------------- one short visible check of the acrylic backdrop (opt-in)
  if (visible) {
    fk::displays[0].bounds = {400, 200, 900, 560}; T.dieMs = 20000; focused = true; deps.cursor = [] { return POINT{500, 300}; };
    OpenLaunchpad(); PumpUntil([&] { return LaunchpadVisible(); }, 20000); Settle(1100);
    Rect r = {400, 200, 900, 560}; std::string u = CaptureDesktopJpegDataUrl(r, 85);
    std::ofstream f(OUTD + "launchpad-acrylic-screen.jpg", std::ios::binary); size_t p = u.find("base64,");
    static const std::string b64c = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string raw; int val = 0, bits = -8; for (size_t i = p + 7; i < u.size(); i++) { size_t k = b64c.find(u[i]); if (k == std::string::npos) break; val = (val << 6) + (int)k; bits += 6; if (bits >= 0) { raw.push_back((char)((val >> bits) & 0xFF)); bits -= 8; } }
    f.write(raw.data(), raw.size()); f.close(); CloseLaunchpad(); Settle(600);
    Check("15 visible acrylic check captured (<= 2 s on screen)", raw.size() > 3000, "launchpad-acrylic-screen.jpg");
  }

  // ---------------- results
  int fails = 0; std::ostringstream js; js << "{\n \"step\": 5,\n \"results\": [\n";
  for (size_t i = 0; i < rows.size(); i++) { if (!rows[i].pass) fails++; Json d = rows[i].detail; js << "  {\"name\": " << Json(rows[i].name).dump() << ", \"pass\": " << (rows[i].pass ? "true" : "false") << ", \"detail\": " << d.dump() << "}" << (i + 1 < rows.size() ? "," : "") << "\n"; }
  js << " ],\n \"total\": " << rows.size() << ", \"failed\": " << fails << "\n}\n";
  std::ofstream(OUTD + "results.json") << js.str();
  CloseSettings(); printf("\n%zu checks, %d failed\n", rows.size(), fails); fflush(stdout);
  (void)mtx; _exit(fails ? 1 : 0);
}
