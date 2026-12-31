// Live Wallpaper engine (Web + Video) embedded behind Windows desktop icons (Win10 WorkerW & Win11 24H2+ Raised Desktop).
#include "live_wallpaper.h"
#include "wallpaper.h"
#include "../core/internal.h"
#include "../core/registry.h"
#include <wrl.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <vector>
#include "WebView2.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace dgn {
void* EnvPtr();  // platform/window.cpp

namespace livewp {
namespace {

const wchar_t* kWpClass = L"DGNLiveWallpaper";

struct DesktopHost {
  HWND progman = nullptr;
  HWND parent = nullptr;
  HWND insertAfter = nullptr;  // defView on Win11 24H2+, HWND_TOP on classic WorkerW
  HWND childWorkerW = nullptr;
  bool raisedDesktop = false;
};

static std::string ToLowerA(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

static bool IsVideoExt(const std::string& extLower) {
  return extLower == ".mp4" || extLower == ".webm" || extLower == ".mkv" || extLower == ".mov" || extLower == ".avi" || extLower == ".m4v";
}

static bool IsImageExt(const std::string& extLower) {
  return extLower == ".jpg" || extLower == ".jpeg" || extLower == ".png" || extLower == ".bmp" || extLower == ".webp" || extLower == ".gif";
}

static bool IsMediaType(const std::string& t) { return t == "video" || t == "image"; }

static bool IsHtmlExt(const std::string& extLower) {
  return extLower == ".html" || extLower == ".htm";
}

static std::string UrlEncodePath(const std::string& utf8) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(utf8.size() * 2);
  for (unsigned char c : utf8) {
    if (c == '\\') { out += '/'; continue; }
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[(c >> 4) & 0xF];
      out += hex[c & 0xF];
    }
  }
  return out;
}

static std::string MakeId() {
  static uint64_t seq = 0;
  char buf[64];
  snprintf(buf, sizeof buf, "wp_%llu_%llu", (unsigned long long)GetTickCount64(), (unsigned long long)(++seq));
  return buf;
}

static fs::path ThumbsDir() {
  fs::path p = fs::path(S().dataDir) / L"wp-thumbs";
  std::error_code ec;
  fs::create_directories(p, ec);
  return p;
}

static bool ExtractShellThumbJpeg(const std::wstring& filePath, const fs::path& outJpg) {
  ComPtr<IShellItem> item;
  if (FAILED(SHCreateItemFromParsingName(filePath.c_str(), nullptr, IID_PPV_ARGS(&item))) || !item) return false;
  ComPtr<IShellItemImageFactory> fac;
  if (FAILED(item.As(&fac)) || !fac) return false;
  HBITMAP hbmp = nullptr;
  SIZE sz{360, 202};
  HRESULT hr = fac->GetImage(sz, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &hbmp);
  if (FAILED(hr) || !hbmp) hr = fac->GetImage(sz, SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK, &hbmp);
  if (FAILED(hr) || !hbmp) return false;
  BITMAP bmInfo{};
  bool ok = false;
  if (GetObjectW(hbmp, sizeof(bmInfo), &bmInfo) && bmInfo.bmWidth > 0 && bmInfo.bmHeight > 0) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bmInfo.bmWidth;
    bi.bmiHeader.biHeight = -bmInfo.bmHeight;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    wall::Bitmap bm;
    bm.w = bmInfo.bmWidth;
    bm.h = bmInfo.bmHeight;
    bm.bgra.resize((size_t)bm.w * bm.h * 4);
    HDC dc = GetDC(nullptr);
    if (GetDIBits(dc, hbmp, 0, bm.h, bm.bgra.data(), &bi, DIB_RGB_COLORS)) {
      for (size_t i = 3; i < bm.bgra.size(); i += 4) bm.bgra[i] = 255;
      std::string jpg = WallpaperService::EncodeJpeg(bm, 84);
      if (!jpg.empty()) {
        std::ofstream f(outJpg, std::ios::binary | std::ios::trunc);
        if (f) { f.write(jpg.data(), (std::streamsize)jpg.size()); ok = f.good(); }
      }
    }
    ReleaseDC(nullptr, dc);
  }
  DeleteObject(hbmp);
  return ok;
}

static bool CopyOrResizePreviewJpeg(const std::wstring& srcImg, const fs::path& outJpg) {
  wall::Bitmap bm;
  if (!WallpaperService::DecodeFile(srcImg, bm) || bm.empty()) return false;
  // Downscale gently if huge
  const int maxW = 420;
  wall::Bitmap out = bm;
  if (bm.w > maxW) {
    int nw = maxW;
    int nh = std::max(1, (int)std::lround((double)bm.h * nw / bm.w));
    out = wall::Paint(&bm, "fill", nullptr, nw, nh, nw, nh, nullptr, nullptr);
  }
  std::string jpg = WallpaperService::EncodeJpeg(out, 84);
  if (jpg.empty()) return false;
  std::ofstream f(outJpg, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(jpg.data(), (std::streamsize)jpg.size());
  return f.good();
}

static DesktopHost FindDesktopHost() {
  DesktopHost h;
  h.progman = GetShellWindow();
  if (!h.progman) h.progman = FindWindowW(L"Progman", L"Program Manager");
  if (!h.progman) h.progman = FindWindowW(L"Progman", nullptr);
  if (!h.progman) return h;

  // Ask Explorer to spawn the background WorkerW layer (works on Win10, Win11 23H2, and Win11 24H2/26H2)
  DWORD_PTR res = 0;
  SendMessageTimeoutW(h.progman, 0x052C, 0x0000000D, 0x00000001, SMTO_NORMAL, 1000, &res);

  // Check Win11 24H2+ Raised Desktop: both SHELLDLL_DefView and WorkerW are direct children of Progman
  HWND defView = FindWindowExW(h.progman, nullptr, L"SHELLDLL_DefView", nullptr);
  HWND childW = FindWindowExW(h.progman, nullptr, L"WorkerW", nullptr);
  if (defView && childW) {
    h.parent = h.progman;
    h.insertAfter = defView;
    h.childWorkerW = childW;
    h.raisedDesktop = true;
    return h;
  }

  // Fallback classic Win10 / Win11 <=23H2: SHELLDLL_DefView is inside a top-level WorkerW, and the next WorkerW is the wallpaper host
  SendMessageTimeoutW(h.progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);
  defView = FindWindowExW(h.progman, nullptr, L"SHELLDLL_DefView", nullptr);
  childW = FindWindowExW(h.progman, nullptr, L"WorkerW", nullptr);
  if (defView && childW) {
    h.parent = h.progman;
    h.insertAfter = defView;
    h.childWorkerW = childW;
    h.raisedDesktop = true;
    return h;
  }

  struct EnumCtx { HWND worker = nullptr; } ctx;
  EnumWindows([](HWND top, LPARAM lp) -> BOOL {
    if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
      ((EnumCtx*)lp)->worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
      return FALSE;
    }
    return TRUE;
  }, (LPARAM)&ctx);

  if (ctx.worker) {
    h.parent = ctx.worker;
    h.insertAfter = HWND_TOP;
    h.raisedDesktop = false;
    return h;
  }

  // Last resort: attach directly under Progman behind DefView if present
  if (defView) {
    h.parent = h.progman;
    h.insertAfter = defView;
    h.raisedDesktop = true;
  }
  return h;
}

static LRESULT CALLBACK WpWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTTRANSPARENT;
  }
  return DefWindowProcW(h, m, wp, lp);
}

static void RegisterWpClass() {
  static bool reg = false;
  if (reg) return;
  reg = true;
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = WpWndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kWpClass;
  wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
  RegisterClassExW(&wc);
}

// Injected into every web/external wallpaper so pause/resume, mouse/wheel forwarding, and Wallpaper Engine Web APIs work cleanly
static const wchar_t* kWebCompatScript = LR"JS((()=>{
if(window.__dgWpCompat)return;
window.__dgWpCompat=true;
try{
  const st=document.createElement('style');
  st.textContent='html,body{user-select:none!important;}';
  (document.head||document.documentElement).appendChild(st);
}catch(e){}
window.__dgWpMouse=function(x,y,nx,ny){
  try{
    const el=document.elementFromPoint(x,y)||document.body||document.documentElement;
    if(!el)return;
    el.dispatchEvent(new MouseEvent('mousemove',{bubbles:true,cancelable:false,clientX:x,clientY:y,screenX:x,screenY:y}));
    if(window.PointerEvent)el.dispatchEvent(new PointerEvent('pointermove',{bubbles:true,cancelable:false,clientX:x,clientY:y,pointerType:'mouse',isPrimary:true}));
  }catch(e){}
};
window.__dgWpWheel=function(x,y,dy){
  try{
    const el=document.elementFromPoint(x,y)||document.scrollingElement||document.body||document.documentElement;
    if(!el)return;
    const ev=new WheelEvent('wheel',{bubbles:true,cancelable:true,clientX:x,clientY:y,deltaY:dy,deltaMode:0});
    el.dispatchEvent(ev);
    if(!ev.defaultPrevented){
      let cur=el;
      while(cur&&cur!==document.body&&cur!==document.documentElement){
        const cs=getComputedStyle(cur);
        if((cs.overflowY==='auto'||cs.overflowY==='scroll')&&cur.scrollHeight>cur.clientHeight+1){
          cur.scrollTop+=dy;
          return;
        }
        cur=cur.parentElement;
      }
      window.scrollBy({top:dy,left:0,behavior:'auto'});
    }
  }catch(e){}
};
window.__dgWpPause=function(p){
  try{
    if(window.__dgWpSetPaused)window.__dgWpSetPaused(!!p);
    if(window.wallpaperPropertyListener&&typeof window.wallpaperPropertyListener.setPaused==='function'){
      window.wallpaperPropertyListener.setPaused(!!p);
    }
    document.querySelectorAll('video,audio').forEach(v=>{
      try{ if(p) v.pause(); else { const pr=v.play(); if(pr&&pr.catch) pr.catch(()=>{}); } }catch(e){}
    });
  }catch(e){}
};
if(!window.wallpaperRegisterAudioListener){
  window.wallpaperRegisterAudioListener=function(cb){ window.__dgWpAudioCb=cb; };
}
})();)JS";

struct WpItem {
  std::string id;
  std::string title;
  std::string type;     // "builtin" | "video" | "web" | "url"
  std::string src;      // file path, folder path, url, or builtin preset key
  std::string entry;    // relative entry html for "web"
  std::string thumb;    // filename inside wp-thumbs (or empty)
  int64_t addedAt = 0;
};

struct Surface {
  int64_t displayId = 0;
  Rect bounds{};
  double scale = 1.0;
  HWND hwnd = nullptr;
  ComPtr<ICoreWebView2Controller> ctl;
  ComPtr<ICoreWebView2> web;
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  bool ready = false;
  bool autoPaused = false;
  bool effectivePaused = false;
  std::string loadedMode;
  std::string loadedSig;
  uint64_t mediaSeq = 0;
};

class Engine {
 public:
  explicit Engine(App& app) : app_(app) {}

  void Start() {
    RegisterWpClass();
    RegisterChannels();
    app_.cfg.onChange([this](const std::string& k, const Json&) { OnCfg(k); });
    app_.wm.onDisplaysChanged([this] {
      if (!active_) return;
      std::string sig = DisplaySig();
      if (sig == lastDisplaySig_) return; // ignore WM_SETTINGCHANGE broadcasts (e.g. toggling desktop icons) when monitors did not change
      lastDisplaySig_ = sig;
      Rebuild("displays");
    });
    app_.wm.onTick(100, [this] {   // back on the desktop: resume at once; pausing can wait for every 4th tick
      bool waiting = false;
      for (auto& kv : surfaces_) if (kv.second && kv.second->autoPaused) waiting = true;
      if (waiting || ++pollN_ % 4 == 0) PollAutoPause();
    });
    app_.wm.onTick(100, [this] { if (active_) if (Surface* lead = Leader()) AlignVideos(*lead); });   // keep the screens in step
    // Restore live wallpaper after startup settles
    if (app_.cfg.getBool("wpEnabled", false) && !app_.cfg.getStr("wpActiveId", "").empty()) {
      app_.wm.after(500, [this] { Sync("start"); });
    }
  }

  void Shutdown() {
    DestroyAll(true);
  }

  bool IsActive() const {
    return active_ && !surfaces_.empty();
  }
  std::wstring PhotoPath() const {
    // from the settings, not IsActive(): an auto-paused wallpaper still shows its picture. L"*": something that moves
    if (!app_.cfg.getBool("wpEnabled", false)) return L"";
    auto item = FindItem(app_.cfg.getStr("wpActiveId", ""));
    if (!item) return L"";
    return item->type == "image" ? W(item->src) : L"*";
  }

 private:
  App& app_;
  DesktopHost host_{};
  bool active_ = false;
  std::map<int64_t, std::unique_ptr<Surface>> surfaces_;
  POINT lastMouse_{-99999, -99999};
  unsigned pollN_ = 0;
  std::string lastDisplaySig_;

  // The one screen that makes sound and that the others keep time with: the primary, else the first. It never changes
  // while windows cover screens (handing the sound over stutters and jumps), so PollAutoPause keeps it playing.
  Surface* Leader() const {
    Surface* first = nullptr;
    for (auto& d : app_.wm.displays()) {
      auto it = surfaces_.find(d.id);
      if (it == surfaces_.end() || !it->second) continue;
      if (d.primary) return it->second.get();
      if (!first) first = it->second.get();
    }
    return first;
  }

  // Two players of the same file drift apart: hand the leader's position to the others.
  void AlignVideos(Surface& lead) {
    if (surfaces_.size() < 2 || !lead.web || !lead.ready || lead.loadedMode != "video" || app_.cfg.getBool("wpPaused", false)) return;
    std::vector<ComPtr<ICoreWebView2>> others;
    for (auto& kv : surfaces_) {
      auto& s = kv.second;
      if (s && s.get() != &lead && s->web && s->ready && !s->autoPaused && s->loadedSig == lead.loadedSig) others.push_back(s->web);
    }
    if (others.empty()) return;
    lead.web->ExecuteScript(L"window.__dgWpClock?window.__dgWpClock():null", Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
      [others](HRESULT hr, LPCWSTR json) -> HRESULT {
        if (FAILED(hr) || !json || wcscmp(json, L"null") == 0) return S_OK;
        const std::wstring js = L"if(window.__dgWpFollow)window.__dgWpFollow(" + std::wstring(json) + L");";
        for (auto& w : others) w->ExecuteScript(js.c_str(), nullptr);
        return S_OK;
      }).Get());
  }

  std::string DisplaySig() const {
    std::string s;
    for (auto& d : app_.wm.displays()) {
      s += std::to_string(d.id) + ":" + std::to_string(d.bounds.x) + "," + std::to_string(d.bounds.y) + "," +
           std::to_string(d.bounds.w) + "," + std::to_string(d.bounds.h) + "@" + std::to_string((int)std::lround(d.scale * 100)) + ";";
    }
    return s;
  }

  std::vector<WpItem> Library() const {
    std::vector<WpItem> out;
    Json arr = app_.cfg.get("wpLibrary");
    if (!arr.is_array()) return out;
    for (auto& j : arr) {
      if (!j.is_object()) continue;
      WpItem it;
      it.id = j.value("id", "");
      it.title = j.value("title", "");
      it.type = j.value("type", "");
      it.src = j.value("src", "");
      it.entry = j.value("entry", "");
      it.thumb = j.value("thumb", "");
      it.addedAt = j.value("addedAt", (int64_t)0);
      if (!it.id.empty() && IsMediaType(it.type)) out.push_back(std::move(it));
    }
    return out;
  }

  void SaveLibrary(const std::vector<WpItem>& list) {
    Json arr = Json::array();
    for (auto& it : list) {
      arr.push_back({
        {"id", it.id}, {"title", it.title}, {"type", it.type},
        {"src", it.src}, {"entry", it.entry}, {"thumb", it.thumb}, {"addedAt", it.addedAt}
      });
    }
    app_.cfg.set("wpLibrary", arr);
  }

  std::optional<WpItem> FindItem(const std::string& id) const {
    for (auto& it : Library()) if (it.id == id) return it;
    return std::nullopt;
  }

  std::vector<Display> TargetDisplays() const {
    auto ds = app_.wm.displays();
    if (ds.empty()) return {};
    std::string mode = app_.cfg.getStr("wpDisplay", "all");
    if (mode == "all") return ds;
    if (mode == "primary") {
      for (auto& d : ds) if (d.primary) return {d};
      return {ds[0]};
    }
    int64_t id = _atoi64(mode.c_str());
    for (auto& d : ds) if (d.id == id) return {d};
    return {ds[0]};
  }

  void NotifyWidgets() {
    auto& hk = GetHooks();
    if (hk.refreshWidgetsMode) hk.refreshWidgetsMode("livewall");
    if (hk.syncWidgetBackers) hk.syncWidgetBackers();
  }

  void RepaintDesktop() {
    if (host_.childWorkerW && IsWindow(host_.childWorkerW)) {
      InvalidateRect(host_.childWorkerW, nullptr, TRUE);
      RedrawWindow(host_.childWorkerW, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    }
    if (host_.parent && IsWindow(host_.parent)) {
      InvalidateRect(host_.parent, nullptr, TRUE);
      RedrawWindow(host_.parent, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
  }

  void DestroyAll(bool repaint) {
    bool wasActive = active_;
    active_ = false;
    for (auto& kv : surfaces_) {
      auto& s = kv.second;
      if (!s) continue;
      *s->alive = false;
      if (s->ctl) { s->ctl->Close(); s->ctl.Reset(); }
      s->web.Reset();
      if (s->hwnd && IsWindow(s->hwnd)) DestroyWindow(s->hwnd);
      s->hwnd = nullptr;
    }
    surfaces_.clear();
    if (repaint && wasActive) RepaintDesktop();
    if (wasActive) NotifyWidgets();
  }

  void PlaceSurface(Surface& s) {
    if (!s.hwnd || !host_.parent || !IsWindow(host_.parent)) return;
    POINT pt{s.bounds.x, s.bounds.y};
    MapWindowPoints(nullptr, host_.parent, &pt, 1);
    HWND after = host_.insertAfter ? host_.insertAfter : HWND_TOP;
    SetWindowPos(s.hwnd, after, pt.x, pt.y, s.bounds.w, s.bounds.h, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    if (s.ctl) {
      RECT rc{0, 0, s.bounds.w, s.bounds.h};
      s.ctl->put_Bounds(rc);
    }
  }

  int BrightnessOf(const Surface& s) const {   // percent, per screen
    Json m = app_.cfg.get("wpBright");
    const std::string key = std::to_string(s.displayId);
    if (!m.is_object() || !m.contains(key) || !m[key].is_number()) return 100;
    return std::max(20, std::min(100, (int)m[key].get<double>()));
  }

  void ApplyAudioAndProps(Surface& s) {
    if (!s.web) return;
    bool manPaused = app_.cfg.getBool("wpPaused", false);
    bool effPaused = manPaused || s.autoPaused;
    bool muted = app_.cfg.getBool("wpMuted", true) || &s != Leader();   // one screen speaks, not all of them
    int vol = std::max(0, std::min(100, app_.cfg.getInt("wpVolume", 0)));
    double spd = 1.0;
    Json spv = app_.cfg.get("wpSpeed");
    if (spv.is_number()) spd = std::max(0.25, std::min(3.0, spv.get<double>()));
    else if (spv.is_string()) { double x = atof(spv.get<std::string>().c_str()); if (x > 0) spd = std::max(0.25, std::min(3.0, x)); }
    std::string fit = app_.cfg.getStr("wpFit", "cover");

    ComPtr<ICoreWebView2_8> w8;
    if (SUCCEEDED(s.web.As(&w8)) && w8) {
      w8->put_IsMuted((muted || vol == 0 || effPaused) ? TRUE : FALSE);
    }
    if (!s.ready) return;

    Json payload = {
      {"paused", effPaused},
      {"muted", muted || vol == 0},
      {"volume", vol / 100.0},
      {"speed", spd},
      {"fit", fit},
      {"bright", BrightnessOf(s)}
    };
    std::string js = "if(window.__dgWpApply)window.__dgWpApply(" + payload.dump() + ");"
                     "if(window.__dgWpPause)window.__dgWpPause(" + std::string(effPaused ? "true" : "false") + ");";
    s.web->ExecuteScript(W(js).c_str(), nullptr);
    s.effectivePaused = effPaused;
  }

  void LoadItemIntoSurface(Surface& s, const WpItem& it) {
    if (!s.web) return;
    ComPtr<ICoreWebView2_3> w3;
    s.web.As(&w3);

    std::string fit = app_.cfg.getStr("wpFit", "cover");
    bool muted = app_.cfg.getBool("wpMuted", true);
    int vol = std::max(0, std::min(100, app_.cfg.getInt("wpVolume", 0)));
    double spd = 1.0;
    Json spv = app_.cfg.get("wpSpeed");
    if (spv.is_number()) spd = std::max(0.25, std::min(3.0, spv.get<double>()));
    else if (spv.is_string()) { double x = atof(spv.get<std::string>().c_str()); if (x > 0) spd = std::max(0.25, std::min(3.0, x)); }
    bool paused = app_.cfg.getBool("wpPaused", false) || s.autoPaused;

    std::string sig = it.id + "|" + it.type + "|" + it.src + "|" + it.entry;
    if (s.loadedSig == sig) {
      ApplyAudioAndProps(s);
      return;
    }
    s.loadedSig = sig;
    const bool wasReady = s.ready;   // read before clearing it, or the crossfade below is never taken
    s.ready = false;

    if (IsMediaType(it.type)) {
      fs::path vp = fs::u8path(it.src);
      std::error_code ec;
      if (!fs::exists(vp, ec)) {
        Log::d("[livewp] video missing: %s", it.src.c_str());
        return;
      }
      fs::path dir = vp.parent_path();
      std::string fname = U8(vp.filename().wstring());
      if (w3) {
        w3->SetVirtualHostNameToFolderMapping(L"dg.local", S().uiDir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
      }
      const std::string host = "wpm" + std::to_string(std::hash<std::wstring>{}(dir.wstring())) + ".local";
      if (w3) w3->SetVirtualHostNameToFolderMapping(W(host).c_str(), dir.wstring().c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
      uint64_t seq = ++s.mediaSeq;
      std::string mediaUrl = "https://" + host + "/" + UrlEncodePath(fname) + "?v=" + std::to_string(seq);

      // Fast path: keep wallpaper.html alive and crossfade directly inside the double-buffered <video> elements!
      if (wasReady && s.loadedMode == "video") {
        s.ready = true;
        Json opts = {
          {"paused", paused},
          {"muted", muted || vol == 0},
          {"volume", vol / 100.0},
          {"speed", spd},
          {"fit", fit}
        };
        std::string js = "if(window.__dgWpSwapVideo)window.__dgWpSwapVideo(" + Json(mediaUrl).dump() + "," + opts.dump() + ");";
        s.web->ExecuteScript(W(js).c_str(), nullptr);
        ApplyAudioAndProps(s);
        return;
      }

      s.loadedMode = "video";
      std::string url = "https://dg.local/wallpaper.html?mode=video&src=" + UrlEncodePath(mediaUrl) +
                        "&fit=" + UrlEncodePath(fit) +
                        "&vol=" + std::to_string(vol) +
                        "&bright=" + std::to_string(BrightnessOf(s)) +
                        "&muted=" + (muted || vol == 0 ? "1" : "0") +
                        "&speed=" + std::to_string(spd) +
                        "&paused=" + (paused ? "1" : "0");
      s.web->Navigate(W(url).c_str());
    } else if (it.type == "web") {
      fs::path dir = fs::u8path(it.src);
      std::error_code ec;
      if (!fs::exists(dir, ec)) {
        Log::d("[livewp] web folder missing: %s", it.src.c_str());
        return;
      }
      std::string entry = it.entry.empty() ? "index.html" : it.entry;
      s.loadedMode = "web";
      if (w3) w3->SetVirtualHostNameToFolderMapping(L"wpweb.local", dir.wstring().c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
      std::string url = "https://wpweb.local/" + UrlEncodePath(entry);
      s.web->Navigate(W(url).c_str());
    } else if (it.type == "url") {
      s.loadedMode = "url";
      s.web->Navigate(W(it.src).c_str());
    }
    ApplyAudioAndProps(s);
  }

  void CreateSurface(const Display& d, const WpItem& it) {
    auto* env = reinterpret_cast<ICoreWebView2Environment*>(EnvPtr());
    if (!env || !host_.parent || !IsWindow(host_.parent)) return;

    auto s = std::make_unique<Surface>();
    s->displayId = d.id;
    s->bounds = d.bounds;
    s->scale = d.scale > 0 ? d.scale : 1.0;

    DWORD ex = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | (host_.raisedDesktop ? WS_EX_LAYERED : 0);
    DWORD style = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_DISABLED;
    POINT pt{d.bounds.x, d.bounds.y};
    MapWindowPoints(nullptr, host_.parent, &pt, 1);

    s->hwnd = CreateWindowExW(ex, kWpClass, L"Auradesktop Live Wallpaper", style,
      pt.x, pt.y, d.bounds.w, d.bounds.h, host_.parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!s->hwnd) {
      Log::d("[livewp] CreateWindowExW failed err=%lu", GetLastError());
      return;
    }
    if (host_.raisedDesktop) {
      SetLayeredWindowAttributes(s->hwnd, 0, 255, LWA_ALPHA);
    }
    SetPropW(s->hwnd, L"NonRudeHWND", (HANDLE)TRUE);
    PlaceSurface(*s);

    Surface* sp = s.get();
    auto alive = s->alive;
    WpItem itemCopy = it;
    surfaces_[d.id] = std::move(s);

    env->CreateCoreWebView2Controller(sp->hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
      [this, sp, alive, itemCopy](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
        if (!*alive || !sp->hwnd || FAILED(hr) || !c) {
          Log::d("[livewp] controller failed hr=0x%08x", (unsigned)hr);
          return S_OK;
        }
        sp->ctl = c;
        c->get_CoreWebView2(&sp->web);
        ComPtr<ICoreWebView2Controller2> c2;
        if (SUCCEEDED(sp->ctl.As(&c2)) && c2) c2->put_DefaultBackgroundColor(COREWEBVIEW2_COLOR{255, 8, 10, 16});
        ComPtr<ICoreWebView2Settings> st;
        if (sp->web && SUCCEEDED(sp->web->get_Settings(&st)) && st) {
          st->put_AreDefaultContextMenusEnabled(FALSE);
          st->put_IsStatusBarEnabled(FALSE);
          st->put_IsZoomControlEnabled(FALSE);
          st->put_AreDevToolsEnabled(FALSE);
          st->put_IsBuiltInErrorPageEnabled(FALSE);
        }
        EventRegistrationToken tok{};
        sp->web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT { a->put_Handled(TRUE); return S_OK; }).Get(), &tok);
        sp->web->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
          [this, sp, alive](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) -> HRESULT {
            if (!*alive) return S_OK;
            sp->ready = true;
            PlaceSurface(*sp);
            ApplyAudioAndProps(*sp);
            return S_OK;
          }).Get(), &tok);
        sp->web->AddScriptToExecuteOnDocumentCreated(kWebCompatScript, nullptr);
        RECT rc{0, 0, sp->bounds.w, sp->bounds.h};
        sp->ctl->put_Bounds(rc);
        sp->ctl->put_IsVisible(TRUE);
        PlaceSurface(*sp);
        LoadItemIntoSurface(*sp, itemCopy);
        return S_OK;
      }).Get());
  }

  void Rebuild(const char* why) {
    Log::d("[livewp] rebuild reason=%s", why);
    DestroyAll(false);
    Sync(why);
  }

  void Sync(const char* why) {
    bool enabled = app_.cfg.getBool("wpEnabled", false);
    std::string activeId = app_.cfg.getStr("wpActiveId", "");
    auto item = activeId.empty() ? std::nullopt : FindItem(activeId);
    if (!enabled || !item) {
      DestroyAll(true);
      return;
    }

    if (!host_.parent || !IsWindow(host_.parent) || (host_.insertAfter && host_.raisedDesktop && !IsWindow(host_.insertAfter))) {
      host_ = FindDesktopHost();
      Log::d("[livewp] desktop host parent=%p after=%p raised=%d reason=%s",
        (void*)host_.parent, (void*)host_.insertAfter, host_.raisedDesktop ? 1 : 0, why);
    }
    if (!host_.parent) {
      Log::d("[livewp] no desktop host found");
      return;
    }

    auto targets = TargetDisplays();
    std::set<int64_t> wantIds;
    for (auto& d : targets) wantIds.insert(d.id);

    // Remove surfaces no longer targeted
    for (auto it = surfaces_.begin(); it != surfaces_.end();) {
      if (!wantIds.count(it->first)) {
        auto& s = it->second;
        if (s) {
          *s->alive = false;
          if (s->ctl) s->ctl->Close();
          if (s->hwnd && IsWindow(s->hwnd)) DestroyWindow(s->hwnd);
        }
        it = surfaces_.erase(it);
      } else {
        ++it;
      }
    }

    bool wasActive = active_;
    active_ = true;
    lastDisplaySig_ = DisplaySig();
    for (auto& d : targets) {
      auto it = surfaces_.find(d.id);
      if (it == surfaces_.end() || !it->second || !it->second->hwnd || !IsWindow(it->second->hwnd)) {
        CreateSurface(d, *item);
      } else {
        it->second->bounds = d.bounds;
        it->second->scale = d.scale > 0 ? d.scale : 1.0;
        PlaceSurface(*it->second);
        LoadItemIntoSurface(*it->second, *item);
      }
    }

    if (!wasActive) {
      NotifyWidgets();
      // Also notify again slightly after WebView2 paints so widgets grab fresh live backers
      app_.wm.after(300, [this] { NotifyWidgets(); });
    }
  }

  void OnCfg(const std::string& k) {
    if (k == "wpEnabled" || k == "wpActiveId" || k == "wpDisplay") {
      Sync(k.c_str());
    } else if (k == "wpPaused" || k == "wpMuted" || k == "wpVolume" || k == "wpSpeed" || k == "wpFit" || k == "wpBright") {
      for (auto& kv : surfaces_) if (kv.second) ApplyAudioAndProps(*kv.second);
    }
  }

  void PollAutoPause() {
    if (!active_ || surfaces_.empty()) return;
    // Screenshot overlays (Snipping Tool / ScreenClippingHost / ScreenSketch) look fullscreen: never pause or mute wallpaper during capture
    Platform::Fg fg;
    if (app_.plat.foregroundInfo(fg) && IsShotToolExe(fg.exe)) return;
    bool pauseFs = app_.cfg.getBool("wpPauseFs", true);
    bool pauseMax = app_.cfg.getBool("wpPauseMax", true);
    auto covered = [&](const Surface& s) {
      return (pauseFs && app_.plat.fullscreenOn(s.displayId)) || (pauseMax && app_.plat.maximisedNowOn(s.displayId));
    };
    bool allCovered = true;
    for (auto& kv : surfaces_) if (kv.second && !covered(*kv.second)) allCovered = false;
    Surface* lead = Leader();
    for (auto& kv : surfaces_) {
      auto& s = kv.second;
      if (!s || !s->ready) continue;
      // The leader keeps playing (and sounding) as long as any screen still shows the wallpaper.
      const bool shouldPause = s.get() == lead ? allCovered : covered(*s);
      if (shouldPause != s->autoPaused) {
        s->autoPaused = shouldPause;
        ApplyAudioAndProps(*s);
      }
    }
  }

  void PollMouse() {
    if (!active_ || surfaces_.empty()) return;
    if (app_.cfg.getBool("wpPaused", false)) return;
    POINT pt = app_.plat.cursorPos();
    if (pt.x == lastMouse_.x && pt.y == lastMouse_.y) return;
    lastMouse_ = pt;

    for (auto& kv : surfaces_) {
      auto& s = kv.second;
      if (!s || !s->ready || !s->web || s->effectivePaused) continue;
      const Rect& r = s->bounds;
      if (pt.x < r.x || pt.x >= r.x + r.w || pt.y < r.y || pt.y >= r.y + r.h) continue;
      double sc = s->scale > 0 ? s->scale : 1.0;
      double lx = (pt.x - r.x) / sc;
      double ly = (pt.y - r.y) / sc;
      double nx = r.w > 0 ? (double)(pt.x - r.x) / r.w : 0.5;
      double ny = r.h > 0 ? (double)(pt.y - r.y) / r.h : 0.5;
      char js[160];
      snprintf(js, sizeof js, "if(window.__dgWpMouse)window.__dgWpMouse(%.1f,%.1f,%.4f,%.4f);", lx, ly, nx, ny);
      s->web->ExecuteScript(W(js).c_str(), nullptr);
    }
  }

  Json ImportPath(const std::wstring& pathW, bool autoApply) {
    std::error_code ec;
    fs::path p(pathW);
    if (!fs::exists(p, ec)) return Json{{"ok", false}, {"error", "找不到指定的檔案或資料夾"}};

    WpItem item;
    item.id = MakeId();
    item.addedAt = (int64_t)std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();

    if (fs::is_directory(p, ec)) {
      fs::path pj = p / L"project.json";
      if (fs::exists(pj, ec)) {
        std::ifstream f(pj, std::ios::binary);
        std::stringstream ss; ss << f.rdbuf();
        std::string txt = ss.str();
        if (txt.size() >= 3 && (unsigned char)txt[0] == 0xEF) txt.erase(0, 3);
        Json pr = Json::parse(txt, nullptr, false);
        if (pr.is_object()) {
          std::string t = ToLowerA(pr.value("type", ""));
          if (t == "scene") {
            return Json{{"ok", false}, {"error", "目前尚未支援 Scene 類型桌布，請選擇 Web 或 Video 類型。"}};
          }
          std::string relFile = pr.value("file", "");
          std::string title = pr.value("title", "");
          std::string preview = pr.value("preview", "");
          if (t == "video" || (!relFile.empty() && IsVideoExt(ToLowerA(U8(fs::u8path(relFile).extension().wstring()))))) {
            fs::path vid = p / fs::u8path(relFile);
            if (!fs::exists(vid, ec)) return Json{{"ok", false}, {"error", "project.json 指定的影片檔不存在"}};
            item.type = "video";
            item.src = U8(vid.wstring());
            item.title = title.empty() ? U8(vid.stem().wstring()) : title;
          } else {
            return Json{{"ok", false}, {"error", "僅支援 Video 類型桌布（已移除 HTML / Web / Scene 支援）"}};
          }
          if (!preview.empty()) {
            fs::path pv = p / fs::u8path(preview);
            if (fs::exists(pv, ec)) {
              fs::path dst = ThumbsDir() / W(item.id + ".jpg");
              if (CopyOrResizePreviewJpeg(pv.wstring(), dst)) item.thumb = item.id + ".jpg";
            }
          }
        }
      }
      if (item.type.empty()) {
        // Plain folder: every video in it goes into the library (added last to first, so the first name ends on top)
        std::vector<fs::path> vids;
        for (auto& de : fs::directory_iterator(p, ec)) {
          const std::string x = ToLowerA(U8(de.path().extension().wstring()));
          if (de.is_regular_file(ec) && (IsVideoExt(x) || IsImageExt(x))) vids.push_back(de.path());
        }
        if (vids.empty()) return Json{{"ok", false}, {"error", "此資料夾中找不到支援的影片或照片（MP4 / WebM / MKV / MOV / JPG / PNG）"}};
        std::sort(vids.begin(), vids.end());
        if (vids.size() > 200) vids.resize(200);
        Json last; int n = 0;
        for (size_t i = vids.size(); i-- > 0;) {
          Json one = ImportPath(vids[i].wstring(), autoApply && i == 0);
          if (one.value("ok", false)) { last = one; n++; }
        }
        if (!n) return Json{{"ok", false}, {"error", "無法讀取所選檔案路徑"}};
        last["count"] = n;
        return last;
      }
    } else {
      std::string ext = ToLowerA(U8(p.extension().wstring()));
      if (IsVideoExt(ext) || IsImageExt(ext)) {
        item.type = IsImageExt(ext) ? "image" : "video";
        item.src = U8(p.wstring());
        item.title = U8(p.stem().wstring());
      } else {
        return Json{{"ok", false}, {"error", "僅支援影片（MP4 / WebM / MKV / MOV / AVI / M4V）與照片（JPG / PNG / WebP / BMP / GIF）"}};
      }
    }

    // Generate video thumbnail natively via Windows Shell if no preview yet
    if (item.thumb.empty() && IsMediaType(item.type)) {
      fs::path dst = ThumbsDir() / W(item.id + ".jpg");
      if (ExtractShellThumbJpeg(W(item.src), dst)) item.thumb = item.id + ".jpg";
    }

    auto lib = Library();
    // Deduplicate by type+src+entry
    for (auto& ex : lib) {
      if (ex.type == item.type && _stricmp(ex.src.c_str(), item.src.c_str()) == 0 && ex.entry == item.entry) {
        if (autoApply) {
          app_.cfg.set("wpActiveId", ex.id);
          app_.cfg.set("wpEnabled", true);
        }
        return Json{{"ok", true}, {"id", ex.id}, {"duplicate", true}};
      }
    }
    lib.insert(lib.begin(), item);
    SaveLibrary(lib);
    if (autoApply) {
      app_.cfg.set("wpActiveId", item.id);
      app_.cfg.set("wpEnabled", true);
    }
    return Json{{"ok", true}, {"id", item.id}};
  }

  Json BuildState() const {
    bool anyAutoPaused = false;
    for (auto& kv : surfaces_) if (kv.second && kv.second->autoPaused) anyAutoPaused = true;
    return Json{
      {"enabled", app_.cfg.getBool("wpEnabled", false)},
      {"activeId", app_.cfg.getStr("wpActiveId", "")},
      {"paused", app_.cfg.getBool("wpPaused", false)},
      {"autoPaused", anyAutoPaused},
      {"running", IsActive()},
      {"display", app_.cfg.getStr("wpDisplay", "all")},
      {"fit", app_.cfg.getStr("wpFit", "cover")},
      {"volume", app_.cfg.getInt("wpVolume", 0)},
      {"muted", app_.cfg.getBool("wpMuted", true)},
      {"speed", app_.cfg.get("wpSpeed").is_number() ? app_.cfg.get("wpSpeed").get<double>() : (app_.cfg.get("wpSpeed").is_string() ? std::max(0.25, atof(app_.cfg.get("wpSpeed").get<std::string>().c_str())) : 1.0)},
      {"pauseFs", app_.cfg.getBool("wpPauseFs", true)},
      {"pauseMax", app_.cfg.getBool("wpPauseMax", true)},
      {"mouse", true},
      {"hostMode", host_.raisedDesktop ? "win11-raised" : (host_.parent ? "workerw" : "idle")},
      {"library", [&] {
        Json out = Json::array();
        Json raw = app_.cfg.get("wpLibrary");
        if (raw.is_array()) for (auto& j : raw) if (j.is_object() && IsMediaType(j.value("type", ""))) out.push_back(j);
        return out;
      }()},
      {"builtins", Json::array()}
    };
  }

  void RegisterChannels() {
    app_.bridge.on("wp:state", [this](Window&, const Json&, Reply r) {
      r(BuildState());
    });

    app_.bridge.on("wp:pickVideo", [this](Window&, const Json&, Reply r) {
      ComPtr<IFileOpenDialog> dlg;
      if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg))) || !dlg) {
        r(Json{{"ok", false}, {"error", "無法開啟檔案選擇視窗"}});
        return;
      }
      COMDLG_FILTERSPEC filters[] = {
        {L"影片與照片", L"*.mp4;*.webm;*.mkv;*.mov;*.avi;*.m4v;*.jpg;*.jpeg;*.png;*.bmp;*.webp;*.gif"}
      };
      dlg->SetTitle(L"選擇桌布（影片或照片）");
      dlg->SetFileTypes(1, filters);
      dlg->SetOptions(FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
      HWND owner = GetHooks().settingsHwnd ? GetHooks().settingsHwnd() : nullptr;
      if (FAILED(dlg->Show(owner))) {
        r(Json{{"ok", false}, {"cancelled", true}});
        return;
      }
      ComPtr<IShellItem> item;
      PWSTR path = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item)) && item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        std::wstring wp(path);
        CoTaskMemFree(path);
        r(ImportPath(wp, true));
        return;
      }
      r(Json{{"ok", false}, {"error", "無法讀取所選檔案路徑"}});
    });

    app_.bridge.on("wp:pickFolder", [this](Window&, const Json&, Reply r) {
      ComPtr<IFileOpenDialog> dlg;
      if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg))) || !dlg) {
        r(Json{{"ok", false}, {"error", "無法開啟資料夾選擇視窗"}});
        return;
      }
      dlg->SetTitle(L"選擇網頁桌布或 Wallpaper Engine 資料夾");
      dlg->SetOptions(FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
      HWND owner = GetHooks().settingsHwnd ? GetHooks().settingsHwnd() : nullptr;
      if (FAILED(dlg->Show(owner))) {
        r(Json{{"ok", false}, {"cancelled", true}});
        return;
      }
      ComPtr<IShellItem> item;
      PWSTR path = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item)) && item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        std::wstring wp(path);
        CoTaskMemFree(path);
        r(ImportPath(wp, true));
        return;
      }
      r(Json{{"ok", false}, {"error", "無法讀取所選資料夾路徑"}});
    });

    app_.bridge.on("wp:addUrl", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(Json{{"ok", false}, {"error", "請輸入網址"}}); return; }
      std::string url = a[0].get<std::string>();
      std::string title = (a.size() >= 2 && a[1].is_string()) ? a[1].get<std::string>() : "";
      while (!url.empty() && isspace((unsigned char)url.front())) url.erase(url.begin());
      while (!url.empty() && isspace((unsigned char)url.back())) url.pop_back();
      if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
        r(Json{{"ok", false}, {"error", "網址須以 https:// 或 http:// 開頭"}});
        return;
      }
      if (title.empty()) {
        std::string host = url.substr(url.find("://") + 3);
        size_t sl = host.find('/');
        if (sl != std::string::npos) host = host.substr(0, sl);
        title = host.empty() ? "網頁桌布" : host;
      }
      WpItem it;
      it.id = MakeId();
      it.title = title;
      it.type = "url";
      it.src = url;
      it.addedAt = (int64_t)std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
      auto lib = Library();
      lib.insert(lib.begin(), it);
      SaveLibrary(lib);
      app_.cfg.set("wpActiveId", it.id);
      app_.cfg.set("wpEnabled", true);
      r(Json{{"ok", true}, {"id", it.id}});
    });

    app_.bridge.on("wp:addPath", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(Json{{"ok", false}, {"error", "無效路徑"}}); return; }
      r(ImportPath(W(a[0].get<std::string>()), true));
    });

    app_.bridge.on("wp:thumb", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(Json("")); return; }
      std::string id = a[0].get<std::string>();
      auto it = FindItem(id);
      if (!it) { r(Json("")); return; }
      fs::path tp;
      if (!it->thumb.empty()) {
        tp = ThumbsDir() / W(it->thumb);
      } else if (IsMediaType(it->type)) {
        tp = ThumbsDir() / W(it->id + ".jpg");
        std::error_code ec;
        if (!fs::exists(tp, ec)) ExtractShellThumbJpeg(W(it->src), tp);
      }
      std::error_code ec;
      if (!tp.empty() && fs::exists(tp, ec)) {
        r(Json(WallpaperService::DataUrlOfFile(tp.wstring())));
        return;
      }
      r(Json(""));
    });

    app_.bridge.on("wp:apply", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(false); return; }
      std::string id = a[0].get<std::string>();
      if (!FindItem(id)) { r(false); return; }
      app_.cfg.set("wpPaused", false);
      app_.cfg.set("wpActiveId", id);
      app_.cfg.set("wpEnabled", true);
      r(true);
    });

    app_.bridge.on("wp:remove", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(false); return; }
      std::string id = a[0].get<std::string>();
      auto lib = Library();
      std::string thumbFile;
      auto it = std::remove_if(lib.begin(), lib.end(), [&](const WpItem& w) {
        if (w.id == id) { thumbFile = w.thumb; return true; }
        return false;
      });
      if (it == lib.end()) { r(false); return; }
      lib.erase(it, lib.end());
      SaveLibrary(lib);
      if (!thumbFile.empty()) {
        std::error_code ec;
        fs::remove(ThumbsDir() / W(thumbFile), ec);
      }
      if (app_.cfg.getStr("wpActiveId", "") == id) {
        app_.cfg.set("wpActiveId", "");
        app_.cfg.set("wpEnabled", false);
      }
      r(true);
    });

    app_.bridge.on("wp:openFolder", [this](Window&, const Json& a, Reply r) {
      if (a.empty() || !a[0].is_string()) { r(false); return; }
      auto it = FindItem(a[0].get<std::string>());
      if (!it || it->type == "builtin" || it->type == "url") { r(false); return; }
      std::wstring p = W(it->src);
      std::error_code ec;
      if (fs::is_directory(fs::path(p), ec)) {
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
      } else {
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
      }
      r(true);
    });

    app_.bridge.on("wp:togglePause", [this](Window&, const Json&, Reply r) {
      bool p = !app_.cfg.getBool("wpPaused", false);
      app_.cfg.set("wpPaused", p);
      r(p);
    });

    app_.bridge.on("wp:stop", [this](Window&, const Json&, Reply r) {
      app_.cfg.set("wpEnabled", false);
      r(true);
    });
  }
};

Engine* g_eng = nullptr;
}  // namespace
}  // namespace livewp

void RegisterLiveWallpaper(App& app) {
  static livewp::Engine* eng = new livewp::Engine(app);
  livewp::g_eng = eng;
  auto& hk = GetHooks();
  hk.liveWallpaperActive = [] { return livewp::g_eng && livewp::g_eng->IsActive(); };
  hk.livePhotoPath = [] { return livewp::g_eng ? livewp::g_eng->PhotoPath() : std::wstring(); };
  hk.shutdownLiveWallpaper = [] { if (livewp::g_eng) livewp::g_eng->Shutdown(); };
  eng->Start();
}
DGN_REGISTER(livewall, RegisterLiveWallpaper);
}  // namespace dgn
