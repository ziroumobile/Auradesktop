#include "app.h"
#include <filesystem>
#include <shlobj.h>
#include "core/cfg_api.h"

namespace fs = std::filesystem;
namespace dgn {
static std::wstring EnvVar(const wchar_t* n) {
  DWORD len = GetEnvironmentVariableW(n, nullptr, 0); if (!len) return {};
  std::wstring v(len, 0); GetEnvironmentVariableW(n, v.data(), len); v.resize(len - 1); return v;
}
static std::wstring ExeDir() { wchar_t b[MAX_PATH]; GetModuleFileNameW(nullptr, b, MAX_PATH); std::wstring s = b; return s.substr(0, s.find_last_of(L'\\')); }

std::wstring ResolveDataDir() {
  std::wstring d = EnvVar(L"DGN_DATA_DIR"); if (!d.empty()) return d;
  PWSTR p = nullptr; std::wstring r;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) { r = std::wstring(p) + L"\\Auradesktop"; CoTaskMemFree(p); }
  return r;
}
static std::string g_migrationNote;                // MigrateLegacyDataDir runs before the log is open
void MigrateLegacyDataDir() {
  if (!EnvVar(L"DGN_DATA_DIR").empty()) return;
  const fs::path to = ResolveDataDir(); if (to.empty()) return;
  const fs::path from = to.parent_path() / L"DeskGlassNative";   // legacy name, read only
  std::error_code ec;
  if (fs::exists(to, ec) || !fs::is_directory(from, ec)) return;
  // copy into a temporary folder first, so an interrupted copy is retried on the next start
  const fs::path tmp = to.wstring() + L".migrating";
  fs::remove_all(tmp, ec); fs::create_directories(tmp, ec); if (ec) { g_migrationNote = "data folder migration failed: cannot create the new folder"; return; }
  int copied = 0, failed = 0;
  for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code e; const fs::path dst = tmp / it->path().lexically_relative(from);
    if (it->is_directory(e)) fs::create_directories(dst, e);
    else if (fs::copy_file(it->path(), dst, e)) copied++;
    if (e) failed++;                                  // e.g. a file locked by a still running old instance
  }
  fs::rename(tmp, to, ec);
  if (ec) { g_migrationNote = "data folder migration failed: cannot rename the copied folder"; return; }
  g_migrationNote = "migrated data folder DeskGlassNative -> Auradesktop: " + std::to_string(copied) + " files copied, " + std::to_string(failed) + " failed (old folder kept)";
}
std::wstring ResolveUiDir() { std::wstring d = EnvVar(L"DGN_UI_DIR"); return d.empty() ? ExeDir() + L"\\ui" : d; }

void PumpFor(int ms) { ULONGLONG end = GetTickCount64() + (ULONGLONG)ms; MSG m; while (GetTickCount64() < end) { while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT); } }
bool PumpUntil(const std::function<bool()>& pred, int timeoutMs) {
  ULONGLONG end = GetTickCount64() + (ULONGLONG)timeoutMs; MSG m;
  while (GetTickCount64() < end) {
    if (pred()) return true;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
  }
  return pred();
}

void RunRegistered(App& app) {
  auto v = Registry(); std::sort(v.begin(), v.end(), [](const RegEntry& a, const RegEntry& b) { return std::string(a.name) < b.name; });
  for (auto& e : v) { try { e.fn(app); Log::d("registered %s", e.name); } catch (const std::exception& x) { Log::d("register %s threw: %s", e.name, x.what()); } catch (...) { Log::d("register %s threw", e.name); } }
}

bool InitCore(Core& c, const CoreOpts& o) {
  c.opts = o; Services& s = S();
  s.cfg = &c.cfg; s.plat = &c.plat; s.bridge = &c.bridge; s.wm = &c.wm; s.glass = &c.glass;
  s.dataDir = o.dataDir.empty() ? ResolveDataDir() : o.dataDir; s.uiDir = o.uiDir.empty() ? ResolveUiDir() : o.uiDir;
  s.selftest = o.selftest; s.shift = o.shift;
  std::error_code ec; fs::create_directories(fs::path(s.dataDir), ec);
  log::Init(U8(s.dataDir + L"\\Auradesktop-lag.log"));
  Log::d("start: data=%s ui=%s selftest=%d", U8(s.dataDir).c_str(), U8(s.uiDir).c_str(), (int)o.selftest);
  if (!g_migrationNote.empty()) Log::d("%s", g_migrationNote.c_str());
  CompInit(); RegisterWindowClasses();
  if (!CreateMessageWindow()) { Log::d("message window failed"); return false; }
  // config: this app's own file, else the native defaults (the Electron import runs only when opts.importElectron is set)
  wchar_t sysb[MAX_PATH]; GetWindowsDirectoryW(sysb, MAX_PATH);
  std::string cfgPath = U8(s.dataDir + L"\\config.json");
  ConfigInit(c.cfg, cfgPath, U8(sysb));
  if (!ConfigLoad(c.cfg) && o.importElectron) {
    std::wstring ap = EnvVar(L"APPDATA"); int n = 0;
    for (const wchar_t* nm : {L"\\DeskGlass\\config.json", L"\\deskglass\\config.json"}) { n = ConfigImport(c.cfg, U8(ap + nm)); if (n) { Log::d("imported %d keys from the Electron config", n); break; } }
  }
  bool done = false, ok = false;
  CreateEnvironment(s.dataDir + L"\\WebView2", [&](bool k) { ok = k; done = true; });
  PumpUntil([&] { return done; }, 30000);
  if (!ok) { Log::d("WebView2 environment unavailable"); return false; }
  return true;
}

void StartCore(Core& c, bool withTray) {
  c.shell = std::make_unique<Shell>(c.app);
  c.shell->rebuildTray = [] {};                      // the menu is built from the model on every right click
  GetHooks().quit = [&c] { c.shell->quit(); };
  GetHooks().prepareHandover = [&c] { return c.shell->prepareHandover(); };
  RunRegistered(c.app);                              // steps 2-6 register channels, hooks and their own windows
  Log::d("[boot] registered all");
  c.shell->start();
  Log::d("[boot] shell started");
  MsgHooks().push_back([&c](UINT m, WPARAM, LPARAM, LRESULT& r) -> bool { if (m == WM_DGN_OPEN) { c.shell->onTrayCommand("settings"); r = 0; return true; } return false; });
  if (withTray) TrayAdd(*c.shell);
}

void ShutdownCore(Core& c) {
  if (GetHooks().shutdownLiveWallpaper) GetHooks().shutdownLiveWallpaper();
  if (c.shell) c.shell->stop();
  TrayRemove();
  for (Window* w : c.wm.allWindows()) c.wm.destroy(w);
  PumpFor(200);
  c.shell.reset();
  ShutdownEnvironment();
}

bool AcquireSingleInstance(const std::wstring& name, HANDLE* out) {
  HANDLE h = CreateMutexW(nullptr, TRUE, name.c_str()); bool exists = GetLastError() == ERROR_ALREADY_EXISTS;
  if (exists) { if (h) CloseHandle(h); if (out) *out = nullptr; return false; }
  if (out) *out = h; return h != nullptr;
}
void SignalFirstInstance() {
  for (HWND h = nullptr; (h = FindWindowExW(nullptr, h, L"DGNativeMsg", nullptr)) != nullptr;) { DWORD pid; GetWindowThreadProcessId(h, &pid); if (pid != GetCurrentProcessId()) PostMessageW(h, WM_DGN_OPEN, 0, 0); }
}
}  // namespace dgn
