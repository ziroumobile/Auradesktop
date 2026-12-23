// Settings window (control panel) of the native Auradesktop port.
#pragma once
#include <functional>
#include "core/api.h"
namespace dgn {
void RegisterSettings(App& app);   // config UI channels (cfg:*, displays, admin:*, autostart:*, settings:open) + the window

// ---- integration points
void OpenSettings();                     // tray / second start / "settings:open": create or raise the window
void CloseSettings();                    // destroys the window (memory) without asking
bool SettingsOpen();
// The settings window's HWND while it is visible and not minimised, else nullptr. Platform::zWindows(keepHwnd) must keep exactly this
// one own window in its list (port of settingsHwnd() in main.js): so a maximised settings window is a "main" window that tucks the bar.
HWND SettingsHwnd();
struct SettingsHooks {
  std::function<void()> onMaximise;                         // called on maximise (step 3 may re-run its fullscreen/tuck check at once)
  std::function<bool(const Display&)> barTuckedOn;          // is the menu bar tucked on this display (default: plat.maximisedFrontOn(display.id))
  int menubarHeightDip = 28;                                // MB_H
  int guardDelayMs = 450;                                   // time the bar gets to tuck before the guard acts
};
SettingsHooks& GetSettingsHooks();
// Called by step 4 when the wallpaper file / live frame changed: the settings page repaints its glass layer.
void NotifyWallpaperChanged();

// ---- pure decision of settingsGuard, exposed for tests
struct GuardIn { Rect win, displayBounds, workArea; bool maximised, showMenubar, barTucked; int barPx; };
struct GuardOut { bool act; Rect bounds; };
GuardOut GuardDecide(const GuardIn& in);
bool RunSettingsGuard();                                    // the real thing on the live window; true when it moved the window
struct IGuardWindow { virtual ~IGuardWindow() = default; virtual bool zoomed() = 0; virtual Rect frame() = 0; virtual Display display() = 0; virtual void restoreAndPlace(Rect r) = 0; };
bool RunGuardOn(IGuardWindow& w);                          // same logic against any window (tests use a fake)
// test access
class PageHost; PageHost* SettingsHost();
}
