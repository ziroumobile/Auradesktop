// Step 6: autostart + run-as-admin. Port of the autostart / admin section of D:\deskglass src\main.js.
//
// Semantics (same as Electron):
//  * Normal mode: autostart = HKCU\...\Run value "Auradesktop" = "<exe>" --hidden.
//  * Run-as-admin mode: a Task Scheduler task "Auradesktop" (RunLevel highest, interactive token, no time limit,
//    IgnoreNew) exists. Windows shows the UAC prompt once (when the task is created/removed from a non-elevated
//    process); later launches through `schtasks /run` are silent. Autostart in this mode = the task has a LogonTrigger
//    (the Run value is removed so the app does not start twice).
//  * GetAutostart() is derived from the system state (task LogonTrigger if the task exists, else the Run value), so
//    there is no config copy to go stale. Everything is idempotent and reversible.
//  * Task / value names differ from Electron's ("DeskGlass") so both apps can coexist during comparison.
// All process spawns use CREATE_NO_WINDOW; the exe path is the running exe (GetModuleFileName), nothing hardcoded.
#pragma once
#include <string>

namespace dgn {

namespace autostart {
// The system operations behind the API. Real = registry + schtasks.exe; tests use a fake.
struct Backend {
  virtual ~Backend() = default;
  virtual bool RunKeyGet() = 0;
  virtual bool RunKeySet(bool on) = 0;       // writes/deletes the value; true if the end state is as asked
  virtual bool TaskExists() = 0;
  virtual bool TaskHasLogon() = 0;
  virtual bool TaskCreate(bool logonTrigger) = 0;   // create or replace
  virtual bool TaskDelete() = 0;                    // true if the task is gone afterwards
  virtual bool TaskRun() = 0;
  virtual bool Elevated() = 0;
  virtual bool TaskIsLegacy() { return false; }     // only the pre-rename task exists
  virtual void MigrateLegacy() {}                   // rewrites pre-rename entries under the new names
};

// Names used before the rename to Auradesktop: read, then replaced or removed.
inline constexpr const wchar_t* kLegacyName = L"DeskGlassNative";

struct RealOptions {
  std::wstring taskName = L"Auradesktop";
  std::wstring runKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
  std::wstring runValueName = L"Auradesktop";
  std::wstring exePath;        // empty = the running exe
  bool highest = true;         // RunLevel HighestAvailable (needs elevation to create); tests use false
  std::wstring legacyTaskName = kLegacyName;       // empty = no legacy handling
  std::wstring legacyRunValueName = kLegacyName;
};
Backend* MakeRealBackend(const RealOptions& o);   // caller owns
void SetBackend(Backend* b);                      // not owned; nullptr restores the default real backend
Backend& Current();

enum class Relaunch { None, ViaTask, Plain };
Relaunch TakeRelaunch();                          // what SetRunAsAdmin asked for (cleared on read)
// Starts the new instance: ViaTask = schtasks /run (elevated copy), Plain = explorer.exe <exe> (not elevated).
// The caller then releases its single-instance mutex and quits (Electron: 300 ms later). Returns spawn success.
bool PerformRelaunch(Relaunch r);
}  // namespace autostart

bool SetAutostart(bool on);
bool GetAutostart();
// on=true: create the highest-privilege task (keeping the autostart state), drop the Run value; if this process is
// not elevated, a relaunch via the task is requested (TakeRelaunch). on=false: delete the task, restore the Run
// value if autostart was on; if elevated, a plain relaunch is requested. false = failed (e.g. UAC refused).
bool SetRunAsAdmin(bool on);
bool GetRunAsAdmin();                              // the task exists
bool IsElevated();
// Command line for the Run value / task action: "<exe>" --hidden
std::wstring AutostartCommandLine();

}  // namespace dgn
