// Step 3 seams. The menu bar / island logic talks to the desktop only through these small interfaces; register.cpp adapts the contract
// classes (Window, Bridge, Platform, Glass ...) to them, selftest_step3 implements them with fakes.
#pragma once
#include "../../core/api.h"
#include <memory>
#include <optional>
#include <cmath>

namespace dgn::s3 {
constexpr int MB_H = 28;    // drawn height of the bar (dip)
constexpr int MB_WIN = 40;  // smallest window height (dip): Windows will not make an overlay window shorter

struct IWin {
  virtual ~IWin() = default;
  virtual int64_t displayId() const = 0;
  virtual HWND hwnd() const = 0;
  virtual void setBoundsPx(Rect r) = 0;
  virtual Rect boundsPx() const = 0;
  virtual void show() = 0;
  virtual void hide() = 0;
  virtual bool shown() const = 0;
  virtual void send(const std::string& ch, const Json& payload) = 0;
  virtual std::vector<Rect> hitRectsDip() const = 0;  // rects the page reported (x,y,w,h in css px); empty when unknown
  virtual bool alive() const = 0;
};

struct IGlass {
  virtual ~IGlass() = default;
  virtual int create(const std::string& kind) = 0;
  virtual void place(int id, Rect px, double radiusPx, HWND under) = 0;
  virtual void show(int id, bool on) = 0;
  virtual void destroy(int id) = 0;
};

struct SettingsWin {  // the control panel counts as a main window for the tuck decision
  bool present = false, visible = false, max = false;
  HWND h = nullptr; HMONITOR mon = nullptr;
  std::function<bool(HWND)> above;  // is the settings window above `other` in the z-order
};

struct IEnv {
  virtual ~IEnv() = default;
  virtual std::vector<Display> displays() = 0;
  virtual Display target() = 0;
  virtual std::shared_ptr<IWin> createWindow(const std::string& kind, int64_t displayId, Rect px, const std::string& page) = 0;
  virtual void destroyWindow(const std::shared_ptr<IWin>& w) = 0;
  virtual std::vector<Platform::ZWin> zWindows() = 0;
  virtual SettingsWin settings() = 0;
  virtual bool fullscreenOn(int64_t displayId) = 0;
  virtual void reserveTop(HWND h, Rect rc, int heightPx) = 0;
  virtual void releaseBar(HWND h) = 0;
  virtual POINT cursor() = 0;  // physical px
  virtual bool leftDown() = 0;
  virtual Json cfg(const std::string& key) = 0;
  virtual int every(int ms, std::function<void()> fn) = 0;
  virtual void cancel(int id) = 0;
  virtual IGlass& glass() = 0;
  virtual void log(const std::string& s) = 0;
};

struct IBus {
  using Fn = std::function<void(IWin&, const Json& args, Reply reply)>;
  using SendFn = std::function<void(IWin&, const Json& args)>;
  virtual ~IBus() = default;
  virtual void on(const std::string& ch, Fn fn) = 0;
  virtual void onSend(const std::string& ch, SendFn fn) = 0;
  virtual void broadcast(const std::string& kind, const std::string& ch, const Json& payload) = 0;
  virtual void broadcastAll(const std::string& ch, const Json& payload) = 0;
};

inline int PxOf(double dip, double scale) { return (int)std::lround(dip * scale); }
}  // namespace dgn::s3
