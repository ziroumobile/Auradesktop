// Things the settings window and the launchpad need from the other steps, behind std::function so tests can fake them and the
// integrator can rewire them. deps.cpp fills the defaults from step 2 (kinds/dock/apps.h), step 4 (wallpaper/wallpaper.h), step 6 (autostart/autostart.h).
#pragma once
#include <functional>
#include "core/api.h"
namespace dgn {
struct Deps {
  std::function<std::string(int64_t displayId, int widthPx)> wallpaperUrl;   // data URL of the wallpaper file as painted on the display
  std::function<bool()> liveWallpaper;                                       // Wallpaper Engine / video wallpaper running
  std::function<bool(bool)> setAutostart; std::function<bool()> getAutostart;
  std::function<bool(bool)> setRunAsAdmin; std::function<bool()> getRunAsAdmin;
  std::function<Json()> listApps;                                            // [{name,target,icon}]
  std::function<bool()> isElevated;
  std::function<POINT()> cursor;                                             // physical px; tests fake it, never move the real cursor
  std::function<void(const std::string& target)> launch;                     // start an app / shortcut
  std::function<bool(const std::string&)> hasDisplay;                        // unused hook for tests
};
Deps& GetDeps();
}
