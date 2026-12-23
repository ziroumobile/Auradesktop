#include "crash.h"
#include <windows.h>
#include <dbghelp.h>
#include <WebView2.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "shell32.lib")

namespace dgn {
namespace {
std::wstring g_dir; std::string g_ver;
volatile LONG g_tbEnabled = 0;
std::wstring Stamp() { SYSTEMTIME t; GetLocalTime(&t); wchar_t b[64]; swprintf_s(b, L"%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); return b; }
void MkDirs(const std::wstring& p) { for (size_t i = 3; i < p.size(); i++) if (p[i] == L'\\') CreateDirectoryW(p.substr(0, i).c_str(), nullptr); CreateDirectoryW(p.c_str(), nullptr); }

std::wstring Write(EXCEPTION_POINTERS* ep, const char* reason) {
  std::wstring dir = g_dir + L"\\crash"; MkDirs(dir); std::wstring base = dir + L"\\crash-" + Stamp();
  FILE* f = nullptr;
  if (!_wfopen_s(&f, (base + L".txt").c_str(), L"wb") && f) {
    fprintf(f, "Auradesktop crash report\r\nversion: %s\r\nreason: %s\r\npid: %lu  thread: %lu\r\n", g_ver.c_str(), reason ? reason : "unhandled exception", GetCurrentProcessId(), GetCurrentThreadId());
    if (ep && ep->ExceptionRecord) {
      auto* r = ep->ExceptionRecord; fprintf(f, "code: 0x%08lX\r\naddress: %p\r\n", r->ExceptionCode, r->ExceptionAddress);
      HMODULE m = nullptr; if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)r->ExceptionAddress, &m) && m) { wchar_t mn[MAX_PATH]; GetModuleFileNameW(m, mn, MAX_PATH); fprintf(f, "module: %ls +0x%llx\r\n", mn, (unsigned long long)((char*)r->ExceptionAddress - (char*)m)); }
    }
    void* st[32]; USHORT n = CaptureStackBackTrace(0, 32, st, nullptr); fprintf(f, "stack (%u frames):\r\n", n); for (USHORT i = 0; i < n; i++) fprintf(f, "  %p\r\n", st[i]);
    fclose(f);
  }
  HANDLE h = CreateFileW((base + L".dmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, MiniDumpWithIndirectlyReferencedMemory, ep ? &mei : nullptr, nullptr, nullptr); CloseHandle(h);
  }
  return base + L".txt";
}
void EmergencyRestoreTaskbarImpl() {
  if (!g_tbEnabled) return;
  HWND mainBar = FindWindowW(L"Shell_TrayWnd", nullptr);
  if (mainBar) {
    APPBARDATA abd{}; abd.cbSize = sizeof abd; abd.hWnd = mainBar;
    UINT_PTR st = SHAppBarMessage(ABM_GETSTATE, &abd);
    if (st & 1) { abd.lParam = (LPARAM)(st & ~1); SHAppBarMessage(ABM_SETSTATE, &abd); }
    ShowWindow(mainBar, SW_SHOW);
  }
  HWND sec = nullptr;
  while ((sec = FindWindowExW(nullptr, sec, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
    ShowWindow(sec, SW_SHOW);
  }
}
LONG WINAPI Filter(EXCEPTION_POINTERS* ep) { EmergencyRestoreTaskbarImpl(); Write(ep, nullptr); return EXCEPTION_EXECUTE_HANDLER; }
void OnTerminate() { EmergencyRestoreTaskbarImpl(); std::abort(); }
void OnAtExit() { EmergencyRestoreTaskbarImpl(); }
}

void EmergencyRestoreTaskbar() { EmergencyRestoreTaskbarImpl(); }
void SetEmergencyTaskbarEnabled(bool enabled) { InterlockedExchange(&g_tbEnabled, enabled ? 1 : 0); }
void InstallCrashHandler(const std::wstring& dataDir, const std::string& version) {
  g_dir = dataDir; g_ver = version;
  SetUnhandledExceptionFilter(Filter);
  std::set_terminate(OnTerminate);
  std::atexit(OnAtExit);
}
std::wstring WriteCrashReportNow(const char* reason) { return Write(nullptr, reason); }

bool WebView2RuntimePresent(std::wstring* version) {
  LPWSTR v = nullptr; HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &v);
  bool ok = SUCCEEDED(hr) && v && *v; if (ok && version) *version = v; if (v) CoTaskMemFree(v); return ok;
}
const wchar_t* WebView2MissingText() {
  return L"找不到 Microsoft Edge WebView2 執行階段（Evergreen Runtime），Auradesktop 需要它才能顯示介面。\n\n"
         L"請到 Microsoft 官方網站搜尋「WebView2 Runtime」，下載並安裝 Evergreen 版本後再重新開啟 Auradesktop。\n"
         L"（Windows 11 通常已內建；Auradesktop 不會自動下載。）";
}
bool EnsureWebView2Runtime() {
  if (WebView2RuntimePresent()) return true;
  MessageBoxW(nullptr, WebView2MissingText(), L"Auradesktop", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND); return false;
}
}  // namespace dgn
