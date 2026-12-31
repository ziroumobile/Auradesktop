// Registration of window kinds: each step adds   DGN_REGISTER(Dock, RegisterDock)   in one of its own .cpp files.
// main.cpp calls every registered function (in registration-name order) once the core is ready; it needs no edits per step.
#pragma once
#include <string>
#include <vector>
#include "api.h"

namespace dgn {
using RegisterFn = void (*)(App&);
struct RegEntry { const char* name; RegisterFn fn; };
std::vector<RegEntry>& Registry();
struct Registrar { Registrar(const char* name, RegisterFn fn) { Registry().push_back({name, fn}); } };
}  // namespace dgn
#define DGN_REGISTER(name, fn) static ::dgn::Registrar dgn_registrar_##name(#name, fn);

// ---- additions (docs/contract-changes.md): late-bound hooks the steps fill in from their Register* function.
namespace dgn {
struct Hooks {
  std::function<void()> openSettings;                    // step 5: tray left click, second instance, "settings:open"
  std::function<void()> openLaunchpad;                   // step 5
  std::function<void()> quit;                            // default: the core's quit
  std::function<bool()> prepareHandover;                 // update: give the taskbar back synchronously BEFORE the new build is started (true = taskbar visible)
  std::function<bool()> autostartGet;                    // step 6 (default: HKCU Run key "Auradesktop")
  std::function<void(bool)> autostartSet;
  std::function<void(const std::string& mode, const std::string& color, int alpha)> applyTaskbarMode;   // step 6 / later
  std::function<void(bool force)> pollRunning;           // step 2: dockRunning toggled
  std::function<void()> syncTaskbarPins;                 // step 2: dockFromTaskbar toggled
  std::function<void(const char* why)> refreshWidgetsMode;   // step 4: uiTheme / showWidgets changed
  std::function<void()> syncWidgetBackers;               // step 4
  std::function<bool()> launchpadVisible;                // step 5: checkFullscreen ignores our own fullscreen overlay
  std::function<HWND()> settingsHwnd;                    // step 5: a maximised settings window may tuck the menu bar
  std::function<bool()> liveWallpaperActive;             // built-in Web/Video live wallpaper running behind desktop icons
  std::function<std::wstring()> livePhotoPath;          // the live wallpaper's file when it is a still picture, else empty
  std::function<void()> shutdownLiveWallpaper;           // clean teardown on app exit
  std::function<bool()> startPanelVisible;               // start panel open: keep Dock visible over fullscreen apps
};
Hooks& GetHooks();
}  // namespace dgn
