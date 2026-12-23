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
// the cover as a 160x160 centre-cropped JPEG data URL, or ""
std::string CoverOf(GlobalSystemMediaTransportControlsSessionMediaProperties const& p) {
  try {
    auto ref = p.Thumbnail(); if (!ref) return "";
    auto ras = ref.OpenReadAsync().get(); uint64_t sz = ras.Size(); if (sz == 0 || sz > 16 * 1024 * 1024) return "";
    winrt::Windows::Storage::Streams::DataReader rd(ras.GetInputStreamAt(0)); rd.LoadAsync((uint32_t)sz).get();
    std::vector<uint8_t> bytes(sz); rd.ReadBytes(bytes);
    ComPtr<IWICImagingFactory> fac; if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return "";
    ComPtr<IStream> ms; ms.Attach(SHCreateMemStream(bytes.data(), (UINT)bytes.size())); if (!ms) return "";
    ComPtr<IWICBitmapDecoder> dec; if (FAILED(fac->CreateDecoderFromStream(ms.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return "";
    ComPtr<IWICBitmapFrameDecode> fr; dec->GetFrame(0, &fr); UINT w = 0, h = 0; fr->GetSize(&w, &h); if (!w || !h) return "";
    UINT side = std::min(w, h);
    ComPtr<IWICBitmapClipper> clip; fac->CreateBitmapClipper(&clip); WICRect rc{(INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side}; if (FAILED(clip->Initialize(fr.Get(), &rc))) return "";
    ComPtr<IWICBitmapScaler> sc; fac->CreateBitmapScaler(&sc); if (FAILED(sc->Initialize(clip.Get(), 160, 160, WICBitmapInterpolationModeHighQualityCubic))) return "";
    ComPtr<IWICFormatConverter> cv; fac->CreateFormatConverter(&cv); if (FAILED(cv->Initialize(sc.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return "";
    ComPtr<IStream> out; CreateStreamOnHGlobal(nullptr, TRUE, &out);
    ComPtr<IWICBitmapEncoder> enc; fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc); enc->Initialize(out.Get(), WICBitmapEncoderNoCache);
    ComPtr<IWICBitmapFrameEncode> fe; ComPtr<IPropertyBag2> pb; enc->CreateNewFrame(&fe, &pb); fe->Initialize(pb.Get()); fe->SetSize(160, 160);
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR; fe->SetPixelFormat(&pf); fe->WriteSource(cv.Get(), nullptr); fe->Commit(); enc->Commit();
    HGLOBAL hg = nullptr; GetHGlobalFromStream(out.Get(), &hg); SIZE_T n = GlobalSize(hg); auto* d = (unsigned char*)GlobalLock(hg);
    std::string url = "data:image/jpeg;base64," + B64(d, n); GlobalUnlock(hg); return url;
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
    std::string last, artKey, art, prevArt, prevAlbum; bool trackSameAlbum = false; int artTries = 0, tick = 0;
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
            artKey.clear(); art.clear(); prevArt.clear(); prevAlbum.clear(); trackSameAlbum = false; artTries = 0;
            o = {{"none", true}};
          } else {
            std::string album = winrt::to_string(p.AlbumTitle());
            std::string key = title + "|" + artist;
            if (key != artKey) {
              trackSameAlbum = !album.empty() && album == prevAlbum;
              artKey = key; prevArt = art; art.clear(); artTries = 0; prevAlbum = album;
            }
            // Same album (e.g. consecutive tracks in one LP) legitimately shares the cover bytes.
            // Different album / browser tabs: ignore identical previous cover so stale art never bleeds across tabs.
            if (art.empty() && artTries < 24) {
              artTries++;
              std::string g = CoverOf(p);
              if (!g.empty() && (trackSameAlbum || g != prevArt)) art = g;
            }
            int64_t upd = std::chrono::duration_cast<std::chrono::milliseconds>(tl.LastUpdatedTime().time_since_epoch()).count() - 11644473600000LL;
            o = {{"none", false}, {"title", title}, {"artist", artist}, {"album", album},
                 {"playing", isPlaying},
                 {"pos", posSec},
                 {"dur", durSec},
                 {"upd", upd}, {"app", app}, {"art", art}};
          }
        } else { playedApps.clear(); artKey.clear(); art.clear(); prevArt.clear(); prevAlbum.clear(); trackSameAlbum = false; artTries = 0; o = {{"none", true}}; }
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
IMediaBackend& RealMedia() { static Media m; return m; }
}
