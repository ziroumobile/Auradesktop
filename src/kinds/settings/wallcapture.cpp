#include "wallcapture.h"
#include <algorithm>
#include <vector>
#include <wincodec.h>
#include <wrl.h>
using Microsoft::WRL::ComPtr;
namespace dgn {
std::string Base64(const unsigned char* d, size_t n) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; o.reserve(n * 4 / 3 + 4); size_t i = 0;
  for (; i + 2 < n; i += 3) { unsigned v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2]; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63]; }
  if (i + 1 == n) { unsigned v = d[i] << 16; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "=="; }
  else if (i + 2 == n) { unsigned v = (d[i] << 16) | (d[i + 1] << 8); o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '='; }
  return o;
}
static std::string EncodeBmpJpeg(HBITMAP bmp, void* bits, int w, int h, int quality) {
  std::string out;
  ComPtr<IWICImagingFactory> f; ComPtr<IWICBitmapEncoder> enc; ComPtr<IStream> st; ComPtr<IWICBitmapFrameEncode> fr; ComPtr<IPropertyBag2> pb;
  if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) && SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &st)) &&
      SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, &pb))) {
    PROPBAG2 o{}; o.pstrName = const_cast<LPOLESTR>(L"ImageQuality"); VARIANT v; VariantInit(&v); v.vt = VT_R4; v.fltVal = quality / 100.f; pb->Write(1, &o, &v);
    fr->Initialize(pb.Get()); fr->SetSize(w, h); WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR; fr->SetPixelFormat(&pf);
    ComPtr<IWICBitmap> wb; f->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGR, w * 4, w * h * 4, (BYTE*)bits, &wb);
    ComPtr<IWICFormatConverter> cv; f->CreateFormatConverter(&cv); cv->Initialize(wb.Get(), pf, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    fr->WriteSource(cv.Get(), nullptr); fr->Commit(); enc->Commit();
    HGLOBAL hg = nullptr; GetHGlobalFromStream(st.Get(), &hg); SIZE_T n = GlobalSize(hg); void* p = GlobalLock(hg);
    if (p) { STATSTG ss{}; st->Stat(&ss, STATFLAG_NONAME); n = (SIZE_T)ss.cbSize.QuadPart; out = "data:image/jpeg;base64," + Base64((const unsigned char*)p, n); GlobalUnlock(hg); }
  }
  return out;
}
static bool NonBlankBits(const void* bits, int w, int h) {
  const auto* px = (const uint32_t*)bits;
  int sy = std::max(1, h / 12), sx = std::max(1, w / 12);
  int lit = 0;
  for (int y = sy / 2; y < h; y += sy) for (int x = sx / 2; x < w; x += sx) {
    uint32_t c = px[(size_t)y * w + x];
    if ((c & 0x00FFFFFFu) != 0) { if (++lit >= 4) return true; }
  }
  return false;
}
static std::vector<HWND> FindWallpaperCandidates(Rect r) {
  struct Ctx { Rect r; std::vector<std::pair<long long, HWND>> list; DWORD self = GetCurrentProcessId(); } ctx{r};
  auto addIfMatch = [](HWND w, Ctx* c, long long bonus) {
    RECT wr{}; if (!GetWindowRect(w, &wr)) return;
    int ix = std::max(c->r.x, (int)wr.left), iy = std::max(c->r.y, (int)wr.top);
    int rx = std::min(c->r.x + c->r.w, (int)wr.right), ry = std::min(c->r.y + c->r.h, (int)wr.bottom);
    if (rx <= ix || ry <= iy) return;
    long long area = (long long)(rx - ix) * (ry - iy);
    if (area < (long long)c->r.w * c->r.h / 4) return;
    c->list.push_back({area + bonus, w});
  };
  auto check = [](HWND w, LPARAM l) -> BOOL {
    auto* c = (Ctx*)l;
    if (!IsWindowVisible(w)) return TRUE;
    wchar_t cls[64]{}; GetClassNameW(w, cls, 64);
    if (wcscmp(cls, L"SHELLDLL_DefView") == 0 || wcscmp(cls, L"SysListView32") == 0) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(w, &pid); if (!pid || pid == c->self) return TRUE;
    wchar_t exe[520]{}; DWORD n = 520;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) { QueryFullProcessImageNameW(p, 0, exe, &n); CloseHandle(p); }
    for (wchar_t* q = exe; *q; ++q) *q = (wchar_t)towlower(*q);
    if (wcsstr(exe, L"\\explorer.exe") != nullptr) return TRUE;
    bool isWpe = wcsncmp(cls, L"WPE", 3) == 0 || wcsstr(exe, L"\\wallpaper64.exe") != nullptr || wcsstr(exe, L"\\wallpaper32.exe") != nullptr;
    RECT wr{}; if (!GetWindowRect(w, &wr)) return TRUE;
    int ix = std::max(c->r.x, (int)wr.left), iy = std::max(c->r.y, (int)wr.top);
    int rx = std::min(c->r.x + c->r.w, (int)wr.right), ry = std::min(c->r.y + c->r.h, (int)wr.bottom);
    if (rx <= ix || ry <= iy) return TRUE;
    long long area = (long long)(rx - ix) * (ry - iy);
    if (area >= (long long)c->r.w * c->r.h / 4) c->list.push_back({area + (isWpe ? 1000000000LL : 0), w});
    return TRUE;
  };
  if (HWND pm = FindWindowW(L"Progman", nullptr)) EnumChildWindows(pm, check, (LPARAM)&ctx);
  for (HWND ww = nullptr; (ww = FindWindowExW(nullptr, ww, L"WorkerW", nullptr));) {
    EnumChildWindows(ww, check, (LPARAM)&ctx);
    // Also try the WorkerW host itself if it does NOT contain SHELLDLL_DefView (icons)
    if (!FindWindowExW(ww, nullptr, L"SHELLDLL_DefView", nullptr)) addIfMatch(ww, &ctx, 0);
  }
  std::sort(ctx.list.begin(), ctx.list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<HWND> out;
  for (auto& kv : ctx.list) if (std::find(out.begin(), out.end(), kv.second) == out.end()) out.push_back(kv.second);
  return out;
}
std::string CaptureWallpaperJpegDataUrl(Rect r, int quality) {
  if (r.w <= 0 || r.h <= 0) return "";
  auto cands = FindWallpaperCandidates(r);
  if (cands.empty()) return "";
  HDC sc = GetDC(nullptr);
  std::string out;
  for (HWND wp : cands) {
    RECT wr{}; if (!GetWindowRect(wp, &wr)) continue;
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    if (ww <= 0 || wh <= 0) continue;
    HDC mem = CreateCompatibleDC(sc);
    BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), ww, -wh, 1, 32, BI_RGB};
    void* bits = nullptr; HBITMAP bmp = CreateDIBSection(sc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    BOOL ok = PrintWindow(wp, mem, PW_RENDERFULLCONTENT);
    GdiFlush();
    if (ok && bits && NonBlankBits(bits, ww, wh)) {
      if (ww == r.w && wh == r.h && wr.left == r.x && wr.top == r.y) {
        out = EncodeBmpJpeg(bmp, bits, ww, wh, quality);
      } else {
        int sx = std::max(0, r.x - (int)wr.left), sy = std::max(0, r.y - (int)wr.top);
        int cw = std::min(r.w, ww - sx), ch = std::min(r.h, wh - sy);
        if (cw > 0 && ch > 0) {
          HDC mem2 = CreateCompatibleDC(sc);
          BITMAPINFO bi2{}; bi2.bmiHeader = {sizeof(BITMAPINFOHEADER), r.w, -r.h, 1, 32, BI_RGB};
          void* bits2 = nullptr; HBITMAP bmp2 = CreateDIBSection(sc, &bi2, DIB_RGB_COLORS, &bits2, nullptr, 0);
          HGDIOBJ old2 = SelectObject(mem2, bmp2);
          StretchBlt(mem2, 0, 0, r.w, r.h, mem, sx, sy, cw, ch, SRCCOPY);
          GdiFlush();
          if (bits2 && NonBlankBits(bits2, r.w, r.h)) out = EncodeBmpJpeg(bmp2, bits2, r.w, r.h, quality);
          SelectObject(mem2, old2); DeleteObject(bmp2); DeleteDC(mem2);
        }
      }
    }
    SelectObject(mem, old); DeleteObject(bmp); DeleteDC(mem);
    if (!out.empty()) break;
  }
  ReleaseDC(nullptr, sc);
  return out;
}
std::string CaptureDesktopJpegDataUrl(Rect r, int quality) {
  if (r.w <= 0 || r.h <= 0) return "";
  HDC sc = GetDC(nullptr); HDC mem = CreateCompatibleDC(sc);
  BITMAPINFO bi{}; bi.bmiHeader = {sizeof(BITMAPINFOHEADER), r.w, -r.h, 1, 32, BI_RGB};
  void* bits = nullptr; HBITMAP bmp = CreateDIBSection(sc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  HGDIOBJ old = SelectObject(mem, bmp);
  BitBlt(mem, 0, 0, r.w, r.h, sc, r.x, r.y, SRCCOPY | CAPTUREBLT);
  GdiFlush(); SelectObject(mem, old); DeleteDC(mem); ReleaseDC(nullptr, sc);
  std::string out = EncodeBmpJpeg(bmp, bits, r.w, r.h, quality);
  DeleteObject(bmp);
  return out;
}
}
