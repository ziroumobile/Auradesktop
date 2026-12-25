// Auradesktop (native): entry point. Real run: single instance, core, tray, message loop.
//   Auradesktop.exe                  normal start
//   Auradesktop.exe --hidden         same (autostart passes it)
//   Auradesktop.exe --sandbox        development: windows off screen, no taskbar / appbar changes (data dir from DGN_DATA_DIR)
//   Auradesktop.exe --tb-watchdog <pid> <state>   internal: gives the taskbar back when <pid> dies
#include "app.h"
#include "platform/taskbar_accent.h"
#include "platform/desktop_icons.h"
#include "kinds/settings/pagehost.h"
#include "kinds/dock/dock.h"
#include "kinds/menubar/integration.h"
#include "autostart/uipack.h"
#include "autostart/crash.h"
#include "autostart/autostart.h"

using namespace dgn;
namespace dgn { void StartUpdateNotice(std::function<void(const std::string&)>); void OpenUpdateNotice(const std::string&); void PrewarmSettings(); }   // update_channels.cpp, settings.cpp

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  bool sandbox = false;
  for (int i = 1; i < argc; i++) { std::wstring a = argv[i]; if (a == L"--tb-watchdog") return RunTaskbarWatchdog(argc - (i - 1), argv + (i - 1)); if (a == L"--sandbox") sandbox = true; }
  DWORD n = GetEnvironmentVariableW(L"DGN_MUTEX", nullptr, 0); std::wstring mname = L"Local\\Auradesktop-single";
  if (n) { std::wstring v(n, 0); GetEnvironmentVariableW(L"DGN_MUTEX", v.data(), n); v.resize(n - 1); mname = v; }
  HANDLE mtx = nullptr;
  if (!AcquireSingleInstance(mname, &mtx)) { SignalFirstInstance(); return 0; }
  Core core; CoreOpts o; o.selftest = sandbox; if (sandbox) o.shift = POINT{-24000, 0};
  o.dataDir = ResolveDataDir();
  if (!sandbox && !GetEnvironmentVariableW(L"DGN_DATA_DIR", nullptr, 0)) MigrateLegacyDataDir();   // before anything creates the folder
  SetEmergencyTaskbarEnabled(!sandbox);
  InstallCrashHandler(o.dataDir, "0.1");
  if (!GetEnvironmentVariableW(L"DGN_UI_DIR", nullptr, 0)) o.uiDir = EnsureUiDir(o.dataDir);
  if (!InitCore(core, o)) { EmergencyRestoreTaskbar(); MessageBoxW(nullptr, L"Auradesktop could not start: the WebView2 runtime is missing or failed.", L"Auradesktop", MB_OK | MB_ICONERROR); return 1; }
  PageHost::SetUiDir(S().uiDir);
  PageHost::SetEnvProvider([] { return Microsoft::WRL::ComPtr<ICoreWebView2Environment>(reinterpret_cast<ICoreWebView2Environment*>(EnvPtr())); });
  StartCore(core, !sandbox);
  if (!sandbox && !GetEnvironmentVariableW(L"DGN_DATA_DIR", nullptr, 0)) autostart::Current().MigrateLegacy();   // old entry names -> Auradesktop
  dock::hooks().launchpad = [](bool open) { if (open && GetHooks().openLaunchpad) GetHooks().openLaunchpad(); };
  dock::hooks().openSettings = [] { if (GetHooks().openSettings) GetHooks().openSettings(); };
  auto& g3 = s3::GlobalIntegration();
  g3.openLaunchpad = [] { if (GetHooks().openLaunchpad) GetHooks().openLaunchpad(); };
  g3.openSettings = [] { if (GetHooks().openSettings) GetHooks().openSettings(); };
  g3.quit = [] { if (GetHooks().quit) GetHooks().quit(); };
  if (!sandbox) { StartUpdateNotice(OpenUpdateNotice); After(4000, [] { PrewarmSettings(); }); }
  SetDblClickHideIcons(core.cfg.getBool("dblClickHideIcons", false));
  int deskIconToken = core.cfg.onChange([](const std::string& k, const Json& v) {
    if (k == "dblClickHideIcons") SetDblClickHideIcons(v.is_boolean() && v.get<bool>());
  });
  MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
  core.cfg.removeListener(deskIconToken);
  ShutdownDblClickHideIcons();
  ShutdownCore(core);
  EmergencyRestoreTaskbar();
  if (mtx) CloseHandle(mtx);
  // Everything that needs saving or releasing is done above. Leave without running the static destructors: they tear the
  // services down in an undefined order (timers cancelled on an object already gone) and crashed every exit and restart.
  _exit(0);
  return 0;
}
