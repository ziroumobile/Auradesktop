#include "updater.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include "../autostart/version.h"
#if __has_include("../../packaging/version_gen.h")
#include "../../packaging/version_gen.h"
#endif
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
namespace fs = std::filesystem;
namespace dgn::update {
namespace {
using Json = nlohmann::json;
std::wstring Wd(const std::string& s) { if (s.empty()) return L""; int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w; }
std::string Ud(const std::wstring& s) { if (s.empty()) return ""; int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string u(n, 0); WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), u.data(), n, nullptr, nullptr); return u; }
std::string Env(const char* k) { char b[2048]; DWORD n = GetEnvironmentVariableA(k, b, sizeof b); return n && n < sizeof b ? std::string(b, n) : ""; }
const char* kUA = "Auradesktop-updater";
const char* kMsgNet = "無法連線到更新伺服器，請檢查網路後再試一次。";

struct Net { bool ok = false; int status = 0; std::string err; };
bool IsCertError(DWORD e) { return e == ERROR_WINHTTP_SECURE_FAILURE || (e >= 12037 && e <= 12045) || e == 12157 || e == 12169 || e == 12170 || e == 12175; }

// WinHTTP GET, follows redirects, streams to sink (return false to abort)
Net WinGet(const std::string& url, const std::function<bool(const char*, size_t)>& sink, uint64_t* total, DWORD* werr) {
  Net n; *werr = 0; std::wstring wu = Wd(url);
  URL_COMPONENTSW uc{}; uc.dwStructSize = sizeof uc; uc.dwSchemeLength = uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength = (DWORD)-1;
  if (!WinHttpCrackUrl(wu.c_str(), 0, 0, &uc)) { n.err = "bad url"; return n; }
  std::wstring host(uc.lpszHostName, uc.dwHostNameLength), path(uc.lpszUrlPath, uc.dwUrlPathLength + uc.dwExtraInfoLength);
  HINTERNET s = WinHttpOpen(Wd(kUA).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
  if (!s) { *werr = GetLastError(); return n; }
  WinHttpSetTimeouts(s, 15000, 15000, 30000, 30000);
  HINTERNET c = WinHttpConnect(s, host.c_str(), uc.nPort, 0), r = nullptr; bool good = false;
  if (c) r = WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
  if (r) {
    DWORD pol = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS; WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &pol, sizeof pol);
    const wchar_t* hd = L"Accept: */*\r\n";
    if (WinHttpSendRequest(r, hd, (DWORD)-1, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
      DWORD st = 0, sz = sizeof st; WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &sz, nullptr); n.status = (int)st;
      wchar_t cl[32]{}; sz = sizeof cl; if (total && WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, cl, &sz, nullptr)) *total = _wtoi64(cl);
      if (st == 200) {
        good = true; std::string buf(1 << 16, 0);
        for (;;) { DWORD got = 0; if (!WinHttpReadData(r, buf.data(), (DWORD)buf.size(), &got)) { *werr = GetLastError(); good = false; break; } if (!got) break; if (!sink(buf.data(), got)) { good = false; n.err = "cancelled"; break; } }
      }
    } else *werr = GetLastError();
  } else *werr = GetLastError();
  if (r) WinHttpCloseHandle(r); if (c) WinHttpCloseHandle(c); WinHttpCloseHandle(s);
  n.ok = good; return n;
}

// Windows' own curl.exe: asks Windows for the certificates; the check is never switched off
Net CurlGet(const std::string& url, const std::function<bool(const char*, size_t)>& sink) {
  Net n; wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); std::wstring exe = std::wstring(sys) + L"\\curl.exe";
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) { n.err = "no curl"; return n; }
  SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE}; HANDLE rd = nullptr, wr = nullptr; if (!CreatePipe(&rd, &wr, &sa, 0)) return n;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  HANDLE nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
  std::wstring cmd = L"\"" + exe + L"\" -L -sS --fail --connect-timeout 20 -A " + Wd(kUA) + L" -H \"Accept: */*\" \"" + Wd(url) + L"\"";
  STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = wr; si.hStdError = nul; si.hStdInput = nullptr;
  PROCESS_INFORMATION pi{};
  BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(wr); if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!ok) { CloseHandle(rd); return n; }
  std::string buf(1 << 16, 0); bool cont = true;
  for (;;) { DWORD got = 0; if (!ReadFile(rd, buf.data(), (DWORD)buf.size(), &got, nullptr) || !got) break; if (!sink(buf.data(), got)) { cont = false; TerminateProcess(pi.hProcess, 1); break; } }
  WaitForSingleObject(pi.hProcess, 5000); DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess); CloseHandle(pi.hThread); CloseHandle(rd);
  n.ok = cont && code == 0; n.status = n.ok ? 200 : 0; if (!cont) n.err = "cancelled"; return n;
}

struct Got { bool ok = false; int status = 0; bool cancelled = false; };
// sink gets restarted from scratch via `reset` when the curl fallback takes over
Got Fetch(const std::string& url, const std::function<bool(const char*, size_t)>& sink, const std::function<void()>& reset, uint64_t* total) {
  Got g; DWORD we = 0; bool forceCurl = Env("DGN_UPDATE_FORCE_CURL") == "1";
  if (!forceCurl) { Net n = WinGet(url, sink, total, &we); g.status = n.status; g.cancelled = n.err == "cancelled"; if (n.ok) { g.ok = true; return g; } if (g.cancelled || !IsCertError(we)) return g; }
  reset(); Net c = CurlGet(url, sink); g.ok = c.ok; g.status = c.status; g.cancelled = c.err == "cancelled"; return g;
}

std::string HttpMsg(const Got& g) { if (g.status == 404) return "找不到更新資訊（尚未發佈任何版本）。"; if (g.status >= 400) return "更新伺服器回應異常（" + std::to_string(g.status) + "），請稍後再試。"; return kMsgNet; }
bool VerLess(const std::string& a, const std::string& b, bool& okParse) { int x[4], y[4]; okParse = ::dgn::ParseVersion(a, x) && ::dgn::ParseVersion(b, y); if (!okParse) return false; for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] < y[i]; return false; }
std::string SafeName(const std::string& n) { if (n.empty() || n.find_first_of("/\\:*?\"<>|") != std::string::npos || n.find("..") != std::string::npos) return ""; return n; }
}  // namespace

std::string BaseUrl() { std::string b = Env("DGN_UPDATE_BASE"); if (b.empty()) b = "https://github.com/ziroumobile/Auradesktop/releases/download/latest/"; if (b.back() != '/') b += '/'; return b; }
std::string CurrentVersion() {
  std::string o = Env("DGN_UPDATE_CURRENT"); if (!o.empty()) return o;
#ifdef DG_VERSION
  return DG_VERSION;
#else
  return "";
#endif
}
bool CanUpdate() { int v[4]; return ::dgn::ParseVersion(CurrentVersion(), v); }

Info Check() {
  Info i; std::string body; uint64_t tot = 0;
  Got g = Fetch(BaseUrl() + "latest.json", [&](const char* p, size_t n) { body.append(p, n); return body.size() < (1u << 20); }, [&] { body.clear(); }, &tot);
  if (!g.ok) { i.error = HttpMsg(g); return i; }
  Json j = Json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("version") || !j["version"].is_string()) { i.error = "更新資訊格式不正確。"; return i; }
  i.version = j["version"].get<std::string>(); i.notes = j.value("notes", std::string()); i.sha256 = j.value("sha256", std::string());
  i.file = j.value("file", std::string("Auradesktop.exe")); i.size = j.contains("size") && j["size"].is_number() ? j["size"].get<uint64_t>() : 0;
  bool okp = false; std::string cur = CurrentVersion(); bool cp = false; VerLess(i.version, "0.0", cp);
  if (!cp) { i.error = "更新資訊的版本號不正確。"; return i; }
  if (cur.empty()) { i.error = "無法判斷目前的版本，無法比較更新。"; return i; }
  i.newer = VerLess(cur, i.version, okp);
  if (!okp) { i.error = "無法判斷目前的版本，無法比較更新。"; return i; }
  i.ok = true; return i;
}

bool Sha256File(const std::wstring& path, std::string& hex) {
  std::ifstream f(fs::path(path), std::ios::binary); if (!f) return false;
  BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_HASH_HANDLE h = nullptr; bool ok = false;
  if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0) == 0) {
    std::string buf(1 << 16, 0);
    while (f.read(buf.data(), buf.size()) || f.gcount()) { BCryptHashData(h, (PUCHAR)buf.data(), (ULONG)f.gcount(), 0); if (f.eof()) break; }
    unsigned char d[32]; if (BCryptFinishHash(h, d, 32, 0) == 0) { static const char* hx = "0123456789abcdef"; hex.clear(); for (int k = 0; k < 32; k++) { hex += hx[d[k] >> 4]; hex += hx[d[k] & 15]; } ok = true; }
  }
  if (h) BCryptDestroyHash(h); if (a) BCryptCloseAlgorithmProvider(a, 0); return ok;
}

Result Download(const Info& i, const std::wstring& dataDir, const std::function<void(uint64_t, uint64_t)>& progress, const std::function<bool()>& cancelled) {
  Result r; std::string name = SafeName(i.file);
  if (name.empty() || i.sha256.size() != 64) { r.error = "更新資訊不完整，已取消更新。"; return r; }
  fs::path dir = fs::path(dataDir) / L"_update"; std::error_code ec; fs::remove_all(dir, ec); fs::create_directories(dir, ec);
  fs::path part = dir / L"Auradesktop.exe.part", fin = dir / L"Auradesktop.exe";
  std::ofstream out; uint64_t done = 0, total = i.size; bool wfail = false;
  auto reopen = [&] { if (out.is_open()) out.close(); out.open(part, std::ios::binary | std::ios::trunc); done = 0; };
  reopen(); if (!out) { r.error = "無法寫入暫存資料夾，更新已取消。"; return r; }
  Got g = Fetch(BaseUrl() + name, [&](const char* p, size_t n) {
    if (cancelled && cancelled()) return false; out.write(p, (std::streamsize)n); if (!out) { wfail = true; return false; } done += n; if (progress) progress(done, total); return true; }, reopen, &total);
  out.close();
  if (g.cancelled) { fs::remove(part, ec); r.error = wfail ? "磁碟寫入失敗，更新已取消。" : "已取消下載。"; return r; }
  if (!g.ok) { fs::remove(part, ec); r.error = HttpMsg(g); return r; }
  std::string hx; uint64_t sz = fs::file_size(part, ec);
  bool bad = !Sha256File(part.wstring(), hx) || _stricmp(hx.c_str(), i.sha256.c_str()) != 0 || (i.size && sz != i.size);
  if (!bad) { std::ifstream f(part, std::ios::binary); char mz[2]{}; f.read(mz, 2); bad = mz[0] != 'M' || mz[1] != 'Z'; }
  if (bad) { fs::remove(part, ec); r.error = "下載的更新檔內容不對（可能下載中斷），已取消，請再試一次。"; return r; }
  fs::rename(part, fin, ec); if (ec) { r.error = "無法儲存更新檔。"; return r; }
  if (progress) progress(sz, sz);
  r.ok = true; r.staged = fin.wstring(); return r;
}

void LogLine(const std::wstring& dataDir, const std::string& msg) {
  SYSTEMTIME t; GetLocalTime(&t); char b[64]; snprintf(b, sizeof b, "%04d/%02d/%02d %02d:%02d:%02d.%03d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  std::ofstream f(fs::path(dataDir) / L"update.log", std::ios::binary | std::ios::app); if (f) f << b << "[app] " << msg << "\r\n";
}

bool ApplyAndRestart(const std::wstring& staged, const std::wstring& dataDir, const std::wstring& exePath, const std::wstring& args, std::string& err) {
  fs::path dir = fs::path(dataDir) / L"_update"; std::error_code ec; fs::create_directories(dir, ec);
  fs::path script = dir / L"apply.cmd", log = fs::path(dataDir) / L"update.log";
  const char* lines[] = {
    "@echo off", "set \"LOG=%DG_LOG%\"", "echo %date% %time% apply started >> \"%LOG%\"", "ping -n 3 127.0.0.1 >nul", "set /a n=0",
    ":copy", "copy /y \"%DG_SRC%\" \"%DG_DST%.upd\" >> \"%LOG%\" 2>&1", "if errorlevel 1 goto retry",
    "move /y \"%DG_DST%.upd\" \"%DG_DST%\" >> \"%LOG%\" 2>&1", "if errorlevel 1 goto retry", "echo %date% %time% swapped >> \"%LOG%\"", "goto done",
    ":retry", "set /a n+=1", "if %n% GEQ 40 goto failed", "ping -n 2 127.0.0.1 >nul", "goto copy",
    ":failed", "del \"%DG_DST%.upd\" >nul 2>&1", "echo %date% %time% GAVE UP, old version kept >> \"%LOG%\"",
    ":done", "ping -n 2 127.0.0.1 >nul", "echo %date% %time% launching new build (same user token, no runas) >> \"%LOG%\"", "start \"\" \"%DG_DST%\" %DG_ARGS%", "echo %date% %time% restarted >> \"%LOG%\"", "exit /b 0" };
  { std::ofstream f(script, std::ios::binary); for (auto* l : lines) f << l << "\r\n"; if (!f) { err = "無法建立更新腳本。"; return false; } }
  std::wstring safeArgs; for (wchar_t c : args) if (!wcschr(L"&|<>^%\"", c)) safeArgs += c;
  std::wstring env; { LPWCH e = GetEnvironmentStringsW(); for (LPWCH p = e; *p; p += wcslen(p) + 1) env.append(p, wcslen(p) + 1); FreeEnvironmentStringsW(e); }
  auto add = [&](const wchar_t* k, const std::wstring& v) { env += k; env += L"="; env += v; env.push_back(0); };
  add(L"DG_SRC", staged); add(L"DG_DST", exePath); add(L"DG_LOG", log.wstring()); add(L"DG_ARGS", safeArgs); env.push_back(0);
  std::wstring cmd = L"cmd.exe /d /c \"\"" + script.wstring() + L"\"\""; STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
  std::wstring wd = fs::path(exePath).parent_path().wstring();
  DWORD fl = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT;
  BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, fl | CREATE_BREAKAWAY_FROM_JOB, env.data(), wd.c_str(), &si, &pi);
  if (!ok) ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, fl, env.data(), wd.c_str(), &si, &pi);
  if (!ok) { err = "無法啟動更新程序。"; return false; }
  CloseHandle(pi.hProcess); CloseHandle(pi.hThread); return true;
}
bool ApplyAndRestartSelf(const std::wstring& staged, const std::wstring& dataDir, std::string& err) {
  wchar_t exe[MAX_PATH * 2]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
  std::wstring cl = GetCommandLineW(), args; int n = 0; wchar_t** av = CommandLineToArgvW(cl.c_str(), &n);
  for (int k = 1; k < n; k++) { if (!args.empty()) args += L' '; args += av[k]; } if (av) LocalFree(av);
  return ApplyAndRestart(staged, dataDir, exe, args, err);
}
}  // namespace dgn::update
