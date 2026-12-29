#include "wallpaper.h"
#include "../core/registry.h"
#include <objbase.h>
#include <shobjidl_core.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

using Microsoft::WRL::ComPtr;
namespace dgn {
using wall::Bitmap;
namespace {
std::string U8(const std::wstring& w) { if (w.empty()) return {}; int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr); std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr); return s; }
std::wstring W(const std::string& s) { if (s.empty()) return {}; int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w; }
int64_t Now() { return (int64_t)GetTickCount64(); }
bool FileExists(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
long long Mtime(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA d; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0; return ((long long)d.ftLastWriteTime.dwHighDateTime << 32) | d.ftLastWriteTime.dwLowDateTime; }
bool ReadFile(const std::wstring& p, std::string& out) { std::ifstream f(p, std::ios::binary); if (!f) return false; std::stringstream ss; ss << f.rdbuf(); out = ss.str(); return true; }
void CoInit() { HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); (void)hr; }   // RPC_E_CHANGED_MODE is fine: COM is up already
ComPtr<IWICImagingFactory> Wic() { CoInit(); ComPtr<IWICImagingFactory> f; CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)); return f; }
}  // namespace

std::wstring ExePathOfPid(DWORD pid) {
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return {};
  wchar_t b[1040]; DWORD n = 1040; std::wstring r; if (QueryFullProcessImageNameW(h, 0, b, &n)) r.assign(b, n); CloseHandle(h); return r;
}
static bool EndsWithNoCase(const std::wstring& s, const wchar_t* suf) { size_t n = wcslen(suf); return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suf) == 0; }

std::wstring WallpaperEngineExe() {
  struct Ctx { std::wstring found; } c;
  EnumWindows([](HWND h, LPARAM l) -> BOOL {
    wchar_t cls[64]; int n = GetClassNameW(h, cls, 64); if (n < 3 || wcsncmp(cls, L"WPE", 3) != 0) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid); std::wstring e = ExePathOfPid(pid);
    if (EndsWithNoCase(e, L"wallpaper64.exe") || EndsWithNoCase(e, L"wallpaper32.exe")) { ((Ctx*)l)->found = e; return FALSE; }
    return TRUE; }, (LPARAM)&c);
  return c.found;
}

// ---------------------------------------------------------------- images (WIC)
bool WallpaperService::DecodeFile(const std::wstring& path, Bitmap& out) {
  auto f = Wic(); if (!f) return false;
  ComPtr<IWICBitmapDecoder> dec; if (FAILED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return false;
  ComPtr<IWICBitmapFrameDecode> fr; if (FAILED(dec->GetFrame(0, &fr))) return false;
  ComPtr<IWICFormatConverter> cv; if (FAILED(f->CreateFormatConverter(&cv)) || FAILED(cv->Initialize(fr.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
  UINT w = 0, h = 0; cv->GetSize(&w, &h); if (!w || !h || (uint64_t)w * h > 200000000ull) return false;
  out.w = (int)w; out.h = (int)h; out.bgra.resize((size_t)w * h * 4);
  return SUCCEEDED(cv->CopyPixels(nullptr, w * 4, (UINT)out.bgra.size(), out.bgra.data()));
}
std::string WallpaperService::EncodeJpeg(const Bitmap& bm, int quality) {
  auto f = Wic(); if (!f || bm.empty()) return {};
  ComPtr<IStream> st; if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st))) return {};
  ComPtr<IWICBitmapEncoder> enc; if (FAILED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) || FAILED(enc->Initialize(st.Get(), WICBitmapEncoderNoCache))) return {};
  ComPtr<IWICBitmapFrameEncode> fr; ComPtr<IPropertyBag2> pb; if (FAILED(enc->CreateNewFrame(&fr, &pb))) return {};
  PROPBAG2 o{}; o.pstrName = const_cast<LPOLESTR>(L"ImageQuality"); VARIANT v; VariantInit(&v); v.vt = VT_R4; v.fltVal = quality / 100.f; pb->Write(1, &o, &v);
  if (FAILED(fr->Initialize(pb.Get())) || FAILED(fr->SetSize(bm.w, bm.h))) return {};
  WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR; fr->SetPixelFormat(&pf);
  std::vector<uint8_t> rgb((size_t)bm.w * bm.h * 3);
  for (size_t i = 0, n = (size_t)bm.w * bm.h; i < n; i++) { rgb[i * 3] = bm.bgra[i * 4]; rgb[i * 3 + 1] = bm.bgra[i * 4 + 1]; rgb[i * 3 + 2] = bm.bgra[i * 4 + 2]; }
  if (FAILED(fr->WritePixels(bm.h, bm.w * 3, (UINT)rgb.size(), rgb.data())) || FAILED(fr->Commit()) || FAILED(enc->Commit())) return {};
  HGLOBAL g = nullptr; GetHGlobalFromStream(st.Get(), &g); SIZE_T n = GlobalSize(g); void* p = GlobalLock(g); std::string s((const char*)p, n); GlobalUnlock(g); return s;
}
bool WallpaperService::EncodePngFile(const std::wstring& path, const Bitmap& bm) {
  auto f = Wic(); if (!f || bm.empty()) return false;
  ComPtr<IWICStream> st; if (FAILED(f->CreateStream(&st)) || FAILED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;
  ComPtr<IWICBitmapEncoder> enc; if (FAILED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || FAILED(enc->Initialize(st.Get(), WICBitmapEncoderNoCache))) return false;
  ComPtr<IWICBitmapFrameEncode> fr; if (FAILED(enc->CreateNewFrame(&fr, nullptr)) || FAILED(fr->Initialize(nullptr)) || FAILED(fr->SetSize(bm.w, bm.h))) return false;
  WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA; fr->SetPixelFormat(&pf);
  return SUCCEEDED(fr->WritePixels(bm.h, bm.w * 4, (UINT)bm.bgra.size(), const_cast<BYTE*>(bm.bgra.data()))) && SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
}
std::string WallpaperService::Base64(const std::string& s) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; o.reserve(s.size() * 4 / 3 + 4); size_t i = 0;
  for (; i + 2 < s.size(); i += 3) { unsigned v = ((unsigned char)s[i] << 16) | ((unsigned char)s[i + 1] << 8) | (unsigned char)s[i + 2]; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63]; }
  if (i + 1 == s.size()) { unsigned v = (unsigned char)s[i] << 16; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "=="; }
  else if (i + 2 == s.size()) { unsigned v = ((unsigned char)s[i] << 16) | ((unsigned char)s[i + 1] << 8); o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '='; }
  return o;
}
std::string WallpaperService::DataUrlOfFile(const std::wstring& path) {
  std::string raw; if (!ReadFile(path, raw)) return {};
  size_t d = path.rfind(L'.'); std::string ext = d == std::wstring::npos ? "png" : U8(path.substr(d + 1)); for (auto& c : ext) c = (char)tolower((unsigned char)c); if (ext == "jpg") ext = "jpeg";
  return "data:image/" + ext + ";base64," + Base64(raw);
}

// ---------------------------------------------------------------- what Windows says
WallpaperService& WallpaperService::Instance() { static WallpaperService s; return s; }

WallInfo WallpaperService::ViaCom() {
  CoInit(); ComPtr<IDesktopWallpaper> dw;
  if (FAILED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dw))) || !dw) throw 1;
  UINT n = 0; if (FAILED(dw->GetMonitorDevicePathCount(&n))) throw 2;
  WallInfo wi; wi.via = "com";
  for (UINT i = 0; i < n; i++) {
    LPWSTR id = nullptr; if (FAILED(dw->GetMonitorDevicePathAt(i, &id)) || !id) continue;
    RECT r{}; bool has = SUCCEEDED(dw->GetMonitorRECT(id, &r)); LPWSTR file = nullptr; std::wstring f;
    if (SUCCEEDED(dw->GetWallpaper(id, &file)) && file) { f = file; CoTaskMemFree(file); }
    CoTaskMemFree(id);
    if (has) { WallMonitor m; m.hasRect = true; m.l = r.left; m.t = r.top; m.r = r.right; m.b = r.bottom; m.file = f; wi.monitors.push_back(m); }
  }
  DESKTOP_WALLPAPER_POSITION pos = DWPOS_FILL; dw->GetPosition(&pos); COLORREF c = 0; dw->GetBackgroundColor(&c);
  wi.pos = (unsigned)pos < 6 ? wall::kPos[pos] : "fill"; wi.bg[0] = GetRValue(c); wi.bg[1] = GetGValue(c); wi.bg[2] = GetBValue(c);
  return wi;
}
WallInfo WallpaperService::ViaRegistry() {
  WallInfo wi; wi.via = "spi+registry";
  wchar_t b[520] = {0}; std::wstring file; if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, 520, b, 0)) file = b;
  auto str = [](const wchar_t* key, const wchar_t* name) { wchar_t v[128] = {0}; DWORD n = sizeof v; if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, v, &n) == ERROR_SUCCESS) return std::wstring(v); return std::wstring(); };
  std::wstring st = str(L"Control Panel\\Desktop", L"WallpaperStyle"), tile = str(L"Control Panel\\Desktop", L"TileWallpaper");
  wi.pos = tile == L"1" ? "tile" : st == L"0" ? "center" : st == L"2" ? "stretch" : st == L"6" ? "fit" : st == L"10" ? "fill" : st == L"22" ? "span" : "fill";
  int c[3] = {0, 0, 0}; std::wstring bgs = str(L"Control Panel\\Colors", L"Background");
  if (swscanf_s(bgs.c_str(), L"%d %d %d", &c[0], &c[1], &c[2]) == 3 && std::all_of(c, c + 3, [](int v) { return v >= 0 && v <= 255; })) for (int i = 0; i < 3; i++) wi.bg[i] = (uint8_t)c[i];
  WallMonitor m; m.file = file; wi.monitors.push_back(m);
  return wi;
}
WallInfo WallpaperService::Info() {
  int64_t now = Now(); if (haveInfo_ && now - infoAt_ < 2500) return info_;
  WallInfo v;
  if (infoOv_) v = infoOv_();
  else { try { v = ViaCom(); } catch (...) { try { v = ViaRegistry(); } catch (...) { v = WallInfo(); v.pos = "fill"; } } }
  info_ = v; infoAt_ = now; haveInfo_ = true; return v;
}
void WallpaperService::InvalidateInfo() { haveInfo_ = false; we_.have = false; }

static const WallMonitor* PickMonitor(const WallInfo& wi, long l, long t, long r, long b) {   // the entry at this physical rect (largest overlap); else the first
  const WallMonitor* best = nullptr; long long ba = 0;
  for (auto& m : wi.monitors) {
    if (!m.hasRect) continue;
    long long a = (long long)std::max(0L, std::min(m.r, r) - std::max(m.l, l)) * std::max(0L, std::min(m.b, b) - std::max(m.t, t));
    if (a > ba) { ba = a; best = &m; }
  }
  return best ? best : (wi.monitors.empty() ? nullptr : &wi.monitors[0]);
}
static bool VirtualRect(const WallInfo& wi, wall::VRect& v) {
  long l = 1000000000, t = l, r = -l, b = -l; bool any = false;
  for (auto& m : wi.monitors) if (m.hasRect) { any = true; l = std::min(l, m.l); t = std::min(t, m.t); r = std::max(r, m.r); b = std::max(b, m.b); }
  if (!any || r <= l) return false; v = {l, t, r, b}; return true;
}

// ---------------------------------------------------------------- Wallpaper Engine's own preview picture (per monitor), which stands in while it runs
std::map<int, std::wstring> WallpaperService::WeWalls() {
  if (weOv_) return weOv_();
  int64_t now = Now(); if (we_.have && now - we_.t < 2500) return we_.v;
  std::map<int, std::wstring> v; std::wstring exe = WallpaperEngineExe(); long long mt = 0;
  try {
    if (!exe.empty()) {
      std::wstring dir = exe.substr(0, exe.find_last_of(L"\\/")), cfgp = dir + L"\\config.json"; mt = Mtime(cfgp);
      if (we_.have && we_.exe == exe && we_.mt == mt) { we_.t = now; return we_.v; }
      std::string txt; if (ReadFile(cfgp, txt)) {
        if (txt.size() >= 3 && (unsigned char)txt[0] == 0xEF) txt.erase(0, 3);
        auto c = nlohmann::json::parse(txt);
        if (c.is_object()) for (auto& u : c.items()) {
          auto& uo = u.value(); if (!uo.is_object() || !uo["general"].is_object() || !uo["general"]["wallpaperconfig"].is_object()) continue;
          auto& sel = uo["general"]["wallpaperconfig"]["selectedwallpapers"]; if (!sel.is_object()) break;
          for (auto& m : sel.items()) {
            const std::string& k = m.key(); if (k.size() < 8 || k.compare(0, 7, "Monitor") != 0) continue;
            auto& o = m.value(); if (!o.is_object() || !o["file"].is_string()) continue;
            std::wstring file = W(o["file"].get<std::string>()), d = file;
            for (int i = 0; i < 2; i++) {   // project.json sits next to the file, or one folder up
              size_t p = d.find_last_of(L"\\/"); if (p == std::wstring::npos) break; d = d.substr(0, p);
              std::wstring pj = d + L"\\project.json"; if (!FileExists(pj)) continue;
              std::string t2; if (!ReadFile(pj, t2)) break; auto pr = nlohmann::json::parse(t2);
              if (pr.is_object() && pr["preview"].is_string()) { std::wstring pv = d + L"\\" + W(pr["preview"].get<std::string>()); if (FileExists(pv)) v[atoi(k.c_str() + 7)] = pv; }
              break;
            }
          }
          break;
        }
      }
    }
  } catch (...) {}
  we_.t = now; we_.exe = exe; we_.mt = mt; we_.v = v; we_.have = true; return v;
}

// ---------------------------------------------------------------- pictures
bool WallpaperService::DisplayOf(int64_t id, DisplayGeom& d) {
  if (lookup_ && lookup_(id, d)) return true;
  POINT pt{0, 0}; HMONITOR m = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY); MONITORINFO mi{sizeof mi}; if (!GetMonitorInfoW(m, &mi)) return false;
  d.id = id; d.index = 0; d.l = mi.rcMonitor.left; d.t = mi.rcMonitor.top; d.r = mi.rcMonitor.right; d.b = mi.rcMonitor.bottom; return true;
}
std::string WallpaperService::WallStatic(const DisplayGeom& d, int widthPx) {
  WallInfo wi = Info(); const WallMonitor* mon = PickMonitor(wi, d.l, d.t, d.r, d.b);
  std::wstring file = mon ? mon->file : L""; bool ok = !file.empty() && FileExists(file);
  int pw = std::max(1L, d.r - d.l), ph = std::max(1L, d.b - d.t); bool full = widthPx <= 0;
  char key[1500]; snprintf(key, sizeof key, "%s|%lld|%s|%d,%d,%d|%dx%d|%d", U8(file).c_str(), ok ? Mtime(file) : 0, wi.pos.c_str(), wi.bg[0], wi.bg[1], wi.bg[2], pw, ph, full ? 0 : widthPx);
  std::string k = key; for (int i = 0; i < 4; i++) { char b[40]; snprintf(b, sizeof b, "|%ld", i == 0 ? d.l : i == 1 ? d.t : i == 2 ? d.r : d.b); k += b; }
  auto it = cache_.find(k); if (it != cache_.end()) return it->second;
  if (cache_.size() >= 6) cache_.clear();
  Bitmap img; bool have = ok && DecodeFile(file, img);                // decoded for this one picture only, not kept
  int sw = full ? std::min({pw, have ? std::max(img.w, 1) : pw, 3840}) : widthPx; int sh = std::max(1, (int)std::floor((double)sw * ph / pw + 0.5));
  bool solid = file.empty();
  wall::VRect vr{}; bool hv = VirtualRect(wi, vr); wall::Pt dp{d.l, d.t};
  Bitmap out = wall::Paint(have ? &img : nullptr, wi.pos, (have || solid) ? wi.bg : nullptr, sw, sh, pw, ph, hv ? &vr : nullptr, &dp);
  std::string url = "data:image/jpeg;base64," + Base64(EncodeJpeg(out, full ? 88 : 85)); cache_[k] = url; return url;
}
std::string WallpaperService::GetPictureDataUrl(int64_t displayId, int widthPx, bool forSettings) {
  try {
    DisplayGeom d; if (!DisplayOf(displayId, d)) throw 1;
    if (forSettings) { auto s = shots_.find(displayId); if (s != shots_.end()) return s->second; }   // live wallpaper: the physical-size capture taken when the panel opened
    auto we = WeWalls();
    if (!we.empty()) { auto it = we.find(d.index); if (it == we.end()) it = we.find(0); if (it == we.end()) it = we.begin(); std::string u = DataUrlOfFile(it->second); if (!u.empty()) return u; }
    return WallStatic(d, forSettings ? 0 : widthPx);
  } catch (...) {
    Bitmap g = wall::Paint(nullptr, "fill", nullptr, 16, 9, 16, 9, nullptr, nullptr); return "data:image/jpeg;base64," + Base64(EncodeJpeg(g, 85));
  }
}

// ---------------------------------------------------------------- live wallpaper
std::optional<LiveInfo> WallpaperService::Live() {
  if (liveOv_) return liveOv_();
  if (GetHooks().liveWallpaperActive && GetHooks().liveWallpaperActive()) return LiveInfo{L"Auradesktop", "auradesktop-live"};
  std::wstring wpe = WallpaperEngineExe(); if (!wpe.empty()) return LiveInfo{wpe, "wallpaper-engine"};
  std::vector<HWND> hosts; if (HWND pm = FindWindowW(L"Progman", nullptr)) hosts.push_back(pm);
  for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"WorkerW", nullptr));) hosts.push_back(h);
  struct Ctx { std::wstring found; DWORD self; } c{L"", GetCurrentProcessId()};
  for (HWND host : hosts) {
    EnumChildWindows(host, [](HWND w, LPARAM l) -> BOOL {
      Ctx* x = (Ctx*)l; if (!IsWindowVisible(w)) return TRUE;
      wchar_t cls[64]; int n = GetClassNameW(w, cls, 64); if (n && wcscmp(cls, L"SHELLDLL_DefView") == 0) return TRUE;
      DWORD pid = 0; GetWindowThreadProcessId(w, &pid); if (pid == x->self) return TRUE;
      std::wstring e = ExePathOfPid(pid); if (!e.empty() && !EndsWithNoCase(e, L"\\explorer.exe") && !EndsWithNoCase(e, L"/explorer.exe")) { x->found = e; return FALSE; }
      return TRUE; }, (LPARAM)&c);
    if (!c.found.empty()) break;
  }
  if (c.found.empty()) return std::nullopt; return LiveInfo{c.found, "generic"};
}

// ---------------------------------------------------------------- the watch
std::string WallpaperService::Signature() {
  try {
    auto we = WeWalls(); std::string s;
    if (!we.empty()) { s = "we|"; for (auto& kv : we) s += std::to_string(kv.first) + "=" + U8(kv.second) + ";"; return s; }
    WallInfo wi = Info(); s = "win|" + wi.pos + "|" + std::to_string(wi.bg[0]) + "," + std::to_string(wi.bg[1]) + "," + std::to_string(wi.bg[2]);
    for (auto& m : wi.monitors) { s += "|" + std::to_string(m.l) + "," + std::to_string(m.t) + "," + std::to_string(m.r) + "," + std::to_string(m.b) + "," + U8(m.file) + "," + std::to_string(!m.file.empty() && FileExists(m.file) ? Mtime(m.file) : 0); }
    return s;
  } catch (...) { return {}; }
}
int WallpaperService::OnChanged(std::function<void()> cb) { cbs_.push_back(std::move(cb)); return (int)cbs_.size(); }
bool WallpaperService::Poll() {
  std::string k = Signature(); if (k == lastSig_ && primed_) return false;
  bool first = !primed_; lastSig_ = k; primed_ = true; if (first) return false;
  cache_.clear(); auto cbs = cbs_; for (auto& f : cbs) if (f) f(); return true;
}
LRESULT CALLBACK WatchProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_SETTINGCHANGE && w == SPI_SETDESKWALLPAPER) { auto& s = WallpaperService::Instance(); s.InvalidateInfo(); s.Poll(); return 0; }
  return DefWindowProcW(h, m, w, l);
}
void WallpaperService::StartMessageWatch() {
  if (msgWnd_) return;
  WNDCLASSW wc{}; wc.lpfnWndProc = WatchProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"DGNWallWatch"; RegisterClassW(&wc);
  msgWnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, L"DGNWallWatch", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);   // top-level (message-only windows get no broadcasts), never shown
}

// ---------------------------------------------------------------- the control panel's capture
bool WallpaperService::ShouldCapture(bool glassTheme, const std::string& why, int64_t nowMs) {
  if (!glassTheme) return false;
  if (why == "refocus") return nowMs - lastShotMs_ >= 60000;
  return true;   // open / reopen
}
bool WallpaperService::SettingsCapture(const CaptureReq& rq, int64_t nowMs) {
  lastShotMs_ = nowMs ? nowMs : 1;
  if (!Live()) { shots_.clear(); return false; }
  DisplayGeom d; if (!DisplayOf(rq.displayId, d)) return false;
  int w = (int)(d.r - d.l), h = (int)(d.b - d.t); if (w <= 0 || h <= 0) return false;
  bool ex = rq.settingsHwnd && rq.exclude && !rq.alreadyExcluded;
  if (ex) { rq.exclude(rq.settingsHwnd, true); Sleep(90); }
  HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc); BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
  void* bits = nullptr; HBITMAP bm = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0); bool ok = false;
  if (bm && bits) {
    HGDIOBJ old = SelectObject(mdc, bm); ok = BitBlt(mdc, 0, 0, w, h, sdc, d.l, d.t, SRCCOPY | CAPTUREBLT) != 0; SelectObject(mdc, old);
    if (ok) { Bitmap b; b.w = w; b.h = h; b.bgra.assign((uint8_t*)bits, (uint8_t*)bits + (size_t)w * h * 4); for (size_t i = 3; i < b.bgra.size(); i += 4) b.bgra[i] = 255; shots_[rq.displayId] = "data:image/jpeg;base64," + Base64(EncodeJpeg(b, 84)); }
  }
  if (bm) DeleteObject(bm); DeleteDC(mdc); ReleaseDC(nullptr, sdc);
  if (ex) rq.exclude(rq.settingsHwnd, false);
  return ok;
}
}  // namespace dgn
