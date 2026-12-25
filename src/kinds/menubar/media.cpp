#include "media.h"
#include "util.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <thread>
#include <mutex>
#include <deque>
#include <condition_variable>
#include <set>
#include <atomic>
#include <chrono>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")

using Microsoft::WRL::ComPtr;
using namespace winrt::Windows::Media::Control;
namespace dgn::s3 {
namespace {
std::string B64(const unsigned char* s, size_t n) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; size_t i = 0;
  for (; i + 2 < n; i += 3) { unsigned v = (s[i] << 16) | (s[i + 1] << 8) | s[i + 2]; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += t[v & 63]; }
  if (i + 1 == n) { unsigned v = s[i] << 16; o += t[v >> 18]; o += t[(v >> 12) & 63]; o += "=="; }
  else if (i + 2 == n) { unsigned v = (s[i] << 16) | (s[i + 1] << 8); o += t[v >> 18]; o += t[(v >> 12) & 63]; o += t[(v >> 6) & 63]; o += '='; }
  return o;
}
// Some players hand over the cover inside a black frame. Cut it only when it really is a frame: black on all four
// sides, the same width left/right and top/bottom. A dark cover with off-centre art is left alone.
WICRect ArtRect(IWICBitmapSource* src, UINT w, UINT h) {
  WICRect all{0, 0, (INT)w, (INT)h};
  if ((uint64_t)w * h > 4096ull * 4096ull) return all;
  std::vector<uint8_t> px((size_t)w * h * 4);
  if (FAILED(src->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) return all;
  auto black = [&](UINT x0, UINT y0, UINT dx, UINT dy, UINT n) {
    UINT dark = 0;
    for (UINT i = 0; i < n; i++) { const uint8_t* c = &px[((size_t)(y0 + i * dy) * w + x0 + i * dx) * 4]; if (c[3] < 16 || std::max({c[0], c[1], c[2]}) <= 18) dark++; }
    return dark * 100 >= n * 99;
  };
  UINT t = 0, bt = 0, l = 0, r = 0;
  while (t < h / 3 && black(0, t, 1, 0, w)) t++;
  while (bt < h / 3 && black(0, h - 1 - bt, 1, 0, w)) bt++;
  while (l < w / 3 && black(l, 0, 0, 1, h)) l++;
  while (r < w / 3 && black(w - 1 - r, 0, 0, 1, h)) r++;
  auto framed = [](UINT m1, UINT m2, UINT len) { UINT lo = std::min(m1, m2), hi = std::max(m1, m2); return lo * 100 >= len * 3 && hi < len / 3 && (hi - lo) * 100 <= len * 4; };
  if (!framed(l, r, w) || !framed(t, bt, h)) return all;
  return {(INT)l, (INT)t, (INT)(w - l - r), (INT)(h - t - bt)};
}
// the cover as a centre-cropped JPEG data URL, up to 480x480, or ""
std::string CoverOf(GlobalSystemMediaTransportControlsSessionMediaProperties const& p) {
  try {
    auto ref = p.Thumbnail(); if (!ref) return "";
    auto ras = ref.OpenReadAsync().get(); uint64_t sz = ras.Size(); if (sz == 0 || sz > 16 * 1024 * 1024) return "";
    winrt::Windows::Storage::Streams::DataReader rd(ras.GetInputStreamAt(0)); rd.LoadAsync((uint32_t)sz).get();
    std::vector<uint8_t> bytes(sz); rd.ReadBytes(bytes);
    ComPtr<IWICImagingFactory> fac; if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return "";
    ComPtr<IStream> ms; ms.Attach(SHCreateMemStream(bytes.data(), (UINT)bytes.size())); if (!ms) return "";
    ComPtr<IWICBitmapDecoder> dec; if (FAILED(fac->CreateDecoderFromStream(ms.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return "";
    ComPtr<IWICBitmapFrameDecode> fr; if (FAILED(dec->GetFrame(0, &fr))) return ""; UINT w = 0, h = 0; if (FAILED(fr->GetSize(&w, &h)) || !w || !h) return "";
    ComPtr<IWICFormatConverter> raw; if (FAILED(fac->CreateFormatConverter(&raw)) || FAILED(raw->Initialize(fr.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return "";
    const WICRect art = ArtRect(raw.Get(), w, h);
    const UINT side = (UINT)std::min(art.Width, art.Height), outSide = std::min(side, 480u);
    ComPtr<IWICBitmapClipper> clip; fac->CreateBitmapClipper(&clip); WICRect rc{art.X + (INT)((art.Width - side) / 2), art.Y + (INT)((art.Height - side) / 2), (INT)side, (INT)side}; if (FAILED(clip->Initialize(raw.Get(), &rc))) return "";
    ComPtr<IWICBitmapScaler> sc; fac->CreateBitmapScaler(&sc); if (FAILED(sc->Initialize(clip.Get(), outSide, outSide, WICBitmapInterpolationModeHighQualityCubic))) return "";
    ComPtr<IWICFormatConverter> cv; fac->CreateFormatConverter(&cv); if (FAILED(cv->Initialize(sc.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return "";
    // every step is checked: a half-written JPEG (thumbnail still arriving at a track change) must read as "no cover yet", so it is fetched again
    ComPtr<IStream> out; if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &out))) return "";
    ComPtr<IWICBitmapEncoder> enc; if (FAILED(fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) || FAILED(enc->Initialize(out.Get(), WICBitmapEncoderNoCache))) return "";
    ComPtr<IWICBitmapFrameEncode> fe; ComPtr<IPropertyBag2> pb; if (FAILED(enc->CreateNewFrame(&fe, &pb)) || FAILED(fe->Initialize(pb.Get())) || FAILED(fe->SetSize(outSide, outSide))) return "";
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR; if (FAILED(fe->SetPixelFormat(&pf)) || FAILED(fe->WriteSource(cv.Get(), nullptr)) || FAILED(fe->Commit()) || FAILED(enc->Commit())) return "";
    STATSTG st{}; if (FAILED(out->Stat(&st, STATFLAG_NONAME)) || !st.cbSize.QuadPart) return "";
    HGLOBAL hg = nullptr; if (FAILED(GetHGlobalFromStream(out.Get(), &hg))) return ""; auto* d = (unsigned char*)GlobalLock(hg); if (!d) return "";
    std::string url = "data:image/jpeg;base64," + B64(d, (size_t)st.cbSize.QuadPart); GlobalUnlock(hg); return url;
  } catch (...) { return ""; }
}

struct Media : IMediaBackend {
  std::thread th; std::atomic<bool> stopping{false}, started{false};
  std::mutex mu; std::condition_variable cv; std::deque<Json> out; std::deque<std::string> cmds;
  void start() override { if (started.exchange(true)) return; th = std::thread([this] { run(); }); }
  void stop() override { { std::lock_guard<std::mutex> g(mu); stopping = true; } cv.notify_all(); if (th.joinable()) th.join(); started = false; stopping = false; }
  bool pop(Json& o) override { std::lock_guard<std::mutex> g(mu); if (out.empty()) return false; o = std::move(out.front()); out.pop_front(); return true; }
  void command(const std::string& c) override { { std::lock_guard<std::mutex> g(mu); cmds.push_back(c); } cv.notify_one(); }
  void emit(const Json& j) { std::lock_guard<std::mutex> g(mu); if (out.size() > 8) out.pop_front(); out.push_back(j); }
  void run() {
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
    GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    try { mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get(); } catch (...) { emit({{"none", true}}); return; }
    std::string last, artKey, art, prevArt, prevAlbum; bool trackSameAlbum = false, artStale = false; int artTries = 0, tick = 0;
    std::set<std::string> playedApps;
    while (!stopping) {
      try {
        auto s = mgr.GetCurrentSession();
        std::deque<std::string> cs; { std::lock_guard<std::mutex> g(mu); cs.swap(cmds); }
        for (auto& c : cs) {
          if (!s) continue;
          try {
            if (c == "playpause") {
              auto ps = s.GetPlaybackInfo().PlaybackStatus();
              bool ok = (ps == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing)
                ? s.TryPauseAsync().get()
                : s.TryPlayAsync().get();
              if (!ok) s.TryTogglePlayPauseAsync().get();
              std::this_thread::sleep_for(std::chrono::milliseconds(120));
            } else if (c == "next") {
              s.TrySkipNextAsync().get();
            } else if (c == "prev") {
              s.TrySkipPreviousAsync().get();
            } else if (c.rfind("seek:", 0) == 0) {   // seconds; the API wants 100 ns ticks
              s.TryChangePlaybackPositionAsync((int64_t)(std::stod(c.substr(5)) * 1e7)).get();
            }
          } catch (...) {}
        }
        Json o;
        if (s) {
          auto p = s.TryGetMediaPropertiesAsync().get(); auto info = s.GetPlaybackInfo(); auto tl = s.GetTimelineProperties();
          std::string title = winrt::to_string(p.Title()), artist = winrt::to_string(p.Artist());
          auto trim = [](std::string& str) {
            size_t a = str.find_first_not_of(" \t\r\n"); if (a == std::string::npos) { str.clear(); return; }
            size_t b = str.find_last_not_of(" \t\r\n"); str = str.substr(a, b - a + 1);
          };
          trim(title); trim(artist);
          std::string app = winrt::to_string(s.SourceAppUserModelId());
          auto st = info.PlaybackStatus();
          bool isPlaying = (st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
          bool isPaused = (st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused);
          int64_t posSec = (int64_t)std::nearbyint(std::chrono::duration<double>(tl.Position()).count());
          int64_t durSec = (int64_t)std::nearbyint(std::chrono::duration<double>(tl.EndTime()).count());
          if (isPlaying) playedApps.insert(app);
          else if (st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Closed ||
                   st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Stopped ||
                   st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Opened) playedApps.erase(app);
          // Hide idle players (e.g. Apple Music just opened without playing a song yet)
          bool active = !title.empty() && (isPlaying || (isPaused && durSec > 0 && (playedApps.count(app) > 0 || posSec > 0)));
          if (!active) {
            artKey.clear(); art.clear(); prevArt.clear(); prevAlbum.clear(); trackSameAlbum = false; artStale = false; artTries = 0;
            o = {{"none", true}};
          } else {
            std::string album = winrt::to_string(p.AlbumTitle());
            std::string key = title + "|" + artist;
            if (key != artKey) {
              trackSameAlbum = !album.empty() && album == prevAlbum;
              artKey = key; prevArt = art; art.clear(); artStale = false; artTries = 0; prevAlbum = album;
            }
            // Same album (e.g. consecutive tracks in one LP) legitimately shares the cover bytes.
            // Different album / browser tabs: ignore identical previous cover so stale art never bleeds across tabs.
            if ((art.empty() || artStale) && (artTries < 24 || tick % 16 == 0)) { // some players publish the cover late: keep looking every few seconds
              artTries++;
              std::string g = CoverOf(p);
              if (!g.empty()) {
                // identical to the previous cover: may be stale, but after a moment show it anyway and keep looking
                if (trackSameAlbum || g != prevArt) { art = g; artStale = false; }
                else if (artTries >= 6) { art = g; artStale = true; }
              }
            }
            int64_t upd = std::chrono::duration_cast<std::chrono::milliseconds>(tl.LastUpdatedTime().time_since_epoch()).count() - 11644473600000LL;
            o = {{"none", false}, {"title", title}, {"artist", artist}, {"album", album},
                 {"playing", isPlaying},
                 {"pos", posSec},
                 {"posf", std::chrono::duration<double>(tl.Position()).count()},
                 {"dur", durSec},
                 {"upd", upd}, {"app", app}, {"art", art}};
          }
        } else { playedApps.clear(); artKey.clear(); art.clear(); prevArt.clear(); prevAlbum.clear(); trackSameAlbum = false; artStale = false; artTries = 0; o = {{"none", true}}; }
        std::string js = o.dump(); tick++;
        if (js != last || tick % 4 == 0) { last = js; emit(o); }  // on change, and the position about once a second
      } catch (...) { emit({{"none", true}}); }
      {
        std::unique_lock<std::mutex> lk(mu);
        cv.wait_for(lk, std::chrono::milliseconds(250), [this] { return stopping.load() || !cmds.empty(); });
      }
    }
  }
};
}
// never destroyed: its worker thread is still running at exit, and destroying a running std::thread aborts the program
IMediaBackend& RealMedia() { static Media* m = new Media; return *m; }
}
