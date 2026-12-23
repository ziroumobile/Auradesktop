// STEP 2: the Dock. Entry point + the hooks other steps plug into.
#pragma once
#include "../../core/api.h"
namespace dgn {
void RegisterDock(App& app);   // registered through DGN_REGISTER(dock, RegisterDock) in dock.cpp
namespace dock {
// Calls into other steps (set by them, or by the integration code). Unset hooks do nothing.
struct Hooks {
  std::function<void(bool open)> launchpad;   // open/close the launchpad (step 5); the dock context menu 'lp' entry and 'launchpad' menu use it
  std::function<void()> openSettings;          // open the settings window (step 5)
};
Hooks& hooks();
// Live running-window table for other kinds (e.g. menubar 'media:open' looks windows up by title). Valid after RegisterDock.
std::vector<std::pair<int64_t, std::string>> WindowTitles();   // (hwnd, title) of every window the dock knows
}
}
