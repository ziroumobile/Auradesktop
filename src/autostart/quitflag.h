// Step 6: quit flag. The Electron app polls %TEMP%\deskglass-quit.flag every 1500 ms and quits when it appears.
// The native app uses a DISTINCT file so the two never stop each other: %TEMP%\Auradesktop-quit.flag.
//
// RequestQuit() semantics: any tool/script (installer, updater, `deploy`) calls WriteQuitFlag() (or just creates the
// file). The running instance's main loop calls CheckQuitFlag() every ~1500 ms (WM_TIMER on the main thread);
// when it returns true the flag has already been deleted and the app must shut down cleanly (destroy windows,
// release the glass backers, DestroyWindow main -> PostQuitMessage). A stale flag older than a start is removed at
// startup by calling ClearQuitFlag() once, before the poll starts.
#pragma once
#include <windows.h>
#include <string>

namespace dgn {
inline std::wstring& QuitFlagOverride() { static std::wstring s; return s; }   // tests only
inline std::wstring QuitFlagPath() {
  if (!QuitFlagOverride().empty()) return QuitFlagOverride();
  wchar_t t[MAX_PATH + 2]; DWORD n = GetTempPathW(MAX_PATH, t);
  return std::wstring(t, n) + L"Auradesktop-quit.flag";
}
inline bool QuitFlagExists() { return GetFileAttributesW(QuitFlagPath().c_str()) != INVALID_FILE_ATTRIBUTES; }
inline bool WriteQuitFlag() {
  HANDLE h = CreateFileW(QuitFlagPath().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false; CloseHandle(h); return true;
}
inline void ClearQuitFlag() { DeleteFileW(QuitFlagPath().c_str()); }
// true (and deletes the flag) when a quit was requested
inline bool CheckQuitFlag() { return QuitFlagExists() && DeleteFileW(QuitFlagPath().c_str()) != 0; }
}  // namespace dgn
