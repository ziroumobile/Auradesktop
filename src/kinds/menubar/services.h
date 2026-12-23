// Menu bar / island data and handlers: foreground app, tray area data, volume, sessions, output devices, brightness, network, startup list,
// IME, privacy dot, media session, loudness level, safe area. Shared by the menu bar and the island (one instance per process).
#pragma once
#include "env.h"
#include "sysinfo.h"
#include "sysaudio.h"
#include "media.h"
#include "privacy.h"
#include <map>

namespace dgn::s3 {
struct Hooks {
  std::function<void(HWND owner)> showBarMenu;   // native popup of the bar's logo menu
  std::function<void(const std::string& act)> barMenuDo;  // themed HTML bar menu actions
  std::function<void()> openLaunchpad, openSettings, quit;
  std::function<bool()> barVisible = [] { return true; };       // any menu bar window shown
  std::function<bool()> barTucked = [] { return false; };       // the main bar is tucked (safe area stands down)
  std::function<void(IWin&)> pageAsked;                        // a bar page called fg:get (it just loaded): resend its tuck state
};

class Services {
 public:
  Services(IEnv& env, IBus& bus, ISys& sys, IAudio& audio, IMediaBackend& media, PrivacyDetector& priv, Hooks hooks);
  ~Services();
  void start();
  void setIslandVisible(bool on);            // runs the level meter only while the island is on screen
  // polls (public for the self-test)
  void pollForeground(); void pollIme(); void pollVolume(); void pollSessions(); void pollPrivacy(); void pollMedia(); void pollLevel(); void pollSafeArea(); void fastTick();
  Json fgInfo();
  Json privacy() const { return privacy_; }
  Json lastMedia() const { return lastMedia_; }
  Json privApps();
  Hooks& hooks() { return hooks_; }
 private:
  void handlers();
  IEnv& env_; IBus& bus_; ISys& sys_; IAudio& audio_; IMediaBackend& media_; PrivacyDetector& priv_; Hooks hooks_;
  std::string lastFg_, lastIme_; Json lastMedia_ = Json{{"none", true}}, privacy_ = Json{{"mic", false}, {"cam", false}, {"scr", false}};
  Json sysVol_ = Json{{"v", 0.5}, {"m", false}}, sessions_ = Json::array();
  PrivSnapshot privApps_;
  double lastPeak_ = -1; int levelTimer_ = 0; bool islandOn_ = false;
  int fastN_ = 0, imeDue_ = -1, brightDue_ = -1, brightVal_ = 0;
  std::vector<int> timers_;
};
}
