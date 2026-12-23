// The application shell shared by main.cpp and the self-test: one object holding every service, plus the start-up / shut-down
// sequence. Nothing here is part of the contract (steps 2-6 only see App& through RegisterXxx).
#pragma once
#include "core/shell.h"

namespace dgn {
struct CoreOpts {
  std::wstring dataDir, uiDir;          // empty: DGN_DATA_DIR / %APPDATA%\Auradesktop, DGN_UI_DIR / <exe dir>\ui
  bool selftest = false;                // no real taskbar / appbar changes, no watchdog, no session notifications
  POINT shift{0, 0};                    // every real HWND is moved by this much (self-test: off screen)
  bool importElectron = false;          // opt-in only: copy the Electron app's config.json when there is no config of our own
};
struct Core {
  Config cfg; Platform plat; Bridge bridge; WindowManager wm; Glass glass;
  App app{cfg, plat, bridge, wm, glass};
  std::unique_ptr<Shell> shell;
  CoreOpts opts;
};

void CompInit();
std::wstring ResolveDataDir();
// Copies the pre-rename data folder (%APPDATA%\DeskGlassNative) to %APPDATA%\Auradesktop once; the old one is left
// untouched. Call before anything creates the data folder. InitCore logs the result. No-op when DGN_DATA_DIR is set.
void MigrateLegacyDataDir();
std::wstring ResolveUiDir();
bool InitCore(Core& c, const CoreOpts& o);        // services, config, message window, WebView2 environment (waits for it)
void StartCore(Core& c, bool withTray);           // registered steps, then the Shell (windows, timers), tray
void ShutdownCore(Core& c);                       // orderly: shell, tray, windows, environment
void RunRegistered(App& app);
void PumpFor(int ms);                             // dispatch messages for a while (start-up, tests)
bool PumpUntil(const std::function<bool()>& pred, int timeoutMs);

// ---- single instance (a named mutex; a second start asks the first one to open the settings window)
bool AcquireSingleInstance(const std::wstring& name, HANDLE* out);   // false: another instance owns it
void SignalFirstInstance();                                            // the hidden message window of the other instance

// ---- internals implemented in platform/ (declared here for main and the self-test)
constexpr UINT WM_DGN_OPEN = WM_APP + 2;
bool CreateMessageWindow();
std::vector<std::function<bool(UINT, WPARAM, LPARAM, LRESULT&)>>& MsgHooks();
void WmSetDisplayProvider(WindowManager& wm, std::function<std::vector<Display>()> f);
void WmNotifyDisplaysChanged(WindowManager& wm);
bool WmHitStep(WindowManager& wm);
void WmStartHitPoll(WindowManager& wm);
void TrayAdd(Shell& sh);
void TrayRemove();
HMENU BuildTrayMenu(const std::vector<TrayItem>& items);
std::string TrayCommandFor(UINT id);
int RunTaskbarWatchdog(int argc, wchar_t** argv);
void* EnvPtr();
}  // namespace dgn
