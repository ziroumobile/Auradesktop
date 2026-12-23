// Self update: latest.json + one exe from a public GitHub release (tag "latest"). See docs/update.md.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
namespace dgn::update {
struct Info { bool ok = false, newer = false; std::string version, notes, file, sha256, error; uint64_t size = 0; };
struct Result { bool ok = false; std::string error; std::wstring staged; };
std::string BaseUrl();                 // DGN_UPDATE_BASE or the GitHub release URL (always ends with '/')
std::string CurrentVersion();          // "0.1.N" ("" unknown). DGN_UPDATE_CURRENT overrides (tests)
bool CanUpdate();
Info Check();                          // blocking, never throws
Result Download(const Info& i, const std::wstring& dataDir, const std::function<void(uint64_t, uint64_t)>& progress, const std::function<bool()>& cancelled);
// Starts apply.cmd (waits for `exePath` to be unlocked, swaps in `staged`, restarts it with `args`). Does not quit.
bool ApplyAndRestart(const std::wstring& staged, const std::wstring& dataDir, const std::wstring& exePath, const std::wstring& args, std::string& err);
bool ApplyAndRestartSelf(const std::wstring& staged, const std::wstring& dataDir, std::string& err);   // running exe + its own arguments
void LogLine(const std::wstring& dataDir, const std::string& msg);   // appends a timestamped line to <dataDir>\update.log
bool Sha256File(const std::wstring& path, std::string& hex);
}
