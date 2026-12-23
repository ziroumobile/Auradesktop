// Minimal test harness for Step 4 selftest (records PASS/FAIL, writes results.json).
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace h4 {
struct CaseResult {
  int n = 0;
  std::string item;
  bool pass = false;
  std::string evidence;
};

struct Runner {
  std::vector<CaseResult> results;
  std::string currentEvidence;
  int fails = 0;

  void ev(const std::string& s) {
    if (!currentEvidence.empty()) currentEvidence += "; ";
    currentEvidence += s;
  }

  void run(const std::string& name, const std::function<void()>& fn) {
    CaseResult r;
    r.n = (int)results.size() + 1;
    r.item = name;
    currentEvidence.clear();
    try {
      fn();
      r.pass = true;
    } catch (const std::exception& e) {
      r.pass = false;
      ev(std::string("FAIL: ") + e.what());
      fails++;
    } catch (...) {
      r.pass = false;
      ev("FAIL: unknown exception");
      fails++;
    }
    r.evidence = currentEvidence;
    printf("[%s] %2d. %s%s%s\n", r.pass ? "PASS" : "FAIL", r.n, r.item.c_str(),
           r.evidence.empty() ? "" : "  -- ", r.evidence.c_str());
    fflush(stdout);
    results.push_back(std::move(r));
  }

  static std::string JsonEsc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
      switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
          if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
          } else {
            o += (char)c;
          }
      }
    }
    return o;
  }

  void writeJson(const std::wstring& path) const {
    size_t p = path.find_last_of(L"\\/");
    if (p != std::wstring::npos) {
      std::wstring dir = path.substr(0, p);
      for (size_t i = 0; i < dir.size(); i++) {
        if (dir[i] == L'\\' || dir[i] == L'/') {
          if (i > 2) CreateDirectoryW(dir.substr(0, i).c_str(), nullptr);
        }
      }
      CreateDirectoryW(dir.c_str(), nullptr);
    }
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << "[\n";
    for (size_t i = 0; i < results.size(); i++) {
      const auto& r = results[i];
      f << "  {\"n\":" << r.n
        << ",\"item\":\"" << JsonEsc(r.item)
        << "\",\"pass\":" << (r.pass ? "true" : "false")
        << ",\"evidence\":\"" << JsonEsc(r.evidence) << "\"}"
        << (i + 1 < results.size() ? "," : "") << "\n";
    }
    f << "]\n";
  }
};

inline void EnsureDir(const std::wstring& path) {
  for (size_t i = 0; i < path.size(); i++) {
    if ((path[i] == L'\\' || path[i] == L'/') && i > 2) {
      CreateDirectoryW(path.substr(0, i).c_str(), nullptr);
    }
  }
  CreateDirectoryW(path.c_str(), nullptr);
}

inline std::string U8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}

inline std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}

inline void PumpMessages(DWORD ms) {
  DWORD end = GetTickCount() + ms;
  MSG msg;
  for (;;) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if ((int)(GetTickCount() - end) >= 0) break;
    MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
  }
}

#define CHECK(cond) do { if (!(cond)) throw std::runtime_error(std::string("check failed: ") + #cond + " (line " + std::to_string(__LINE__) + ")"); } while (0)
#define CHECK_NEAR(a, b, eps) do { double _a = (double)(a), _b = (double)(b); if (std::abs(_a - _b) > (eps)) { char _buf[160]; snprintf(_buf, sizeof _buf, "%s (%.4f) != %s (%.4f)", #a, _a, #b, _b); throw std::runtime_error(_buf); } } while (0)
}  // namespace h4
