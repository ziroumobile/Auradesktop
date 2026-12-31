#include <windows.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include "media.h"
#include "util.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <wrl/client.h>
#include <regex>
#include <map>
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
// Apple Music refuses the system's "change position", but its own scrubber takes a value (in seconds) through UI Automation.
// Its window has to exist: closed to the tray there is nothing to drag.
void SeekAppleMusic(double sec) {
  Microsoft::WRL::ComPtr<IUIAutomation> ui;
  if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ui)))) return;
  VARIANT id; VariantInit(&id); id.vt = VT_BSTR; id.bstrVal = SysAllocString(L"LCDScrubber");
  Microsoft::WRL::ComPtr<IUIAutomationCondition> want; ui->CreatePropertyCondition(UIA_AutomationIdPropertyId, id, &want);
  VariantClear(&id);
  if (!want) return;
  Microsoft::WRL::ComPtr<IUIAutomationElement> root; if (FAILED(ui->GetRootElement(&root)) || !root) return;
  Microsoft::WRL::ComPtr<IUIAutomationCondition> any; ui->CreateTrueCondition(&any);
  Microsoft::WRL::ComPtr<IUIAutomationElementArray> tops; if (FAILED(root->FindAll(TreeScope_Children, any.Get(), &tops)) || !tops) return;
  int n = 0; tops->get_Length(&n);
  for (int i = 0; i < n; i++) {
    Microsoft::WRL::ComPtr<IUIAutomationElement> top; if (FAILED(tops->GetElement(i, &top)) || !top) continue;
    int pid = 0; top->get_CurrentProcessId(&pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid); if (!p) continue;
    wchar_t path[1024]; DWORD len = 1024; const bool ours = QueryFullProcessImageNameW(p, 0, path, &len) && wcsstr(path, L"AppleMusic");
    CloseHandle(p);
    // a packaged app's frame belongs to another process, so look into windows named after it too
    BSTR name = nullptr; top->get_CurrentName(&name); const bool named = name && wcsstr(name, L"Apple Music"); SysFreeString(name);
    if (!ours && !named) continue;
    Microsoft::WRL::ComPtr<IUIAutomationElement> bar; if (FAILED(top->FindFirst(TreeScope_Descendants, want.Get(), &bar)) || !bar) continue;
    Microsoft::WRL::ComPtr<IUIAutomationRangeValuePattern> range; if (SUCCEEDED(bar->GetCurrentPatternAs(UIA_RangeValuePatternId, IID_PPV_ARGS(&range))) && range) { range->SetValue(sec); return; }
  }
}
}  // namespace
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
static std::string WinHttpGetBytes(const wchar_t* host, const std::wstring& path, size_t maxBytes) {
  std::string out;
  HINTERNET hs = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hs) return out;
  WinHttpSetTimeouts(hs, 2500, 2500, 3500, 3500);
  if (HINTERNET hc = WinHttpConnect(hs, host, INTERNET_DEFAULT_HTTPS_PORT, 0)) {
    if (HINTERNET hr = WinHttpOpenRequest(hc, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) {
      if (WinHttpSendRequest(hr, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(hr, nullptr)) {
        DWORD status = 0, ssz = sizeof(status);
        WinHttpQueryHeaders(hr, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
          char buf[8192]; DWORD got = 0;
          while (WinHttpQueryDataAvailable(hr, &got) && got > 0) {
            DWORD want = std::min<DWORD>(got, sizeof(buf));
            if (!WinHttpReadData(hr, buf, want, &got) || !got) break;
            out.append(buf, got);
            if (out.size() >= maxBytes) break;
          }
        }
      }
      WinHttpCloseHandle(hr);
    }
    WinHttpCloseHandle(hc);
  }
  WinHttpCloseHandle(hs);
  return out;
}
static std::string UrlEncUtf8(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
    else if (c == ' ') o += '+';
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
  }
  return o;
}
static bool IsBrowserApp(const std::string& app) {
  std::string a = app;
  for (auto& c : a) c = (char)tolower((unsigned char)c);
  for (const char* k : {"chrome", "brave", "msedge", "edge", "firefox", "opera", "vivaldi", "arc"}) {
    if (a.find(k) != std::string::npos) return true;
  }
  return false;
}
static std::string FetchYtHdCover(const std::string& title, const std::string& artist) {
  static std::map<std::string, std::string> cache;
  std::string key = title + "|" + artist;
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  if (cache.size() > 64) cache.clear();
  cache[key] = "";
  if (title.empty()) return "";
  std::string q = title + (artist.empty() ? "" : (" " + artist));
  std::string html = WinHttpGetBytes(L"www.youtube.com", W("/results?search_query=" + UrlEncUtf8(q)), 512 * 1024);
  if (html.empty()) return "";
  static const std::regex reVid("\"videoId\":\"([A-Za-z0-9_-]{11})\"");
  std::smatch m;
  if (!std::regex_search(html, m, reVid)) return "";
  std::string vid = m[1].str();
  for (const char* suf : {"/maxresdefault.jpg", "/sddefault.jpg", "/hqdefault.jpg"}) {
    std::string jpg = WinHttpGetBytes(L"i.ytimg.com", W("/vi/" + vid + suf), 1024 * 1024);
    if (jpg.size() >= 4096 && (unsigned char)jpg[0] == 0xFF && (unsigned char)jpg[1] == 0xD8) {
      std::string url = "data:image/jpeg;base64," + B64((const unsigned char*)jpg.data(), jpg.size());
      cache[key] = url;
      return url;
    }
  }
  return "";
}

// Return cover image as a data URL without degrading quality or double-encoding.
// Passes original bytes untouched when there is no black frame and resolution <= 1280px.
std::string CoverOf(GlobalSystemMediaTransportControlsSessionMediaProperties const& p, const std::string& title, const std::string& artist, const std::string& app) {
  try {
    UINT srcW = 0, srcH = 0;
    std::string smtcUrl;
    if (auto ref = p.Thumbnail()) {
      auto ras = ref.OpenReadAsync().get(); uint64_t sz = ras.Size();
      if (sz > 0 && sz <= 16 * 1024 * 1024) {
        winrt::Windows::Storage::Streams::DataReader rd(ras.GetInputStreamAt(0)); rd.LoadAsync((uint32_t)sz).get();
        std::vector<uint8_t> bytes(sz); rd.ReadBytes(bytes);
        ComPtr<IWICImagingFactory> fac;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) {
          ComPtr<IStream> ms; ms.Attach(SHCreateMemStream(bytes.data(), (UINT)bytes.size()));
          ComPtr<IWICBitmapDecoder> dec; ComPtr<IWICBitmapFrameDecode> fr;
          if (ms && SUCCEEDED(fac->CreateDecoderFromStream(ms.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr))) {
            fr->GetSize(&srcW, &srcH);
            ComPtr<IWICFormatConverter> raw;
            if (srcW && srcH && SUCCEEDED(fac->CreateFormatConverter(&raw)) && SUCCEEDED(raw->Initialize(fr.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
              const WICRect art = ArtRect(raw.Get(), srcW, srcH);
              const bool noFrame = (art.X == 0 && art.Y == 0 && art.Width == (INT)srcW && art.Height == (INT)srcH);
              if (noFrame && srcW <= 1280 && srcH <= 1280 && bytes.size() <= 1024 * 1024) {
                const char* mime = "image/jpeg";
                if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47) mime = "image/png";
                else if (bytes.size() >= 12 && memcmp(bytes.data(), "RIFF", 4) == 0 && memcmp(bytes.data() + 8, "WEBP", 4) == 0) mime = "image/webp";
                smtcUrl = std::string("data:") + mime + ";base64," + B64(bytes.data(), bytes.size());
              } else {
                const UINT cw = (UINT)art.Width, ch = (UINT)art.Height;
                UINT outW = cw, outH = ch;
                const UINT maxSide = std::max(cw, ch);
                if (maxSide > 960) {
                  outW = std::max(1u, (UINT)((uint64_t)cw * 960 / maxSide));
                  outH = std::max(1u, (UINT)((uint64_t)ch * 960 / maxSide));
                }
                ComPtr<IWICBitmapClipper> clip; fac->CreateBitmapClipper(&clip);
                ComPtr<IWICBitmapScaler> sc; fac->CreateBitmapScaler(&sc);
                ComPtr<IWICFormatConverter> cv; fac->CreateFormatConverter(&cv);
                ComPtr<IStream> out; ComPtr<IWICBitmapEncoder> enc; ComPtr<IWICBitmapFrameEncode> fe; ComPtr<IPropertyBag2> pb;
                if (SUCCEEDED(clip->Initialize(raw.Get(), &art)) &&
                    SUCCEEDED(sc->Initialize(clip.Get(), outW, outH, WICBitmapInterpolationModeFant)) &&
                    SUCCEEDED(cv->Initialize(sc.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
                    SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &out)) &&
                    SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) &&
                    SUCCEEDED(enc->Initialize(out.Get(), WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(enc->CreateNewFrame(&fe, &pb))) {
                  if (pb) { PROPBAG2 opt{}; opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality"); VARIANT val{}; val.vt = VT_R4; val.fltVal = 0.96f; pb->Write(1, &opt, &val); }
                  WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
                  if (SUCCEEDED(fe->Initialize(pb.Get())) && SUCCEEDED(fe->SetSize(outW, outH)) &&
                      SUCCEEDED(fe->SetPixelFormat(&pf)) && SUCCEEDED(fe->WriteSource(cv.Get(), nullptr)) &&
                      SUCCEEDED(fe->Commit()) && SUCCEEDED(enc->Commit())) {
                    STATSTG st{}; HGLOBAL hg = nullptr;
                    if (SUCCEEDED(out->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart && SUCCEEDED(GetHGlobalFromStream(out.Get(), &hg))) {
                      if (auto* d = (unsigned char*)GlobalLock(hg)) {
                        smtcUrl = "data:image/jpeg;base64," + B64(d, (size_t)st.cbSize.QuadPart);
                        GlobalUnlock(hg);
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }
    // Prefer exact SMTC cover whenever present and reasonably sized (>= 200px) so we never show a wrong video's cover.
    // Only fall back to YouTube search lookup when SMTC thumbnail is missing or genuinely tiny (< 200px).
    if (IsBrowserApp(app) && (smtcUrl.empty() || std::max(srcW, srcH) < 200)) {
      std::string hd = FetchYtHdCover(title, artist);
      if (!hd.empty()) return hd;
    }
    return smtcUrl;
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
    double holdSec = -1; ULONGLONG holdAt = 0; std::string holdKey;   // just after a seek the player still reports the old place for a moment
    std::set<std::string> playedApps;
    auto isOwnWall = [](GlobalSystemMediaTransportControlsSession const& sess) -> bool {
      if (!sess) return false;
      try {
        std::string a = winrt::to_string(sess.SourceAppUserModelId());
        for (auto& c : a) c = (char)tolower((unsigned char)c);
        if (a.find("msedgewebview2") == std::string::npos && a.find("auradesktop") == std::string::npos) return false;
        auto mp = sess.TryGetMediaPropertiesAsync().get();
        std::string t = winrt::to_string(mp.Title());
        return t == "Auradesktop Live Wallpaper" || t.rfind("Auradesktop Live Wallpaper", 0) == 0;
      } catch (...) { return false; }
    };
    while (!stopping) {
      try {
        auto s = mgr.GetCurrentSession();
        if (isOwnWall(s)) {
          s = nullptr;
          try {
            GlobalSystemMediaTransportControlsSession fallback{nullptr};
            for (auto cand : mgr.GetSessions()) {
              if (!cand || isOwnWall(cand)) continue;
              auto cs = cand.GetPlaybackInfo().PlaybackStatus();
              if (cs == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) { s = cand; break; }
              if (!fallback && cs == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused) fallback = cand;
            }
            if (!s) s = fallback;
          } catch (...) {}
        }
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
              const double sec = std::stod(c.substr(5));
              holdSec = sec; holdAt = GetTickCount64(); holdKey = artKey;
              const bool can = s.GetPlaybackInfo().Controls().IsPlaybackPositionEnabled();
              if (!can || !s.TryChangePlaybackPositionAsync((int64_t)(sec * 1e7)).get())
                if (winrt::to_string(s.SourceAppUserModelId()).find("AppleMusic") != std::string::npos) SeekAppleMusic(sec);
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
              artKey = key; prevArt = art; artTries = 0; prevAlbum = album;
              // the next track of the same album shows its cover at once (and is still re-read)
              art = trackSameAlbum ? prevArt : std::string(); artStale = trackSameAlbum && !art.empty();
            }
            // Same album (e.g. consecutive tracks in one LP) legitimately shares the cover bytes.
            // Different album / browser tabs: ignore identical previous cover so stale art never bleeds across tabs.
            if ((art.empty() || artStale) && (artTries < 40 || tick % 16 == 0)) { // some players publish the cover late: keep looking every few seconds
              artTries++;
              std::string g = CoverOf(p, title, artist, app);
              if (!g.empty()) {
                // identical to the previous cover: may be stale, but after a moment show it anyway and keep looking
                if (trackSameAlbum || g != prevArt) { art = g; artStale = false; }
                else if (artTries >= 8) { art = g; artStale = true; }
              }
            }
            int64_t upd = std::chrono::duration_cast<std::chrono::milliseconds>(tl.LastUpdatedTime().time_since_epoch()).count() - 11644473600000LL;
            double posF = std::chrono::duration<double>(tl.Position()).count();
            if (holdSec >= 0) {
              const double since = (GetTickCount64() - holdAt) / 1000.0, want = holdSec + (isPlaying ? since : 0);
              const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
              const double told = posF + (isPlaying && upd > 1000000000000LL ? (nowMs - upd) / 1000.0 : 0);
              if (since > 4 || holdKey != artKey || (since > .3 && std::abs(told - want) < 3)) holdSec = -1;
              else { posF = want; posSec = (int64_t)std::llround(want); upd = nowMs; }
            }
            o = {{"none", false}, {"title", title}, {"artist", artist}, {"album", album},
                 {"playing", isPlaying},
                 {"pos", posSec},
                 {"posf", posF},
                 {"dur", durSec},
                 {"upd", upd}, {"app", app}, {"art", art}};
          }
        } else { playedApps.clear(); artKey.clear(); art.clear(); prevArt.clear(); prevAlbum.clear(); trackSameAlbum = false; artStale = false; artTries = 0; o = {{"none", true}}; }
        std::string js = o.dump(); tick++;
        if (js != last || tick % 4 == 0) { last = js; emit(o); }  // on change, and the position about once a second
      } catch (...) { emit({{"none", true}}); }
      {
        std::unique_lock<std::mutex> lk(mu);
        // look again quickly while a new track still has no cover
        cv.wait_for(lk, std::chrono::milliseconds(!artKey.empty() && art.empty() && artTries < 40 ? 80 : 250), [this] { return stopping.load() || !cmds.empty(); });
      }
    }
  }
};
}
// never destroyed: its worker thread is still running at exit, and destroying a running std::thread aborts the program
IMediaBackend& RealMedia() { static Media* m = new Media; return *m; }
}
