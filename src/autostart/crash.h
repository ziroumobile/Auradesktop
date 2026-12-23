// Step 6: crash handler + WebView2 runtime check.
#pragma once
#include <string>
namespace dgn {
// Installs SetUnhandledExceptionFilter: writes <dataDir>\crash\crash-<time>.txt (version, code, address, module,
// stack addresses) and a .dmp minidump next to it, then returns EXCEPTION_EXECUTE_HANDLER (the process ends).
void InstallCrashHandler(const std::wstring& dataDir, const std::string& version);
void EmergencyRestoreTaskbar();                                // crash-safe, zero-allocation taskbar restore
void SetEmergencyTaskbarEnabled(bool enabled);                 // disable during --sandbox tests
std::wstring WriteCrashReportNow(const char* reason);          // same files without a fault (tests / fatal-error paths)
// WebView2 Evergreen runtime present? version string out. Does not download anything.
bool WebView2RuntimePresent(std::wstring* version = nullptr);
// At startup: if the runtime is missing show a friendly Chinese message box (with the Evergreen hint) and return false.
bool EnsureWebView2Runtime();
const wchar_t* WebView2MissingText();
}  // namespace dgn
