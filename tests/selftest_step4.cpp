// Step 4 self-test: wallpaper maths/painting/WIC/COM/watch/settingsCapture, widgets logic/store/controller, and WebView2 render matrix.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wrl.h>
#include <WebView2.h>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "harness4.h"
#include "fakes/fakes.h"
#include "../src/wallpaper/fit.h"
#include "../src/wallpaper/wallpaper.h"
#include "../src/kinds/widgets/logic.h"
#include "../src/kinds/widgets/store.h"
#include "../src/kinds/widgets/widgets.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using namespace dgn;
using namespace h4;

static const wchar_t* kVerifyDir = L"D:\\deskglass-native\\.verify\\step4";
static const wchar_t* kTempDir = L"D:\\deskglass-native\\.test-profile\\step4";

static std::string Hex(uint8_t r, uint8_t g, uint8_t b) {
  char buf[16];
  snprintf(buf, sizeof buf, "#%02x%02x%02x", r, g, b);
  return buf;
}

static void PxAt(const wall::Bitmap& bm, int x, int y, uint8_t& r, uint8_t& g, uint8_t& b) {
  CHECK(x >= 0 && x < bm.w && y >= 0 && y < bm.h);
  const uint8_t* p = &bm.bgra[((size_t)y * bm.w + x) * 4];
  b = p[0]; g = p[1]; r = p[2];
}

static wall::Bitmap MakeTestImage(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
  wall::Bitmap bm;
  bm.w = w; bm.h = h;
  bm.bgra.resize((size_t)w * h * 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint8_t* p = &bm.bgra[((size_t)y * w + x) * 4];
      p[0] = b; p[1] = g; p[2] = r; p[3] = 255;
    }
  }
  return bm;
}

static wall::Bitmap MakeQuadrantImage(int w, int h) {
  wall::Bitmap bm;
  bm.w = w; bm.h = h;
  bm.bgra.resize((size_t)w * h * 4);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      uint8_t r = x < w / 2 ? 220 : 30;
      uint8_t g = y < h / 2 ? 190 : 40;
      uint8_t b = (x < w / 2) == (y < h / 2) ? 60 : 210;
      uint8_t* p = &bm.bgra[((size_t)y * w + x) * 4];
      p[0] = b; p[1] = g; p[2] = r; p[3] = 255;
    }
  }
  return bm;
}

static Display MakeDisp(int64_t id, int x, int y, int w, int h, double scale, bool primary) {
  Display d{};
  d.id = id;
  d.bounds = {x, y, w, h};
  d.workArea = {x, y, w, h - (int)std::floor(48 * scale + 0.5)};
  d.scale = scale;
  d.primary = primary;
  d.mon = nullptr;
  return d;
}

static std::string ReadFileAll(const std::wstring& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

static void WriteFileAll(const std::wstring& p, const std::string& s) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(s.data(), (std::streamsize)s.size());
}

// ---------------------------------------------------------------- WebView2 render matrix
struct RenderCase {
  const char* name;
  const char* theme;      // dark | glass
  const char* mode;       // file | backers
  const char* wallKind;   // dark | peach
  bool gotSize = false;
  bool gotGlass = false;
  int contentH = 0;
  int cardCount = 0;
  bool ok = false;
};

static std::string WallDataUrl(const char* kind) {
  wall::Bitmap bm;
  if (std::string(kind) == "peach") {
    bm.w = 480; bm.h = 270;
    bm.bgra.resize((size_t)bm.w * bm.h * 4);
    for (int y = 0; y < bm.h; y++) {
      for (int x = 0; x < bm.w; x++) {
        double tx = (double)x / (bm.w - 1), ty = (double)y / (bm.h - 1);
        uint8_t r = (uint8_t)std::clamp((int)(255 - 15 * ty), 0, 255);
        uint8_t g = (uint8_t)std::clamp((int)(198 - 40 * tx + 20 * ty), 0, 255);
        uint8_t b = (uint8_t)std::clamp((int)(168 - 35 * ty + 25 * tx), 0, 255);
        uint8_t* p = &bm.bgra[((size_t)y * bm.w + x) * 4];
        p[0] = b; p[1] = g; p[2] = r; p[3] = 255;
      }
    }
  } else {
    bm = wall::Paint(nullptr, "fill", nullptr, 480, 270, 1920, 1080, nullptr, nullptr);
  }
  std::string jpg = WallpaperService::EncodeJpeg(bm, 88);
  return "data:image/jpeg;base64," + WallpaperService::Base64(jpg);
}

static std::wstring FindUiDir() {
  wchar_t exe[MAX_PATH]{};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring p = exe;
  for (int i = 0; i < 4; i++) {
    size_t s = p.find_last_of(L"\\/");
    if (s == std::wstring::npos) break;
    p = p.substr(0, s);
    std::wstring cand = p + L"\\ui";
    if (GetFileAttributesW((cand + L"\\widgets.html").c_str()) != INVALID_FILE_ATTRIBUTES) return cand;
  }
  return L"D:\\deskglass-native-wt\\step4\\ui";
}

static std::string BuildShimJs(const std::string& theme, const std::string& mode, const std::string& wallUrl) {
  std::string js = R"JS(
(() => {
  const cfg = {
    uiTheme: ")JS" + theme + R"JS(",
    widgetCards: { clock: true, calendar: true, todo: true, countdown: true },
    todos: [{ text: "Check wallpaper fit", done: true }, { text: "Verify glass backers", done: false }],
    countdowns: [{ name: "Release", date: "2027-01-15" }]
  };
  const mode = ")JS" + mode + R"JS(";
  const wallUrl = ")JS" + wallUrl + R"JS(";
  const cfgCbs = [];
  const wallCbs = [];
  const activeCbs = [];
  const modeCbs = [];
  function post(m) { try { window.chrome.webview.postMessage(JSON.stringify(m)); } catch (e) {} }
  window.dg = {
    cfg: {
      all: () => Promise.resolve(Object.assign({}, cfg)),
      get: (k) => Promise.resolve(cfg[k]),
      set: (k, v) => { cfg[k] = v; cfgCbs.forEach(cb => cb(k, v)); return Promise.resolve(); },
      onChange: (cb) => { cfgCbs.push(cb); }
    },
    wall: {
      get: () => Promise.resolve({ url: wallUrl, pw: 1920, dx: 0, dy: 0, dw: 1920, dh: 1080, wx: 1540, wy: 40 }),
      onChange: (cb) => { wallCbs.push(cb); },
      onMove: () => {}
    },
    hitRects: () => {},
    ignoreMouse: () => {},
    log: (m) => post({ t: 'log', m }),
    widgetsSize: (h) => post({ t: 'wd:size', h }),
    glassRects: (o) => post({ t: 'glass-rects', o }),
    widgetsActive: (cb) => { activeCbs.push(cb); setTimeout(() => cb(true), 20); },
    widgetsMode: (cb) => { modeCbs.push(cb); setTimeout(() => cb(mode), 20); }
  };
  window.__dgTestApply = (t, m) => {
    cfg.uiTheme = t;
    cfgCbs.forEach(cb => cb('uiTheme', t));
    modeCbs.forEach(cb => cb(m));
  };
  window.__dgTestState = () => ({
    cls: document.body.className,
    wallSet: !!getComputedStyle(document.documentElement).getPropertyValue('--wall').trim(),
    cards: document.querySelectorAll('.card').length
  });
})();
)JS";
  return js;
}

static bool RunWebViewMatrix(std::vector<RenderCase>& cases, std::string& infoOut) {
  std::wstring uiDir = FindUiDir();
  std::wstring userData = std::wstring(kTempDir) + L"\\wv2";
  EnsureDir(userData);
  EnsureDir(kVerifyDir);

  const wchar_t* clsName = L"DGNStep4TestWin";
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = clsName;
  RegisterClassW(&wc);

  const int winW = 360, winH = 860;
  HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, clsName, L"Auradesktop Step4 Test",
                              WS_POPUP, -4000, -4000, winW, winH, nullptr, nullptr, wc.hInstance, nullptr);
  if (!hwnd) { infoOut = "CreateWindowExW failed"; return false; }

  bool envDone = false;
  HRESULT envHr = E_FAIL;
  ComPtr<ICoreWebView2Environment> env;
  HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, userData.c_str(), nullptr,
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [&](HRESULT r, ICoreWebView2Environment* e) -> HRESULT {
            envHr = r; env = e; envDone = true; return S_OK;
          }).Get());
  if (FAILED(hr)) { DestroyWindow(hwnd); infoOut = "CreateCoreWebView2EnvironmentWithOptions failed"; return false; }
  DWORD t0 = GetTickCount();
  while (!envDone && GetTickCount() - t0 < 15000) PumpMessages(20);
  if (!envDone || FAILED(envHr) || !env) { DestroyWindow(hwnd); infoOut = "WebView2 env timeout/fail"; return false; }

  bool ctlDone = false;
  HRESULT ctlHr = E_FAIL;
  ComPtr<ICoreWebView2Controller> ctl;
  env->CreateCoreWebView2Controller(
      hwnd,
      Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
          [&](HRESULT r, ICoreWebView2Controller* c) -> HRESULT {
            ctlHr = r; ctl = c; ctlDone = true; return S_OK;
          }).Get());
  t0 = GetTickCount();
  while (!ctlDone && GetTickCount() - t0 < 15000) PumpMessages(20);
  if (!ctlDone || FAILED(ctlHr) || !ctl) { DestroyWindow(hwnd); infoOut = "WebView2 controller timeout/fail"; return false; }

  ComPtr<ICoreWebView2> web;
  ctl->get_CoreWebView2(&web);
  ComPtr<ICoreWebView2Controller2> c2;
  if (SUCCEEDED(ctl.As(&c2))) c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{0, 0, 0, 0});
  RECT rc{0, 0, winW, winH};
  ctl->put_Bounds(rc);
  ctl->put_IsVisible(TRUE);

  ComPtr<ICoreWebView2_3> w3;
  if (SUCCEEDED(web.As(&w3))) {
    w3->SetVirtualHostNameToFolderMapping(L"dg.local", uiDir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
  }

  RenderCase* active = nullptr;
  EventRegistrationToken msgTok{};
  web->add_WebMessageReceived(
      Callback<ICoreWebView2WebMessageReceivedEventHandler>(
          [&](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
            LPWSTR s = nullptr;
            if (SUCCEEDED(a->TryGetWebMessageAsString(&s)) && s) {
              std::string u = U8(s);
              CoTaskMemFree(s);
              if (active) {
                try {
                  auto j = nlohmann::json::parse(u);
                  if (j.is_object()) {
                    std::string t = j.value("t", "");
                    if (t == "wd:size") {
                      active->gotSize = true;
                      if (j.contains("h") && j.at("h").is_number()) active->contentH = (int)j.at("h").get<double>();
                    } else if (t == "glass-rects") {
                      active->gotGlass = true;
                      if (j.contains("o") && j.at("o").is_object() && j.at("o").contains("cards") && j.at("o").at("cards").is_array()) {
                        active->cardCount = (int)j.at("o").at("cards").size();
                      }
                    }
                  }
                } catch (...) {}
              }
            }
            return S_OK;
          }).Get(), &msgTok);

  std::string darkUrl = WallDataUrl("dark");
  std::string peachUrl = WallDataUrl("peach");
  int okCount = 0;

  for (auto& c : cases) {
    active = &c;
    const std::string& wurl = std::string(c.wallKind) == "peach" ? peachUrl : darkUrl;
    std::wstring shim = h4::W(BuildShimJs(c.theme, c.mode, wurl));

    bool shimAdded = false;
    LPWSTR scriptId = nullptr;
    web->AddScriptToExecuteOnDocumentCreated(
        shim.c_str(),
        Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
            [&](HRESULT, LPCWSTR id) -> HRESULT {
              if (id) scriptId = _wcsdup(id);
              shimAdded = true;
              return S_OK;
            }).Get());
    t0 = GetTickCount();
    while (!shimAdded && GetTickCount() - t0 < 5000) PumpMessages(15);

    bool navDone = false, navOk = false;
    EventRegistrationToken navTok{};
    web->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [&](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
              BOOL b = FALSE; a->get_IsSuccess(&b); navOk = b != FALSE; navDone = true; return S_OK;
            }).Get(), &navTok);
    web->Navigate(L"https://dg.local/widgets.html");
    t0 = GetTickCount();
    while (!navDone && GetTickCount() - t0 < 10000) PumpMessages(20);
    web->remove_NavigationCompleted(navTok);

    // Wait for idle wallpaper canvas blur + ResizeObserver + mode/active timers
    PumpMessages(650);

    // Capture PNG preview
    std::wstring outPath = std::wstring(kVerifyDir) + L"\\" + h4::W(c.name) + L".png";
    ComPtr<IStream> st;
    bool capDone = false, capOk = false;
    if (SUCCEEDED(SHCreateStreamOnFileEx(outPath.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &st))) {
      web->CapturePreview(
          COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, st.Get(),
          Callback<ICoreWebView2CapturePreviewCompletedHandler>(
              [&](HRESULT r) -> HRESULT { capOk = SUCCEEDED(r); capDone = true; return S_OK; }).Get());
      t0 = GetTickCount();
      while (!capDone && GetTickCount() - t0 < 10000) PumpMessages(20);
    }

    if (scriptId) {
      web->RemoveScriptToExecuteOnDocumentCreated(scriptId);
      free(scriptId);
    }

    bool sizeOk = c.gotSize && c.contentH > 100;
    bool glassOk = std::string(c.mode) == "backers" ? (c.gotGlass && c.cardCount == 4) : true;
    c.ok = navOk && capOk && sizeOk && glassOk;
    if (c.ok) okCount++;
  }

  active = nullptr;
  web->remove_WebMessageReceived(msgTok);
  ctl->Close();
  DestroyWindow(hwnd);

  char buf[256];
  snprintf(buf, sizeof buf, "rendered=%d/%zu ui=%s", okCount, cases.size(), U8(uiDir).c_str());
  infoOut = buf;
  return okCount == (int)cases.size();
}

// ---------------------------------------------------------------- main
int wmain() {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  EnsureDir(kVerifyDir);
  EnsureDir(kTempDir);

  Runner T;
  auto& wall = WallpaperService::Instance();

  // 1. Fit math incl. two span offsets + Resize
  T.run("fit math: fill/fit/stretch/center/tile/span (two offsets) and resize", [&] {
    auto f = wall::FitRect("fill", 1000, 1000, 1920, 1080);
    CHECK_NEAR(f.w, 1920, 0.01); CHECK_NEAR(f.h, 1920, 0.01); CHECK_NEAR(f.x, 0, 0.01); CHECK_NEAR(f.y, -420, 0.01); CHECK(!f.tile);
    auto fi = wall::FitRect("fit", 1000, 1000, 1920, 1080);
    CHECK_NEAR(fi.w, 1080, 0.01); CHECK_NEAR(fi.h, 1080, 0.01); CHECK_NEAR(fi.x, 420, 0.01); CHECK_NEAR(fi.y, 0, 0.01);
    auto st = wall::FitRect("stretch", 100, 200, 1920, 1080);
    CHECK_NEAR(st.w, 1920, 0.01); CHECK_NEAR(st.h, 1080, 0.01); CHECK_NEAR(st.x, 0, 0.01); CHECK_NEAR(st.y, 0, 0.01);
    auto ct = wall::FitRect("center", 400, 200, 1920, 1080);
    CHECK_NEAR(ct.x, 760, 0.01); CHECK_NEAR(ct.y, 440, 0.01); CHECK_NEAR(ct.w, 400, 0.01); CHECK_NEAR(ct.h, 200, 0.01);
    auto tl = wall::FitRect("tile", 128, 128, 1920, 1080);
    CHECK(tl.tile); CHECK_NEAR(tl.w, 128, 0.01); CHECK_NEAR(tl.h, 128, 0.01);
    // Span across two 1920x1080 side-by-side displays (3840x1080 virtual desktop)
    auto sp0 = wall::FitRect("span", 1920, 1080, 3840, 1080, 0, 0);
    auto sp1 = wall::FitRect("span", 1920, 1080, 3840, 1080, 1920, 0);
    CHECK_NEAR(sp0.w, 3840, 0.01); CHECK_NEAR(sp0.h, 2160, 0.01);
    CHECK_NEAR(sp0.x, 0, 0.01); CHECK_NEAR(sp0.y, -540, 0.01);
    CHECK_NEAR(sp1.x, -1920, 0.01); CHECK_NEAR(sp1.y, -540, 0.01);
    CHECK_NEAR(sp0.x - sp1.x, 1920, 0.01);
    // Resize shrink (area average) and grow (bilinear) and identity
    wall::Bitmap src = MakeQuadrantImage(8, 8);
    wall::Bitmap same = wall::Resize(src, 8, 8);
    CHECK(same.bgra == src.bgra);
    wall::Bitmap sm = wall::Resize(src, 2, 2);
    CHECK(sm.w == 2 && sm.h == 2);
    uint8_t r, g, b; PxAt(sm, 0, 0, r, g, b);
    CHECK(r == 220 && g == 190 && b == 60);
    wall::Bitmap big = wall::Resize(sm, 8, 8);
    CHECK(big.w == 8 && big.h == 8);
    PxAt(big, 7, 7, r, g, b);
    CHECK(r == 30 && g == 40 && b == 60);
    T.ev("span0.x=0 span1.x=-1920 resize=ok");
  });

  // 2. Painting (all modes + solid + dark gradient)
  T.run("painting: fill/fit/stretch/center/tile/span, solid bg, neutral gradient", [&] {
    uint8_t bg[3] = {10, 20, 30};
    wall::Bitmap grad = wall::Paint(nullptr, "fill", nullptr, 64, 64, 640, 640, nullptr, nullptr);
    uint8_t r0, g0, b0, r1, g1, b1;
    PxAt(grad, 0, 0, r0, g0, b0);
    PxAt(grad, 0, 63, r1, g1, b1);
    CHECK(r0 == 34 && g0 == 36 && b0 == 46);
    CHECK(r1 == 20 && g1 == 21 && b1 == 26);

    wall::Bitmap solid = wall::Paint(nullptr, "fill", bg, 32, 16, 320, 160, nullptr, nullptr);
    PxAt(solid, 10, 8, r0, g0, b0);
    CHECK(r0 == 10 && g0 == 20 && b0 == 30);

    wall::Bitmap red = MakeTestImage(10, 10, 250, 0, 0);
    // Fit letterboxes left/right with bg color
    wall::Bitmap fit = wall::Paint(&red, "fit", bg, 100, 50, 1000, 500, nullptr, nullptr);
    PxAt(fit, 2, 25, r0, g0, b0); CHECK(r0 == 10 && g0 == 20 && b0 == 30);
    PxAt(fit, 50, 25, r0, g0, b0); CHECK(r0 == 250 && g0 == 0 && b0 == 0);
    // Stretch covers corners
    wall::Bitmap str = wall::Paint(&red, "stretch", bg, 100, 50, 1000, 500, nullptr, nullptr);
    PxAt(str, 0, 0, r0, g0, b0); CHECK(r0 == 250);
    PxAt(str, 99, 49, r0, g0, b0); CHECK(r0 == 250);
    // Center leaves border
    wall::Bitmap cen = wall::Paint(&red, "center", bg, 100, 100, 100, 100, nullptr, nullptr);
    PxAt(cen, 0, 0, r0, g0, b0); CHECK(r0 == 10 && g0 == 20 && b0 == 30);
    PxAt(cen, 50, 50, r0, g0, b0); CHECK(r0 == 250);
    // Tile repeats across entire canvas
    wall::Bitmap tile = wall::Paint(&red, "tile", bg, 50, 50, 50, 50, nullptr, nullptr);
    PxAt(tile, 49, 49, r0, g0, b0); CHECK(r0 == 250);
    // Span uses quadrant image across 2 monitors: left gets red/green, right gets blue
    wall::Bitmap quad = MakeQuadrantImage(200, 100);
    wall::VRect virt{0, 0, 200, 100};
    wall::Pt d0{0, 0}, d1{100, 0};
    wall::Bitmap spL = wall::Paint(&quad, "span", bg, 50, 50, 100, 100, &virt, &d0);
    wall::Bitmap spR = wall::Paint(&quad, "span", bg, 50, 50, 100, 100, &virt, &d1);
    PxAt(spL, 25, 12, r0, g0, b0);
    PxAt(spR, 25, 12, r1, g1, b1);
    CHECK(r0 == 220 && g0 == 190);
    CHECK(r1 == 30 && b1 == 210);
    T.ev("grad=" + Hex(34, 36, 46) + "->" + Hex(20, 21, 26) + " spanLR=distinct");
  });

  // 3. Wallpaper pipeline / COM / WIC / Wallpaper Engine override
  T.run("wallpaper pipeline: COM/registry info, WIC PNG/JPEG, data URL, WE override", [&] {
    wall.SetInfoOverride({});
    wall.SetLiveProbe({});
    wall.SetWallpaperEngineOverride({});
    wall.InvalidateInfo();
    WallInfo realInfo = wall.Info();
    CHECK(realInfo.via == "com" || realInfo.via == "spi+registry");

    std::wstring pngA = std::wstring(kTempDir) + L"\\wall_a.png";
    std::wstring pngWe = std::wstring(kTempDir) + L"\\wall_we.png";
    wall::Bitmap bmA = MakeTestImage(160, 90, 240, 180, 120);
    CHECK(WallpaperService::EncodePngFile(pngA, bmA));
    wall::Bitmap dec;
    CHECK(WallpaperService::DecodeFile(pngA, dec));
    CHECK(dec.w == 160 && dec.h == 90);
    uint8_t r, g, b; PxAt(dec, 10, 10, r, g, b);
    CHECK(r == 240 && g == 180 && b == 120);

    std::string jpg = WallpaperService::EncodeJpeg(bmA, 85);
    CHECK(jpg.size() > 100 && (unsigned char)jpg[0] == 0xFF && (unsigned char)jpg[1] == 0xD8);
    CHECK(WallpaperService::Base64("Man") == "TWFu");
    std::string rawUrl = WallpaperService::DataUrlOfFile(pngA);
    CHECK(rawUrl.rfind("data:image/png;base64,", 0) == 0);

    wall.SetDisplayLookup([](int64_t id, DisplayGeom& g) {
      g = {id, id == 2 ? 1 : 0, id == 2 ? 1920L : 0L, 0L, id == 2 ? 3840L : 1920L, 1080L};
      return true;
    });
    wall.SetInfoOverride([&]() {
      WallInfo wi; wi.via = "com"; wi.pos = "fill"; wi.bg[0] = 20; wi.bg[1] = 30; wi.bg[2] = 40;
      wi.monitors.push_back({true, 0, 0, 1920, 1080, pngA});
      return wi;
    });
    wall.SetWallpaperEngineOverride([]() { return std::map<int, std::wstring>{}; });
    wall.InvalidateInfo();
    std::string url480 = wall.GetPictureDataUrl(1, 480, false);
    CHECK(url480.rfind("data:image/jpeg;base64,", 0) == 0);

    // Wallpaper Engine preview takes priority over static wallpaper
    wall::Bitmap bmWe = MakeTestImage(64, 36, 40, 200, 150);
    CHECK(WallpaperService::EncodePngFile(pngWe, bmWe));
    wall.SetWallpaperEngineOverride([&]() { return std::map<int, std::wstring>{{0, pngWe}}; });
    std::string weUrl = wall.GetPictureDataUrl(1, 480, false);
    CHECK(weUrl.rfind("data:image/png;base64,", 0) == 0);

    wall.SetLiveProbe([]() -> std::optional<LiveInfo> { return LiveInfo{L"wallpaper64.exe", "wallpaper-engine"}; });
    CHECK(wall.LiveWallpaperActive());
    wall.SetLiveProbe([]() -> std::optional<LiveInfo> { return std::nullopt; });
    CHECK(!wall.LiveWallpaperActive());

    // Restore
    wall.SetWallpaperEngineOverride({});
    wall.SetInfoOverride({});
    wall.SetLiveProbe({});
    wall.InvalidateInfo();
    T.ev("realVia=" + realInfo.via + " realPos=" + realInfo.pos + " mons=" + std::to_string(realInfo.monitors.size()) + " jpgBytes=" + std::to_string(jpg.size()));
  });

  // 4. Watch + WM_SETTINGCHANGE
  T.run("watch: first poll primes, change fires OnChanged, WM_SETTINGCHANGE broadcast", [&] {
    int version = 1;
    std::wstring png1 = std::wstring(kTempDir) + L"\\w1.png";
    std::wstring png2 = std::wstring(kTempDir) + L"\\w2.png";
    WallpaperService::EncodePngFile(png1, MakeTestImage(16, 16, 10, 10, 10));
    WallpaperService::EncodePngFile(png2, MakeTestImage(16, 16, 200, 50, 50));
    wall.SetWallpaperEngineOverride([]() { return std::map<int, std::wstring>{}; });
    wall.SetInfoOverride([&]() {
      WallInfo wi; wi.via = "com"; wi.pos = "fill";
      wi.monitors.push_back({true, 0, 0, 1920, 1080, version == 1 ? png1 : png2});
      return wi;
    });
    int fires = 0;
    wall.OnChanged([&] { fires++; });
    wall.InvalidateInfo();
    // Prime (may return true if global singleton was already primed by earlier state, so reset by polling once)
    wall.Poll();
    fires = 0;
    CHECK(!wall.Poll());
    CHECK(fires == 0);
    version = 2;
    wall.InvalidateInfo();
    CHECK(wall.Poll());
    CHECK(fires == 1);
    CHECK(!wall.Poll());
    CHECK(fires == 1);

    // WM_SETTINGCHANGE window test
    wall.StartMessageWatch();
    HWND mw = FindWindowW(L"DGNWallWatch", nullptr);
    CHECK(mw != nullptr);
    version = 1;
    SendMessageW(mw, WM_SETTINGCHANGE, SPI_SETDESKWALLPAPER, 0);
    CHECK(fires == 2);

    wall.SetWallpaperEngineOverride({});
    wall.SetInfoOverride({});
    wall.InvalidateInfo();
    T.ev("fires=" + std::to_string(fires) + " msgWnd=ok");
  });

  // 5. SettingsCapture rules
  T.run("settingsCapture: glass/open/refocus 60s gating and non-live clear", [&] {
    wall.ClearSettingsShots();
    wall.SetLiveProbe([]() -> std::optional<LiveInfo> { return std::nullopt; });
    CHECK(!wall.ShouldCapture(false, "open", 100000));
    CHECK(wall.ShouldCapture(true, "open", 100000));
    CHECK(wall.ShouldCapture(true, "reopen", 100000));
    // Trigger non-live SettingsCapture: must return false and clear shots
    WallpaperService::CaptureReq req;
    req.displayId = 1;
    req.why = "open";
    CHECK(!wall.SettingsCapture(req, 100000));
    CHECK(!wall.HasSettingsShot(1));
    // Refocus gating (lastShotMs_ == 100000)
    CHECK(!wall.ShouldCapture(true, "refocus", 159999));
    CHECK(wall.ShouldCapture(true, "refocus", 160000));
    CHECK(wall.ShouldCapture(true, "open", 105000));

    // With live probe active, verify exclude callback is called (BitBlt may depend on desktop session)
    int exOn = 0, exOff = 0;
    wall.SetLiveProbe([]() -> std::optional<LiveInfo> { return LiveInfo{L"wallpaper64.exe", "wallpaper-engine"}; });
    wall.SetDisplayLookup([](int64_t id, DisplayGeom& g) { g = {id, 0, 0, 0, 32, 32}; return true; });
    req.settingsHwnd = (HWND)0x1234;
    req.exclude = [&](HWND, bool on) { if (on) exOn++; else exOff++; };
    req.alreadyExcluded = false;
    bool capOk = wall.SettingsCapture(req, 200000);
    CHECK(exOn == 1 && exOff == 1);
    if (capOk) CHECK(wall.HasSettingsShot(1));
    wall.SetLiveProbe({});
    wall.ClearSettingsShots();
    T.ev(std::string("refocus60s=ok exclude=1/1 liveBitBlt=") + (capOk ? "ok" : "unavailable"));
  });

  // 6. Mode switching (ModeFor + Controller deferred 60 ms tick)
  T.run("mode switching: ModeFor matrix and Controller deferred uiTheme transition", [&] {
    CHECK(std::string(wd::ModeFor(false, "dark")) == "file");
    CHECK(std::string(wd::ModeFor(true, "dark")) == "file");
    CHECK(std::string(wd::ModeFor(false, "glass")) == "file");
    CHECK(std::string(wd::ModeFor(true, "glass")) == "backers");

    fk::Reset();
    fk::g_displays = {MakeDisp(1, 0, 0, 1920, 1080, 1.0, true)};
    fk::g_cfg["uiTheme"] = "dark";
    fk::g_cfg["showWidgets"] = true;
    Config cfg; Platform plat; Bridge bridge; WindowManager wm; Glass glass;
    App app{cfg, plat, bridge, wm, glass};
    bool isLive = true;
    int64_t nowMs = 1000;
    wd::Deps deps;
    deps.live = [&]() -> std::optional<LiveInfo> { return isLive ? std::optional<LiveInfo>(LiveInfo{L"wp.exe", "wallpaper-engine"}) : std::nullopt; };
    deps.now = [&]() { return nowMs; };
    deps.startWatch = false;
    wd::Controller ctl(app, deps);
    ctl.Start();
    CHECK(ctl.mode() == "file");

    cfg.set("uiTheme", "glass");
    CHECK(ctl.mode() == "file");  // deferred by 60 ms
    nowMs += 59; ctl.Tick(nowMs);
    CHECK(ctl.mode() == "file");
    nowMs += 1; ctl.Tick(nowMs);
    CHECK(ctl.mode() == "backers");

    // Verify widgets:mode event pushed
    auto& fw = fk::F(ctl.window());
    bool sawBackers = false;
    for (auto& ev : fw.events) if (ev.first == "widgets:mode" && ev.second.is_string() && ev.second.get<std::string>() == "backers") sawBackers = true;
    CHECK(sawBackers);

    isLive = false;
    ctl.OnWatch();
    CHECK(ctl.mode() == "file");
    T.ev("dark->glass(60ms)->backers->watch(nonlive)->file");
  });

  // 7. Coverage (Covered rules + Controller UpdateActive)
  T.run("coverage: 90% threshold, maximised, non-main, fullscreen, hidden + backer toggle", [&] {
    wd::PxRect wr{1540, 40, 360, 700};
    CHECK(wd::Covered({}, wr, false, false));  // hidden
    CHECK(wd::Covered({}, wr, true, true));    // fullscreen
    CHECK(!wd::Covered({{wr, true, false}}, wr, false, true));  // non-main ignored
    CHECK(!wd::Covered({{{1540, 40, 320, 700}, false, true}}, wr, false, true));  // 88.9% < 90%
    CHECK(wd::Covered({{{1540, 40, 324, 700}, false, true}}, wr, false, true));   // 90.0% >= 90%
    CHECK(wd::Covered({{{1500, 10, 50, 50}, true, true}}, wr, false, true));      // maximised small overlap
    CHECK(!wd::Covered({{{0, 0, 1000, 1000}, true, true}}, wr, false, true));     // maximised no overlap

    fk::Reset();
    fk::g_displays = {MakeDisp(1, 0, 0, 1920, 1080, 1.0, true)};
    fk::g_cfg["uiTheme"] = "glass";
    fk::g_cfg["showWidgets"] = true;
    Config cfg; Platform plat; Bridge bridge; WindowManager wm; Glass glass;
    App app{cfg, plat, bridge, wm, glass};
    wd::Deps deps;
    deps.live = []() -> std::optional<LiveInfo> { return LiveInfo{L"wp.exe", "wallpaper-engine"}; };
    deps.startWatch = false;
    wd::Controller ctl(app, deps);
    ctl.Start();
    // Send 1 card
    Json gc = Json::object(); Json arr = Json::array();
    Json c = Json::object(); c["l"] = 4; c["t"] = 4; c["w"] = 352; c["h"] = 120; c["r"] = 22;
    arr.push_back(c); gc["cards"] = arr;
    fk::g_snd["glass-rects"](*ctl.window(), gc);
    CHECK(fk::Alive() == 1);
    CHECK(ctl.active());

    // Cover with fullscreen -> inactive, backers destroyed
    fk::g_fullscreen = true;
    ctl.UpdateActive();
    CHECK(!ctl.active());
    CHECK(ctl.flips() == 1);
    CHECK(fk::Alive() == 0);

    // Uncover -> active, backers recreated
    fk::g_fullscreen = false;
    ctl.UpdateActive();
    CHECK(ctl.active());
    CHECK(ctl.flips() == 2);
    CHECK(fk::Alive() == 1);
    T.ev("flips=2 backers=1->0->1");
  });

  // 8. Window size vs cards (Top / Layout / wd:size)
  T.run("window size vs cards: Top/Layout DIP scaling, side, clamping, wd:size handler", [&] {
    wd::PxRect b1{0, 0, 1920, 1080}, w1{0, 0, 1920, 1032};
    CHECK(wd::Top(b1, w1, true, 1.0) == 40);
    CHECK(wd::Top(b1, w1, false, 1.0) == 20);
    CHECK(wd::Top(b1, w1, true, 1.5) == 60);  // 28*1.5=42 + 12*1.5=18

    auto rRight = wd::Layout(b1, w1, true, "right", 520, 1.0);
    CHECK(rRight.x == 1540 && rRight.y == 40 && rRight.w == 360 && rRight.h == 520);
    auto rLeft = wd::Layout(b1, w1, true, "left", 520, 1.0);
    CHECK(rLeft.x == 20 && rLeft.y == 40 && rLeft.w == 360 && rLeft.h == 520);
    auto rMin = wd::Layout(b1, w1, true, "right", 5, 1.0);
    CHECK(rMin.h == 24);
    auto rMax = wd::Layout(b1, w1, true, "right", 2000, 1.0);
    CHECK(rMax.h == 1032 - 20 - 40);  // avail = 972

    fk::Reset();
    fk::g_displays = {MakeDisp(1, 0, 0, 1920, 1080, 1.0, true)};
    fk::g_cfg["widgetsSide"] = "right";
    fk::g_cfg["showMenubar"] = true;
    fk::g_cfg["showWidgets"] = true;
    Config cfg; Platform plat; Bridge bridge; WindowManager wm; Glass glass;
    App app{cfg, plat, bridge, wm, glass};
    wd::Deps deps; deps.live = []() -> std::optional<LiveInfo> { return std::nullopt; }; deps.startWatch = false;
    wd::Controller ctl(app, deps);
    ctl.Start();
    fk::g_snd["wd:size"](*ctl.window(), Json(480));
    CHECK(ctl.contentH() == 480);
    CHECK(ctl.window()->boundsPx().h == 480);
    // Clamp tall contentH
    fk::g_snd["wd:size"](*ctl.window(), Json(1500));
    CHECK(ctl.window()->boundsPx().h == 972);
    // Side switch
    cfg.set("widgetsSide", "left");
    CHECK(ctl.window()->boundsPx().x == 20);
    T.ev("right=1540 left=20 clampedH=972");
  });

  // 9. Backer list (BackerPlan + glass-rects + BackersBelow + shrink/destroy)
  T.run("backer list: BackerPlan scaling, glass-rects lifecycle, BackersBelow", [&] {
    std::vector<wd::Card> cs = {{4, 10, 352, 120, 22}, {4, 142, 352, 200, 22}};
    auto bp = wd::BackerPlan(cs, {1000, 40, 540, 900}, 1.5);
    CHECK(bp.size() == 2);
    CHECK(bp[0].kind == "wc0" && bp[0].rect.x == 1006 && bp[0].rect.y == 55 && bp[0].rect.w == 528 && bp[0].rect.h == 180);
    CHECK_NEAR(bp[0].radius, 33.0, 0.01);
    CHECK(bp[1].kind == "wc1" && bp[1].rect.y == 253);

    fk::Reset();
    fk::g_displays = {MakeDisp(1, 0, 0, 1920, 1080, 1.5, true)};
    fk::g_cfg["uiTheme"] = "glass";
    fk::g_cfg["showWidgets"] = true;
    Config cfg; Platform plat; Bridge bridge; WindowManager wm; Glass glass;
    App app{cfg, plat, bridge, wm, glass};
    wd::Deps deps;
    deps.live = []() -> std::optional<LiveInfo> { return LiveInfo{L"wp.exe", "wallpaper-engine"}; };
    deps.startWatch = false;
    wd::Controller ctl(app, deps);
    ctl.Start();

    auto mkCards = [](int n) {
      Json o = Json::object(), a = Json::array();
      for (int i = 0; i < n; i++) {
        Json c = Json::object(); c["l"] = 4; c["t"] = 4 + i * 110; c["w"] = 352; c["h"] = 100; c["r"] = 22;
        a.push_back(c);
      }
      o["cards"] = a;
      return o;
    };
    fk::g_snd["glass-rects"](*ctl.window(), mkCards(4));
    CHECK(fk::Alive() == 4);
    int botBefore = fk::g_toBottom;
    ctl.BackersBelow();
    CHECK(fk::g_toBottom == botBefore + 1);
    fk::g_snd["glass-rects"](*ctl.window(), mkCards(2));
    CHECK(fk::Alive() == 2);
    // Hiding widgets destroys backers
    cfg.set("showWidgets", false);
    CHECK(fk::Alive() == 0);
    T.ev("scale=1.5 4->2->0 backers");
  });

  // 10. Store round trip + Electron import
  T.run("store: FileKv atomic round trip, normalisation, SeedDefaults, Electron import", [&] {
    std::wstring path = std::wstring(kTempDir) + L"\\widgets-store.json";
    DeleteFileW(path.c_str());
    {
      wd::FileKv kv(path);
      wd::WidgetStore st(kv);
      st.SeedDefaults();
      CHECK(st.todos().is_array() && st.todos().empty());
      CHECK(st.countdowns().is_array() && st.countdowns().empty());
      CHECK(st.cards().is_object() && st.cards().at("clock").get<bool>());
      CHECK(st.side() == "right");

      std::string electronCfg = "\xEF\xBB\xBF" R"({
        "todos": [{"text":"Buy milk","done":true}, {"text":"Ship step 4"}, {"bad":123}],
        "countdowns": [{"name":"Demo","date":"2027-02-01"}, {"name":"Bad","date":"not-a-date"}],
        "widgetCards": {"clock":true,"calendar":false,"todo":true,"countdown":false},
        "widgetsSide": "left"
      })";
      int n = st.ImportElectron(electronCfg);
      CHECK(n == 4);
      CHECK(st.ImportElectron("{not json") == 0);
    }
    // Reload from disk in a fresh FileKv
    {
      wd::FileKv kv(path);
      wd::WidgetStore st(kv);
      auto todos = st.todos();
      CHECK(todos.size() == 2);
      CHECK(todos.at(0).at("text").get<std::string>() == "Buy milk" && todos.at(0).at("done").get<bool>());
      CHECK(todos.at(1).at("text").get<std::string>() == "Ship step 4" && !todos.at(1).at("done").get<bool>());
      auto cds = st.countdowns();
      CHECK(cds.size() == 1 && cds.at(0).at("name").get<std::string>() == "Demo");
      auto cards = st.cards();
      CHECK(cards.at("clock").get<bool>() && !cards.at("calendar").get<bool>() && !cards.at("countdown").get<bool>());
      CHECK(st.side() == "left");
    }
    std::string raw = ReadFileAll(path);
    CHECK(raw.find("Buy milk") != std::string::npos);
    T.ev("imported=4 reload=ok badDropped=ok");
  });

  // 11. WebView2 render matrix: 2 looks x 2 modes x dark/peach = 8 PNGs
  T.run("WebView2 render matrix: 2 looks x 2 modes x dark/peach (8 PNGs)", [&] {
    std::vector<RenderCase> cases = {
      {"wd-dark-file-dark",     "dark",  "file",    "dark"},
      {"wd-dark-file-peach",    "dark",  "file",    "peach"},
      {"wd-dark-backers-dark",  "dark",  "backers", "dark"},
      {"wd-dark-backers-peach", "dark",  "backers", "peach"},
      {"wd-glass-file-dark",    "glass", "file",    "dark"},
      {"wd-glass-file-peach",   "glass", "file",    "peach"},
      {"wd-glass-backers-dark", "glass", "backers", "dark"},
      {"wd-glass-backers-peach","glass", "backers", "peach"},
    };
    std::string info;
    bool ok = RunWebViewMatrix(cases, info);
    std::string detail;
    for (auto& c : cases) {
      if (!detail.empty()) detail += ", ";
      detail += std::string(c.name) + "(h=" + std::to_string(c.contentH) + ",c=" + std::to_string(c.cardCount) + (c.ok ? "" : ",FAIL") + ")";
    }
    T.ev(info + " | " + detail);
    CHECK(ok);
  });

  std::wstring jsonOut = std::wstring(kVerifyDir) + L"\\results.json";
  T.writeJson(jsonOut);
  printf("\nStep 4 summary: %d/%zu PASS (fails=%d) -> %s\n",
         (int)T.results.size() - T.fails, T.results.size(), T.fails, U8(jsonOut).c_str());
  CoUninitialize();
  return T.fails ? 1 : 0;
}
