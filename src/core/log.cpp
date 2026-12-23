// The debug log: same style as dlog() in the Electron main.js (ISO timestamp + message, appended to Auradesktop-lag.log).
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include "internal.h"

namespace dgn {
std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring r((size_t)n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n); return r;
}
std::string U8(const std::wstring& s) {
  if (s.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr); std::string r((size_t)n, 0);
  WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr); return r;
}
Services& S() { static Services s; return s; }

namespace log {
namespace {
std::string g_path; std::vector<std::string>* g_sink = nullptr; bool g_quiet = false; int g_lag = 0; std::mutex g_mu;
std::string Stamp() {
  using namespace std::chrono;
  auto now = system_clock::now(); auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
  std::time_t t = system_clock::to_time_t(now); std::tm tm{}; gmtime_s(&tm, &t);
  char b[40]; snprintf(b, sizeof b, "%04d-%02d-%02dT%02d:%02d:%02d.%03lldZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (long long)ms);
  return b;
}
}  // namespace
void Init(const std::string& p) { std::lock_guard<std::mutex> g(g_mu); g_path = p; std::error_code ec; std::filesystem::create_directories(std::filesystem::u8path(p).parent_path(), ec); }
const std::string& Path() { return g_path; }
void Capture(std::vector<std::string>* s, bool q) { g_sink = s; g_quiet = q; }
bool LagAllowed() { if (g_quiet || g_lag >= 300) return false; g_lag++; return true; }
void Write(const std::string& msg) {
  std::lock_guard<std::mutex> g(g_mu);
  if (g_sink) g_sink->push_back(msg);
  if (g_path.empty()) return;
  std::ofstream f(std::filesystem::u8path(g_path), std::ios::app | std::ios::binary);
  if (f) f << Stamp() << " " << msg << "\n";
}
}  // namespace log

void Log::d(const std::string& m) { log::Write(m); }
void Log::d(const char* fmt, ...) { char b[1500]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a); log::Write(b); }

static long long NowUs() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
Timed::Timed(const char* n) : n_(n), t0_(NowUs()) {}
Timed::~Timed() { double ms = (NowUs() - t0_) / 1000.0; if (ms > 12 && log::LagAllowed()) Log::d("%s %.0fms", n_, ms); }
}  // namespace dgn
