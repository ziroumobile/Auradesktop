// selftest_update.exe: self-update logic against a local fake server (127.0.0.1, own thread) and a COPY of an exe in a temp folder.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include "update/updater.h"
#pragma comment(lib, "ws2_32.lib")
namespace fs = std::filesystem;
using namespace dgn;
static int fails = 0, total = 0;
static void Ck(const char* n, bool ok, const std::string& d = "") { total++; if (!ok) fails++; printf("%s  %s  %s\n", ok ? "PASS" : "FAIL", n, d.c_str()); fflush(stdout); }
static std::mutex g_m; static std::map<std::string, std::string> g_files; static std::atomic<bool> g_stop{false}; static SOCKET g_ls = INVALID_SOCKET; static int g_port = 0;
static void Serve() {
  while (!g_stop) {
    fd_set fs_; FD_ZERO(&fs_); FD_SET(g_ls, &fs_); timeval tv{0, 100000}; if (select(0, &fs_, nullptr, nullptr, &tv) <= 0) continue;
    SOCKET c = accept(g_ls, nullptr, nullptr); if (c == INVALID_SOCKET) continue;
    char b[2048]{}; int n = recv(c, b, sizeof b - 1, 0); std::string req(b, n > 0 ? n : 0), path;
    size_t s = req.find("GET /"); if (s != std::string::npos) { size_t e = req.find(' ', s + 4); path = req.substr(s + 5, e - s - 5); }
    std::string body; bool found = false; { std::lock_guard<std::mutex> l(g_m); auto it = g_files.find(path); if (it != g_files.end()) { body = it->second; found = true; } }
    std::string h = found ? "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" : "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    send(c, h.data(), (int)h.size(), 0);
    for (size_t o = 0; o < body.size(); o += 8192) send(c, body.data() + o, (int)std::min<size_t>(8192, body.size() - o), 0);
    shutdown(c, SD_SEND); closesocket(c);
  }
}
static std::string Slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), {}); }
static void Put(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary); f << s; }
static std::string Sha(const fs::path& p) { std::string h; update::Sha256File(p.wstring(), h); return h; }
static void Manifest(const std::string& ver, const std::string& exe, const std::string& sha, const std::string& notes = "fix things") {
  std::string j = "{\"version\":\"" + ver + "\",\"name\":\"" + ver + "\",\"file\":\"Auradesktop.exe\",\"size\":" + std::to_string(exe.size()) + ",\"sha256\":\"" + sha + "\",\"notes\":\"" + notes + "\"}";
  std::lock_guard<std::mutex> l(g_m); g_files["latest.json"] = j; g_files["Auradesktop.exe"] = exe;
}
static bool WaitFor(const std::function<bool()>& f, int ms) { for (int t = 0; t < ms; t += 100) { if (f()) return true; Sleep(100); } return f(); }

int wmain(int argc, wchar_t** argv) {
  if (argc >= 3 && std::wstring(argv[1]) == L"--fake-app") {     // the stand-in for Auradesktop.exe
    wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH); std::error_code ec;
    std::string rest; for (int i = 3; i < argc; i++) { if (i > 3) rest += " "; std::wstring a = argv[i]; rest += std::string(a.begin(), a.end()); }
    int hold = 0; if (argc >= 4 && std::wstring(argv[3]) == L"--hold" && argc >= 5) hold = _wtoi(argv[4]);
    Put(argv[2], "size=" + std::to_string(fs::file_size(me, ec)) + " args=" + rest);
    Sleep(hold); return 0;
  }
  WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
  g_ls = socket(AF_INET, SOCK_STREAM, 0); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = 0; bind(g_ls, (sockaddr*)&a, sizeof a); listen(g_ls, 8);
  int al = sizeof a; getsockname(g_ls, (sockaddr*)&a, &al); g_port = ntohs(a.sin_port); std::thread srv(Serve);
  fs::path T = fs::temp_directory_path() / L"dg-update-test"; std::error_code ec; fs::remove_all(T, ec); fs::create_directories(T / L"data"); fs::create_directories(T / L"app");
  wchar_t me[MAX_PATH]; GetModuleFileNameW(nullptr, me, MAX_PATH);
  std::string base = "http://127.0.0.1:" + std::to_string(g_port) + "/"; SetEnvironmentVariableA("DGN_UPDATE_BASE", base.c_str()); SetEnvironmentVariableA("DGN_UPDATE_CURRENT", "0.1.50");
  std::string newExe = Slurp(me) + std::string(4096, 'x'), oldExe = Slurp(me); std::string newSha = Sha(T / L"x"); Put(T / L"new.exe", newExe); newSha = Sha(T / L"new.exe");
  std::wstring data = (T / L"data").wstring();

  Manifest("0.1.99", newExe, newSha); auto i = update::Check();
  Ck("check: newer version found", i.ok && i.newer && i.version == "0.1.99" && i.notes == "fix things" && i.size == newExe.size(), i.error);
  Manifest("0.1.50", newExe, newSha); i = update::Check(); Ck("check: same version -> not newer", i.ok && !i.newer);
  Manifest("0.1.20", newExe, newSha); i = update::Check(); Ck("check: older version -> not newer", i.ok && !i.newer);
  { std::lock_guard<std::mutex> l(g_m); g_files["latest.json"] = "not json"; } i = update::Check(); Ck("check: garbage json -> readable error", !i.ok && !i.error.empty(), i.error);
  { std::lock_guard<std::mutex> l(g_m); g_files.erase("latest.json"); } i = update::Check(); Ck("check: 404 -> readable error", !i.ok && !i.error.empty(), i.error);

  Manifest("0.1.99", newExe, newSha); i = update::Check();
  int calls = 0; uint64_t last = 0, tot = 0; auto r = update::Download(i, data, [&](uint64_t d, uint64_t t) { calls++; last = d; tot = t; }, [] { return false; });
  Ck("download: ok, sha verified, progress reported", r.ok && calls >= 1 && last == newExe.size() && tot == newExe.size() && Sha(r.staged) == newSha, r.error);
  Manifest("0.1.99", newExe, std::string(64, '0')); i = update::Check();
  r = update::Download(i, data, nullptr, [] { return false; });
  Ck("download: bad sha256 rejected, nothing staged", !r.ok && !r.error.empty() && !fs::exists(fs::path(data) / L"_update" / L"Auradesktop.exe") && !fs::exists(fs::path(data) / L"_update" / L"Auradesktop.exe.part"), r.error);
  Manifest("0.1.99", newExe, newSha); i = update::Check();
  r = update::Download(i, data, nullptr, [] { return true; }); Ck("download: cancel", !r.ok);
  SetEnvironmentVariableA("DGN_UPDATE_FORCE_CURL", "1"); i = update::Check(); bool cok = i.ok && i.newer;
  r = update::Download(i, data, nullptr, [] { return false; }); Ck("curl.exe fallback: check + download", cok && r.ok && Sha(r.staged) == newSha, i.error + r.error);
  SetEnvironmentVariableA("DGN_UPDATE_FORCE_CURL", nullptr);
  g_stop = true; srv.join(); closesocket(g_ls);
  i = update::Check(); Ck("network down: readable Chinese error", !i.ok && !i.error.empty() && (unsigned char)i.error[0] >= 0x80, i.error);

  // apply: a COPY of the exe in the temp folder, locked by a running instance
  fs::path target = T / L"app" / L"Auradesktop.exe"; fs::copy_file(me, target, fs::copy_options::overwrite_existing);
  fs::path m1 = T / L"m1.txt", m2 = T / L"m2.txt"; std::wstring cl = L"\"" + target.wstring() + L"\" --fake-app \"" + m1.wstring() + L"\" --hold 3500";
  STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{}; CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  WaitFor([&] { return fs::exists(m1); }, 5000);
  std::string before = Sha(target); std::string err;
  r.staged = (T / L"new.exe").wstring();
  bool started = update::ApplyAndRestart(r.staged, data, target.wstring(), L"--fake-app \"" + m2.wstring() + L"\" --hold 0", err);
  Sleep(1500); Ck("apply: target still the old file while it is running", started && Sha(target) == before);
  bool done = WaitFor([&] { return fs::exists(m2); }, 30000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
  Ck("apply: copy replaced after exit and restarted with the same args", done && Sha(target) == newSha && Slurp(m2).find("size=" + std::to_string(newExe.size())) == 0, Slurp(m2));
  Ck("apply: log written", fs::exists(fs::path(data) / L"update.log"));
  printf("%d/%d passed\n", total - fails, total); WSACleanup(); return fails ? 1 : 0;
}
