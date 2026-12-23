// Launchpad: full-screen acrylic window with the app grid. Created on first open, destroyed 20 s after it closes.
#pragma once
#include <functional>
#include "core/api.h"
namespace dgn {
void RegisterLaunchpad(App& app);   // channels: launchpad (send), launchpad:done (send), apps (invoke)
void OpenLaunchpad();               // Win key / dock button / tray: open on the display under the cursor (toggles when already open)
void CloseLaunchpad();              // asks the page to play its hide animation, which ends in launchpad:done
bool LaunchpadVisible();
bool LaunchpadExists();
struct LaunchpadTimings {
  int dieMs = 20000;                // destroy after it was hidden for this long
  int watchdogMs = 1000;            // safety net period
  int noFocusMs = 1500;             // visible without focus for longer than this since open -> hidden by the watchdog
  int blurGraceMs = 700;            // focus churn right after opening must not close it
  std::function<bool(HWND)> isFocused;  // tests fake it; default GetForegroundWindow() == hwnd
};
LaunchpadTimings& GetLaunchpadTimings();
class PageHost; PageHost* LaunchpadHost();
}
