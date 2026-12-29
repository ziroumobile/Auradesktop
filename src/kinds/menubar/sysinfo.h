// Windows queries and actions the menu bar needs that are not in the contract's Platform (ports of winutil.js / main.js pieces).
#pragma once
#include "env.h"

namespace dgn::s3 {
struct FgInfo { std::wstring exe, title; };
struct ImeState { int lang = 0; bool native = false; };
struct ISys {
  virtual ~ISys() = default;
  virtual std::optional<FgInfo> foreground() = 0;               // window in front, ours excluded
  virtual std::optional<ImeState> inputMethod() = 0;
  virtual void toggleImeMode() = 0;
  virtual Json imeList() { return Json::array(); }
  virtual void imeSelect(const std::string& hklHex, int wantNative) {}
  virtual std::string userName() { return {}; }
  virtual void openOsk() {}
  virtual void pressWinCombo(int vk) = 0;
  virtual void pressWinKey() = 0;
  virtual void openUrl(const std::wstring& url) = 0;            // ms-settings:...
  virtual Json netInfo() = 0;                                   // {ssid, signal}
  // {act:"list"} -> {err, list:[{ssid, signal, secure, saved, connected}]}; {act:"connect", ssid} -> {ok, needKey}
  virtual Json wifi(const Json&) { return Json{{"err", "none"}, {"list", Json::array()}}; }
  virtual Json bluetooth(const Json&) { return Json{{"hasBt", false}, {"radioOn", false}, {"list", Json::array()}}; }
  virtual Json startupList() = 0;                               // [{name, exe, on, running, scope, valName}]
  virtual void startupOpen(const std::wstring& exe) = 0;
  virtual bool startupAction(const Json& req) = 0;
  virtual Json brightGet() = 0;                                 // 0..100 or null (desktops report nothing)
  virtual void brightSet(int v) = 0;
  virtual int pushBelow(Rect disp, int line) = 0;               // safe area below the bar: move title-bar windows down to `line`
  virtual std::wstring resolveTarget(const std::wstring& path) = 0;  // .lnk -> target exe (lower case), else the path
  virtual void openMedia(const std::string& title, const std::string& app) = 0;  // bring up the program that plays it
  virtual void launchPackaged(const std::wstring& aumid) = 0;
};
ISys& RealSys();
}
