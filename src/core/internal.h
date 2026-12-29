// Declarations shared by the core and platform implementation files (not part of the contract).
#pragma once
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "api.h"
#include <objbase.h>
#include <shellapi.h>
#include <dwmapi.h>

namespace dgn {
// ---- text
std::wstring W(const std::string& s);
std::string U8(const std::wstring& s);

// ---- log (internal names)
namespace log {
void Init(const std::string& utf8Path);
const std::string& Path();
void Capture(std::vector<std::string>* sink, bool quietLag);   // self-test: collect lines in memory, silence the slow-tick log
bool LagAllowed();
}
// Anything slow on the UI thread stalls the click-through poll, so a tick over 12 ms is written to the log (at most 300 lines).
class Timed { public: explicit Timed(const char* n); ~Timed(); private: const char* n_; long long t0_; };

// ---- wire protocol  ("channel \n id \n json-array" page -> shell; {"t":"r"|"e",...} shell -> page)
std::string MakeReply(int id, const Json& v);
std::string MakeEvent(const std::string& ch, const std::vector<Json>& args);

// ---- shared services (set up once by main / selftest)
struct PlatformBackend;
struct Services {
  Config* cfg = nullptr; Platform* plat = nullptr; Bridge* bridge = nullptr; WindowManager* wm = nullptr; Glass* glass = nullptr;
  std::wstring uiDir, dataDir;
  POINT shift{0, 0};            // self-test: every real HWND is moved by this much (logical coordinates stay the same)
  bool selftest = false;
  std::string utf8Exe;
};
Services& S();

// ---- pure decision logic (testable with fake input)
struct RawWin {
  HWND h = nullptr; bool visible = true, iconic = false; uint32_t exStyle = 0, style = 0; bool layeredAlphaZero = false, cloaked = false;
  uint32_t pid = 0; bool owned = false; std::wstring cls, exe; Rect rc; bool max = false; HMONITOR mon = nullptr; Rect monRect;
};
std::vector<Platform::ZWin> FilterZ(const std::vector<RawWin>& raw, uint32_t selfPid, HWND keepHwnd);
bool IsShotToolExe(const std::wstring& exe);

struct FullscreenInput {
  bool busy = false;                 // shell says fullscreen app
  bool fgMaximized = false;
  bool fgFrameless = false;           // no title bar and no sizing frame: a game window that reports 'maximised' is still fullscreen
  std::optional<Rect> fgRect;
  bool haveFg = false; std::wstring fgExe;     // foreground program (not ours)
  std::vector<Display> displays;
};
// the display (id) that has a fullscreen app, if any (same rules as checkFullscreen in main.js)
std::optional<int64_t> DecideFullscreen(const FullscreenInput& in);
const Display* NearestDisplay(const std::vector<Display>& d, int x, int y);

// ---- crash recovery policy (same as onRendererGone in main.js)
struct CrashPolicy {
  enum Action { Ignore, Rebuild, GiveUp };
  std::vector<long long> times; bool rebuilding = false, gaveUp = false, quitting = false;
  Action onFailure(long long nowMs);
};

// ---- platform backend: raw access to the desktop. Real = Win32; the self-test swaps in a fake.
struct FgSnapshot { bool have = false; HWND h = nullptr; uint32_t pid = 0; std::wstring exe, title, cls; Rect rc; bool maximized = false; bool frameless = false; };
struct PlatformBackend {
  virtual ~PlatformBackend() = default;
  virtual std::vector<RawWin> rawWindows() = 0;
  virtual FgSnapshot foreground() = 0;
  virtual bool fullscreenBusy() = 0;
  virtual HMONITOR monitorAt(int x, int y) = 0;
  virtual POINT cursor() = 0;
  virtual bool leftDown() = 0;
  virtual int taskbarState() = 0;
  virtual bool taskbarVisible() = 0;
  virtual int hideTaskbar(int prev, bool havePrev) = 0;
  virtual void restoreTaskbar(int prev, bool havePrev) = 0;
  virtual void reserveTop(HWND, Rect rc, int heightPx) = 0;
  virtual void releaseBar(HWND) = 0;
  virtual void sendToBottom(HWND) = 0;
  virtual void followDesktop(HWND) {}
  virtual void excludeFromCapture(HWND, bool) = 0;
  virtual uint32_t captureAffinity(HWND) = 0;
  virtual void keepThroughPeek(HWND) = 0;
  virtual int pushBelow(uint32_t selfPid, Rect disp, int line) = 0;
  virtual long long nowMs() = 0;
};
std::unique_ptr<PlatformBackend> MakeWin32Backend();
std::vector<Display> EnumerateDisplays();                       // real monitors

struct Platform::Impl {
  std::unique_ptr<PlatformBackend> be;
  uint32_t selfPid = 0;
  long long zAt = -1000; HWND zKeep = nullptr; std::vector<ZWin> zCache; bool zValid = false;
  HWND lastFg = nullptr;
  struct Hy { bool m = false; int n = 0; };
  std::map<int64_t, Hy> hy;
  std::function<HWND()> settingsHwnd;                           // the settings window counts for the maximised check
  std::function<std::vector<Display>()> displays;
  std::map<int64_t, bool> barMaxLog;
};

// ---- WebView2 host
struct EnvHost;
void CreateEnvironment(const std::wstring& userDataDir, std::function<void(bool ok)> done);
bool EnvReady();
void ShutdownEnvironment();
// Page shim (window.dg)
const char* ShimJs();

// ---- window internals (platform/window.cpp)
Window* NewWindow(const std::string& kind, int64_t displayId, Rect px, const std::string& page, const WindowOpts& o, double scale);
void DestroyWindowObj(Window* w);
void WindowPost(Window& w, const std::string& json);          // PostWebMessageAsJson
std::weak_ptr<void> WindowLife(Window& w);
void BridgeReceive(Window& from, const std::string& raw);       // one raw page message -> handler
bool BridgeCall(Bridge& b, const std::string& ch, const Json& args, Reply reply);  // cross-host fallback (Settings/Launchpad -> Bridge)
void RegisterWindowClasses();
void SetWindowProcessFailedHandler(std::function<void(Window&, int kind)> f);
HWND MsgHwnd();

// ---- tray (platform/tray.cpp)
struct TrayItem {
  enum Type { Item, Sep, Check, Radio, Sub } type = Item;
  std::string id, label; bool checked = false; std::vector<TrayItem> sub;
};
}  // namespace dgn
