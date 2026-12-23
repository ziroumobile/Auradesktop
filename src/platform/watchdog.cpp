// If Auradesktop dies without cleaning up (killed, crashed), a tiny detached copy of this exe gives the Windows taskbar back.
//   Auradesktop.exe --tb-watchdog <parent pid> <taskbar state> [--dry <marker file>]
#include "../core/shell.h"

namespace dgn {
void SpawnTaskbarWatchdog(uint32_t parentPid, int state) {
  wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring cl = L"\"" + std::wstring(exe) + L"\" --tb-watchdog " + std::to_wstring(parentPid) + L" " + std::to_wstring(state);
  STARTUPINFOW si{sizeof si}; PROCESS_INFORMATION pi{};
  if (CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
  else Log::d("taskbar watchdog failed to start: %lu", GetLastError());
}
// returns the process exit code
int RunTaskbarWatchdog(int argc, wchar_t** argv) {
  DWORD pid = argc > 2 ? (DWORD)_wtoi(argv[2]) : 0; int state = argc > 3 ? _wtoi(argv[3]) : 0; std::wstring marker;
  for (int i = 4; i + 1 < argc; i++) if (std::wstring(argv[i]) == L"--dry") marker = argv[i + 1];
  if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid)) { WaitForSingleObject(h, INFINITE); CloseHandle(h); }
  Sleep(400);
  if (!marker.empty()) { HANDLE f = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (f != INVALID_HANDLE_VALUE) { std::string s = "restore " + std::to_string(state); DWORD n; WriteFile(f, s.data(), (DWORD)s.size(), &n, nullptr); CloseHandle(f); } return 0; }
  auto be = MakeWin32Backend(); be->restoreTaskbar(state, true);
  // Retry once in case Explorer was briefly busy or slow to respond after a crash.
  if (!be->taskbarVisible()) { Sleep(1000); be->restoreTaskbar(state, true); }
  return 0;
}

// start with Windows: the Run key (step 6 replaces these through GetHooks())
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunName = L"Auradesktop";
static const wchar_t* kOldRunName = L"DeskGlassNative";   // pre-rename value: still counts, removed on write
bool DefaultAutostartGet() {
  HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
  bool r = RegQueryValueExW(k, kRunName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS || RegQueryValueExW(k, kOldRunName, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
  RegCloseKey(k); return r;
}
void DefaultAutostartSet(bool on) {
  HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
  if (on) { wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); std::wstring v = L"\"" + std::wstring(exe) + L"\" --hidden"; RegSetValueExW(k, kRunName, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * 2)); }
  else RegDeleteValueW(k, kRunName);
  RegDeleteValueW(k, kOldRunName);
  RegCloseKey(k);
}
}  // namespace dgn
