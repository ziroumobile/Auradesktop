// The desktop picture as Windows paints it (port of src/wallpaper.js + the wall:* parts of src/main.js + liveWallpaper in winutil.js).
// Used by the widgets (480 px picture) and, through this API, by the settings window (step 5).
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "fit.h"

namespace dgn {
struct WallMonitor { bool hasRect = false; long l = 0, t = 0, r = 0, b = 0; std::wstring file; };
struct WallInfo {
  std::string via = "none", pos = "fill";   // via: com | spi+registry | none
  uint8_t bg[3] = {0, 0, 0};
  std::vector<WallMonitor> monitors;
};
struct LiveInfo { std::wstring exe; std::string kind; };   // kind: wallpaper-engine | generic
struct DisplayGeom { int64_t id = 0; int index = 0; long l = 0, t = 0, r = 0, b = 0; };   // physical px, index = order in the display list

class WallpaperService {
 public:
  static WallpaperService& Instance();

  // ---- what Windows says
  WallInfo Info();                                             // COM first, then SPI + registry; cached 2.5 s
  void InvalidateInfo();

  // ---- pictures
  // A data: URL (JPEG) of the wallpaper of one display, as Windows paints it (per-monitor file, fit mode, background colour).
  // widthPx > 0: that width (the widgets use 480, q85); widthPx <= 0: display-sized, <= 3840 px, q88 (settings). With Wallpaper Engine running its own
  // preview picture stands in; forSettings = true prefers the desktop capture taken by SettingsCapture while a live wallpaper is active.
  std::string GetPictureDataUrl(int64_t displayId, int widthPx, bool forSettings = false);

  // ---- live wallpaper (Wallpaper Engine first, then any visible non-explorer window inside Progman/WorkerW)
  std::optional<LiveInfo> Live();
  bool LiveWallpaperActive() { return Live().has_value(); }

  // ---- change notification: the 30 s watch (Poll) and WM_SETTINGCHANGE / SPI_SETDESKWALLPAPER raise it; the very first Poll only primes the signature
  int OnChanged(std::function<void()> cb);
  bool Poll();                                                 // true when the signature changed since the last call (and fires OnChanged)
  void StartMessageWatch();                                    // hidden top-level window that receives the WM_SETTINGCHANGE broadcast (main-thread message loop needed)
  std::string Signature();

  // ---- the control panel's one physical-size capture of the desktop (live wallpaper only; only `settingsHwnd` is excluded from the capture)
  struct CaptureReq { int64_t displayId = 0; HWND settingsHwnd = nullptr; std::function<void(HWND, bool)> exclude; bool alreadyExcluded = false; std::string why; };
  // The decision: capture on open, and on refocus only when >= 60 s since the last capture. `glassTheme` false -> never.
  bool ShouldCapture(bool glassTheme, const std::string& why, int64_t nowMs);
  bool SettingsCapture(const CaptureReq& req, int64_t nowMs);  // true when a picture was stored
  bool HasSettingsShot(int64_t displayId) const { return shots_.count(displayId) > 0; }
  void ClearSettingsShots() { shots_.clear(); lastShotMs_ = 0; }

  // ---- injection points (self-tests, and the App wiring)
  void SetDisplayLookup(std::function<bool(int64_t, DisplayGeom&)> f) { lookup_ = std::move(f); }
  void SetInfoOverride(std::function<WallInfo()> f) { infoOv_ = std::move(f); InvalidateInfo(); }
  void SetLiveProbe(std::function<std::optional<LiveInfo>()> f) { liveOv_ = std::move(f); }
  void SetWallpaperEngineOverride(std::function<std::map<int, std::wstring>()> f) { weOv_ = std::move(f); }

  // ---- image helpers (WIC), exposed for the tests
  static bool DecodeFile(const std::wstring& path, wall::Bitmap& out);
  static std::string EncodeJpeg(const wall::Bitmap& bm, int quality);
  static bool EncodePngFile(const std::wstring& path, const wall::Bitmap& bm);
  static std::string Base64(const std::string& bytes);
  static std::string DataUrlOfFile(const std::wstring& path);  // raw file as data: URL (Wallpaper Engine preview)

 private:
  WallpaperService() = default;
  std::map<int, std::wstring> WeWalls();
  std::string WallStatic(const DisplayGeom& d, int widthPx);
  WallInfo ViaCom(); WallInfo ViaRegistry();
  bool DisplayOf(int64_t id, DisplayGeom& d);

  std::function<bool(int64_t, DisplayGeom&)> lookup_;
  std::function<WallInfo()> infoOv_;
  std::function<std::optional<LiveInfo>()> liveOv_;
  std::function<std::map<int, std::wstring>()> weOv_;
  std::vector<std::function<void()>> cbs_;
  std::map<int64_t, std::string> shots_;
  std::map<std::string, std::string> cache_;
  std::string lastSig_; bool primed_ = false;
  int64_t lastShotMs_ = 0, infoAt_ = 0; bool haveInfo_ = false; WallInfo info_;
  HWND msgWnd_ = nullptr;
  struct WeCache { int64_t t = 0; std::wstring exe; long long mt = 0; std::map<int, std::wstring> v; bool have = false; } we_;
  friend LRESULT CALLBACK WatchProc(HWND, UINT, WPARAM, LPARAM);
};
std::wstring WallpaperEngineExe();                             // wallpaper32/64.exe owning a WPE* window, or empty
std::wstring ExePathOfPid(DWORD pid);
}  // namespace dgn
