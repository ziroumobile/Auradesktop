// The shared contract of the native Auradesktop port. Declarations here are FROZEN: steps 2-6 code against them.
// (Additions at the end of a class are allowed and listed in docs/contract-changes.md; nothing is changed or removed.)
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace dgn {
using Json = nlohmann::json;
struct Rect { int x = 0, y = 0, w = 0, h = 0; };      // physical pixels unless stated
struct Display { int64_t id = 0; Rect bounds, workArea; double scale = 1.0; bool primary = false; HMONITOR mon = nullptr; };

class Config {                                         // same keys / defaults as DEFAULTS in D:\deskglass\src\main.js
 public:
  Json get(const std::string& key) const;
  void set(const std::string& key, const Json& v);     // saves atomically, fires onChange
  int onChange(std::function<void(const std::string&, const Json&)>);
  // ---- additions
  Json all() const;
  bool getBool(const std::string& key, bool def = false) const;
  int getInt(const std::string& key, int def = 0) const;
  std::string getStr(const std::string& key, const std::string& def = "") const;
  void setQuiet(const std::string& key, const Json& v);   // persists without notifying
  void removeListener(int id);
  std::string path() const;
  struct Impl; Config(); ~Config(); std::unique_ptr<Impl> p;
};

// How a window is made. Overlays (dock, menubar, island, widgets) use the defaults; settings / launchpad set `normal`.
struct WindowOpts {
  bool normal = false;        // a normal window with a windowed WebView2 controller: keyboard and IME work natively
  bool focusable = false;     // overlay only: may take the keyboard focus when clicked (text input in an overlay)
  bool topmost = true;        // HWND_TOPMOST ("screen-saver" level)
  bool clickThrough = true;   // overlay only: starts click-through, setHitRects decides where the mouse lands
  bool taskbarEntry = false;  // show in the Windows taskbar / Alt+Tab
  std::wstring title;         // window title (normal windows)
  int minW = 0, minH = 0;     // normal windows: minimum size in dip
};
enum class WinLevel { Topmost, Bottom, Normal };

class Window {                                         // one overlay / normal window hosting one WebView2
 public:
  const std::string& kind() const;                     // "dock","menubar","island","widgets","settings","launchpad", ...
  int64_t displayId() const;                           // 0 if not per-display
  HWND hwnd() const;
  void setBoundsPx(Rect r);                            // physical px
  Rect boundsPx() const;
  void show(bool noActivate = true); void hide();
  void setIgnoreMouse(bool);                           // click-through toggle (layered + transparent)
  void setHitRects(const std::vector<Rect>& pageRectsDip);   // x,y,w,h in css px; step 1 runs the 20 ms / 120 ms poll
  void send(const std::string& channel, const Json& payload);// push an event to the page: window.dg.<on...>; payload is the single callback argument
  void eval(const std::wstring& js);
  bool alive() const;
  // ---- additions
  void sendArgs(const std::string& channel, const std::vector<Json>& args);   // an event with several callback arguments
  bool visible() const;                                // the OS window is shown
  bool ready() const;                                  // the page has finished loading
  double scale() const;                                // rasterisation scale (display dpi / 96)
  bool ignoreMouse() const;
  const std::vector<Rect>& hitRects() const;
  void setLevel(WinLevel l);
  void setTitle(const std::wstring& t);
  void focus();
  void close();                                        // destroys the window (same as WindowManager::destroy)
  void setDisplayId(int64_t id);
  void setOnReady(std::function<void()> f);            // page loaded
  void setOnFocus(std::function<void(bool)> f);        // window gained / lost the keyboard focus
  void setOnClosed(std::function<void()> f);           // user closed a normal window (WM_CLOSE); default: hides it
  void setOnHidden(std::function<void()> f);
  struct Flags { bool pv = false; int peek = -1; bool tall = false; int tallH = 0; bool max = false, peekd = false; int dwell = 0; int contentH = 0; } flags;   // the `w._pv`, `w._tall` ... loose flags of main.js
  void setUserData(void* p);
  void* userData() const;
  void capturePng(const std::wstring& path, std::function<void(bool)> done);   // CapturePreview
  struct Impl; explicit Window(std::unique_ptr<Impl> i); ~Window(); std::unique_ptr<Impl> p;
};

using Reply = std::function<void(const Json& result)>;
using Handler = std::function<void(Window& from, const Json& args, Reply reply)>;   // args: the JSON array of call arguments

class Bridge {                                         // maps preload.js channels to handlers (table-driven)
 public:
  void on(const std::string& channel, Handler h);      // invoke-style (promise) channel
  void onSend(const std::string& channel, std::function<void(Window&, const Json&)> h);  // fire-and-forget
  void broadcast(const std::string& kind, const std::string& channel, const Json& payload);   // all windows of a kind
  void broadcastAll(const std::string& channel, const Json& payload);
  // ---- additions
  void stub(const std::string& channel, const Json& defaultReply);   // placeholder answer until a real handler is registered
  bool has(const std::string& channel) const;
  void broadcastArgs(const std::string& channel, const std::vector<Json>& args);
  struct Impl; Bridge(); ~Bridge(); std::unique_ptr<Impl> p;
};

class WindowManager {
 public:
  Window* create(const std::string& kind, int64_t displayId, Rect boundsPx, const std::string& page);
  void destroy(Window*);
  std::vector<Window*> all(const std::string& kind);
  Window* get(const std::string& kind, int64_t displayId = 0);
  std::vector<Display> displays() const;
  Display primaryDisplay() const;
  Display targetDisplay() const;                            // the configured display (cfg 'display')
  int onDisplaysChanged(std::function<void()>);
  int onTick(int ms, std::function<void()>);                // main-thread timers
  // ---- additions
  Window* create(const std::string& kind, int64_t displayId, Rect boundsPx, const std::string& page, const WindowOpts& opts);
  std::vector<Window*> allWindows();
  void cancelTick(int id);
  int after(int ms, std::function<void()> fn);              // one-shot
  struct Impl; WindowManager(); ~WindowManager(); std::unique_ptr<Impl> p;
};

class Platform {                                       // port of winutil.js
 public:
  struct ZWin { HWND h; Rect r; bool max, main; HMONITOR mon; std::wstring cls, exe; };
  std::vector<ZWin> zWindows();                              // front to back, 150 ms cache
  bool fullscreenOn(int64_t displayId);                      // checkFullscreen rules
  bool maximisedNowOn(int64_t displayId);                    // the same question without the two-check delay
  bool maximisedFrontOn(int64_t displayId);                  // per-monitor max decision incl. hysteresis helper
  std::wstring foregroundExe();
  void sendToBottom(HWND); void followDesktop(HWND); void reserveTop(HWND, Rect, int heightPx); void releaseBar(HWND);
  void excludeFromCapture(HWND, bool);
  // ---- additions (the rest of winutil.js)
  struct Fg { std::wstring exe, title; };
  bool foregroundInfo(Fg& out);                              // false when the front window is ours / none
  bool foregroundMaximized();
  bool fullscreenBusy();
  void noteForeground();
  HMONITOR monitorAt(int x, int y);
  POINT cursorPos();
  bool leftDown();
  int taskbarState(); bool taskbarVisible(); int hideTaskbar(int prev, bool havePrev); void restoreTaskbar(int prev, bool havePrev);
  uint32_t captureAffinity(HWND);
  void keepThroughPeek(HWND);
  int pushBelow(Rect displayPx, int linePx);                 // safe area under the menu bar
  void pressWinKey(); void pressWinCombo(WORD vk);
  struct Impl; Platform(); ~Platform(); std::unique_ptr<Impl> p;
};

class Glass {                            // native live blur (HostBackdropBrush + rounded geometry clip)
 public:
  int  create(const std::string& kind);                      // returns backer id
  void place(int id, Rect px, double radiusPx, HWND under);  // directly under `under`
  void show(int id, bool); void destroy(int id);
  // ---- additions
  void below(int id, HWND under);                            // z-order: directly under `under`
  void setCapture(int id, bool excluded);
  HWND hwnd(int id) const;
  struct Impl; Glass(); ~Glass(); std::unique_ptr<Impl> p;
};

struct Log {
  static void d(const char* fmt, ...);                       // writes Auradesktop-lag.log
  static void d(const std::string& msg);
};

struct App { Config& cfg; Platform& plat; Bridge& bridge; WindowManager& wm; Glass& glass; };
}  // namespace dgn
