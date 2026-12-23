#include "autostart.h"
#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#include <string>
#include <vector>

namespace dgn {
namespace autostart {
namespace {

std::wstring SelfExe() { wchar_t b[32768]; DWORD n = GetModuleFileNameW(nullptr, b, 32768); return std::wstring(b, n); }
std::wstring Quote(const std::wstring& s) { return L"\"" + s + L"\""; }

// Runs a command line without a window; returns the exit code (-1 on spawn failure) and captures stdout.
int RunHidden(const std::wstring& cmd, std::string* out = nullptr) {
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
  si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi{}; std::wstring c = cmd;
  BOOL ok = CreateProcessW(nullptr, c.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(wr);
  if (!ok) { CloseHandle(rd); return -1; }
  char buf[4096]; DWORD n; std::string acc;
  while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) acc.append(buf, n);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, 120000);
  DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
  if (out) *out = acc; return (int)code;
}

// Runs a program elevated (UAC prompt) and waits, hidden. Same idea as Electron's Start-Process -Verb RunAs -Wait.
int RunElevated(const std::wstring& file, const std::wstring& args) {
  SHELLEXECUTEINFOW e{}; e.cbSize = sizeof e; e.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC; e.lpVerb = L"runas";
  e.lpFile = file.c_str(); e.lpParameters = args.c_str(); e.nShow = SW_HIDE;
  if (!ShellExecuteExW(&e) || !e.hProcess) return -1;   // user pressed "No" -> ERROR_CANCELLED
  WaitForSingleObject(e.hProcess, 120000); DWORD code = 1; GetExitCodeProcess(e.hProcess, &code); CloseHandle(e.hProcess); return (int)code;
}

std::wstring CurrentUserSid() {
  HANDLE t = nullptr; std::wstring r;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) {
    DWORD n = 0; GetTokenInformation(t, TokenUser, nullptr, 0, &n); std::vector<char> b(n);
    if (GetTokenInformation(t, TokenUser, b.data(), n, &n)) { LPWSTR s = nullptr; if (ConvertSidToStringSidW(((TOKEN_USER*)b.data())->User.Sid, &s)) { r = s; LocalFree(s); } }
    CloseHandle(t);
  }
  return r;
}
std::wstring XmlEsc(const std::wstring& s) { std::wstring o; for (wchar_t c : s) { if (c == L'&') o += L"&amp;"; else if (c == L'<') o += L"&lt;"; else if (c == L'>') o += L"&gt;"; else if (c == L'"') o += L"&quot;"; else o += c; } return o; }

bool IsElevatedNow() {
  HANDLE t = nullptr; bool r = false;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) { TOKEN_ELEVATION el{}; DWORD n; if (GetTokenInformation(t, TokenElevation, &el, sizeof el, &n)) r = el.TokenIsElevated != 0; CloseHandle(t); }
  return r;
}

struct RealBackend : Backend {
  RealOptions o;
  explicit RealBackend(const RealOptions& x) : o(x) { if (o.exePath.empty()) o.exePath = SelfExe(); }
  std::wstring Cmd() const { return Quote(o.exePath) + L" --hidden"; }

  bool ValueExists(const std::wstring& name) const {
    if (name.empty()) return false;
    HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, o.runKeyPath.c_str(), 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    DWORD ty = 0, n = 0; bool r = RegQueryValueExW(k, name.c_str(), nullptr, &ty, nullptr, &n) == ERROR_SUCCESS; RegCloseKey(k); return r;
  }
  bool ValueDelete(const std::wstring& name) const {
    if (name.empty()) return true;
    HKEY k; LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, o.runKeyPath.c_str(), 0, KEY_SET_VALUE, &k);
    if (rc == ERROR_FILE_NOT_FOUND) return true; if (rc != ERROR_SUCCESS) return false;
    rc = RegDeleteValueW(k, name.c_str()); RegCloseKey(k); return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
  }
  bool RunKeyGet() override { return ValueExists(o.runValueName) || ValueExists(o.legacyRunValueName); }
  bool RunKeySet(bool on) override {
    if (on) {
      HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, o.runKeyPath.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
      std::wstring c = Cmd(); bool r = RegSetValueExW(k, o.runValueName.c_str(), 0, REG_SZ, (const BYTE*)c.c_str(), (DWORD)((c.size() + 1) * 2)) == ERROR_SUCCESS; RegCloseKey(k);
      return r && ValueDelete(o.legacyRunValueName);
    }
    bool a = ValueDelete(o.runValueName), b = ValueDelete(o.legacyRunValueName); return a && b;
  }
  static bool Query(const std::wstring& name) { return !name.empty() && RunHidden(L"schtasks.exe /query /tn " + Quote(name)) == 0; }
  static bool HasLogon(const std::wstring& name) {
    std::string x; if (name.empty() || RunHidden(L"schtasks.exe /query /tn " + Quote(name) + L" /xml", &x) != 0) return false;
    // the XML may be UTF-16 or UTF-8 in the pipe; strip NULs to search either
    std::string s; for (char c : x) if (c) s += c; return s.find("<LogonTrigger") != std::string::npos;
  }
  bool Remove(const std::wstring& name) const {
    if (!Query(name)) return true;
    std::wstring args = L"/delete /tn " + Quote(name) + L" /f";
    int rc = (o.highest && !IsElevatedNow()) ? RunElevated(L"schtasks.exe", args) : RunHidden(L"schtasks.exe " + args);
    (void)rc; return !Query(name);
  }
  bool TaskExists() override { return Query(o.taskName) || Query(o.legacyTaskName); }
  bool TaskHasLogon() override { return HasLogon(o.taskName) || HasLogon(o.legacyTaskName); }
  bool TaskIsLegacy() override { return !Query(o.taskName) && Query(o.legacyTaskName); }
  bool TaskCreate(bool logon) override {
    std::wstring sid = CurrentUserSid(); if (sid.empty()) return false;
    std::wstring x = L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n";
    x += L"<RegistrationInfo><Description>Auradesktop (run as administrator)</Description></RegistrationInfo>\r\n";
    x += logon ? L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + sid + L"</UserId></LogonTrigger></Triggers>\r\n" : L"<Triggers/>\r\n";
    x += L"<Principals><Principal id=\"Author\"><UserId>" + sid + L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>" + (o.highest ? L"HighestAvailable" : L"LeastPrivilege") + L"</RunLevel></Principal></Principals>\r\n";
    x += L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
         L"<AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>false</StartWhenAvailable><AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Hidden>false</Hidden>"
         L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority></Settings>\r\n";
    x += L"<Actions Context=\"Author\"><Exec><Command>" + XmlEsc(o.exePath) + L"</Command><Arguments>--hidden</Arguments></Exec></Actions>\r\n</Task>\r\n";
    wchar_t tmp[MAX_PATH + 2]; DWORD n = GetTempPathW(MAX_PATH, tmp);
    std::wstring f = std::wstring(tmp, n) + L"dgn-task-" + std::to_wstring(GetCurrentProcessId()) + L".xml";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w; WORD bom = 0xFEFF; WriteFile(h, &bom, 2, &w, nullptr); WriteFile(h, x.data(), (DWORD)(x.size() * 2), &w, nullptr); CloseHandle(h);
    std::wstring args = L"/create /tn " + Quote(o.taskName) + L" /xml " + Quote(f) + L" /f";
    int rc = (o.highest && !IsElevatedNow()) ? RunElevated(L"schtasks.exe", args) : RunHidden(L"schtasks.exe " + args);
    DeleteFileW(f.c_str());
    if (rc != 0 || !Query(o.taskName)) return false;
    Remove(o.legacyTaskName);                        // replaced by the new task
    return true;
  }
  bool TaskDelete() override { bool a = Remove(o.taskName), b = Remove(o.legacyTaskName); return a && b; }
  bool TaskRun() override { return RunHidden(L"schtasks.exe /run /tn " + Quote(Query(o.taskName) || !Query(o.legacyTaskName) ? o.taskName : o.legacyTaskName)) == 0; }
  void MigrateLegacy() override {
    // the task can only be rewritten without a UAC prompt when elevated; otherwise it stays and still counts as enabled
    if (Query(o.legacyTaskName) && (!o.highest || IsElevatedNow())) {
      if (Query(o.taskName)) Remove(o.legacyTaskName); else TaskCreate(HasLogon(o.legacyTaskName));
    }
    if (ValueExists(o.legacyRunValueName)) {
      if (HasLogon(o.taskName)) ValueDelete(o.legacyRunValueName); else RunKeySet(true);
    }
  }
  bool Elevated() override { return IsElevatedNow(); }
};

Backend* g_override = nullptr;
Relaunch g_relaunch = Relaunch::None;
}  // namespace

Backend* MakeRealBackend(const RealOptions& o) { return new RealBackend(o); }
void SetBackend(Backend* b) { g_override = b; }
Backend& Current() { static RealBackend* real = new RealBackend(RealOptions{}); return g_override ? *g_override : *real; }
Relaunch TakeRelaunch() { Relaunch r = g_relaunch; g_relaunch = Relaunch::None; return r; }

bool PerformRelaunch(Relaunch r) {
  Backend& b = Current();
  if (r == Relaunch::ViaTask) return b.TaskRun();
  if (r == Relaunch::Plain) {   // explorer.exe starts the exe de-elevated
    wchar_t sys[MAX_PATH]; GetWindowsDirectoryW(sys, MAX_PATH);
    return RunHidden(Quote(std::wstring(sys) + L"\\explorer.exe") + L" " + Quote(SelfExe())) >= 0;
  }
  return true;
}
}  // namespace autostart

using autostart::Current;

std::wstring AutostartCommandLine() { return L"\"" + autostart::SelfExe() + L"\" --hidden"; }
bool IsElevated() { return Current().Elevated(); }
bool GetRunAsAdmin() { return Current().TaskExists(); }
bool GetAutostart() { auto& b = Current(); return b.TaskExists() ? b.TaskHasLogon() : b.RunKeyGet(); }

bool SetAutostart(bool on) {
  auto& b = Current();
  if (b.TaskExists()) {                       // admin mode: the task carries the logon trigger
    if (b.TaskHasLogon() == on) return true;  // idempotent
    return b.TaskCreate(on);
  }
  return b.RunKeySet(on);
}

bool SetRunAsAdmin(bool on) {
  auto& b = Current();
  bool exists = b.TaskExists();
  bool autostart = exists ? b.TaskHasLogon() : b.RunKeyGet();
  if (on) {
    if (exists) {
      if (b.TaskIsLegacy() && !b.TaskCreate(autostart)) return false;   // rewrite under the new name
      if (!b.Elevated()) autostart::g_relaunch = autostart::Relaunch::ViaTask;
      return true;
    }
    if (!b.TaskCreate(autostart) || !b.TaskExists()) return false;
    if (autostart) b.RunKeySet(false);        // the task starts it at logon now
    if (!b.Elevated()) autostart::g_relaunch = autostart::Relaunch::ViaTask;
    return true;
  }
  if (!exists) return true;
  if (!b.TaskDelete() || b.TaskExists()) return false;
  if (autostart) b.RunKeySet(true);
  if (b.Elevated()) autostart::g_relaunch = autostart::Relaunch::Plain;
  return true;
}
}  // namespace dgn
