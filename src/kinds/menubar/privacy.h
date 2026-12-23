// Who is using the microphone / camera / screen capture right now (port of privacy.js): Windows' privacy log in
// HKCU\...\CapabilityAccessManager\ConsentStore, LastUsedTimeStop == 0 means in use. Entries left "in use" by a crash are ignored:
// an entry counts only if it started after this boot and (for a plain exe) a process of that exe started before it is still running.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dgn::s3 {
struct IRegReader {
  virtual ~IRegReader() = default;
  virtual std::vector<std::wstring> subKeys(const std::wstring& pathUnderHkcu) = 0;
  virtual std::optional<uint64_t> qword(const std::wstring& pathUnderHkcu, const std::wstring& name) = 0;  // nullopt: missing / short
};
struct IProcs {
  virtual ~IProcs() = default;
  virtual std::vector<int64_t> startsOf(const std::wstring& exePath) = 0;  // creation times (ms since epoch) of running processes whose image is exactly exePath
};
struct INames {
  virtual ~INames() = default;
  virtual std::wstring fileDescription(const std::wstring& exe) = 0;
};
struct PrivApp { std::wstring id, exe, name; };  // exe empty for a packaged app
struct PrivSnapshot { std::vector<PrivApp> mic, cam, scr, share, rec; };

class PrivacyDetector {
 public:
  PrivacyDetector(IRegReader& r, IProcs& p, INames& n) : r_(r), p_(p), n_(n) {}
  PrivSnapshot snapshot(int64_t nowMs, double uptimeSec);
  std::vector<PrivApp> using_(const std::wstring& cap, int64_t bootMs);
  static std::wstring prettyPackage(const std::wstring& family);
 private:
  std::wstring nameOf(const PrivApp& a);
  IRegReader& r_; IProcs& p_; INames& n_;
};

// real Windows implementations
IRegReader& RealReg();
IProcs& RealProcs();
INames& RealNames();
int64_t NowMs();         // ms since the unix epoch
double UptimeSec();
}  // namespace dgn::s3
