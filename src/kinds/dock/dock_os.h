// Everything the Dock needs from Windows, behind one interface so the logic can be tested with fakes.
#pragma once
#include "../../core/api.h"
#include <map>
#include <memory>
#include <optional>
struct IDataObject;
namespace dgn::dock {
struct DropItem { std::string name, target; };                                      // something dropped on the Dock: a file path or shell:AppsFolder\<id>
std::vector<DropItem> DropItemsFrom(::IDataObject* data);                          // shell items of an OLE drag (files and Start-menu apps)
struct RawWin { int64_t h; std::string exe; bool afh; std::string title; bool open = true; };      // one candidate top-level window (already filtered: visible, un-owned, titled, not a tool window, not cloaked, not ours)
struct WinInfo { int64_t h; std::string title; };
struct AppGroup { std::string key, exe, name, title; std::vector<int64_t> hwnds; std::vector<WinInfo> wins; bool open = false; };
struct ShortcutInfo { bool ok = false; std::string target, icon; int iconIndex = 0; std::string aumid; std::string args; };
struct StoreApp { std::string id, name, icon, exe; };
struct ThumbResult { std::map<int64_t, std::string> thumbs; int listed = 0; };      // hwnd -> data URL of the windows that could be captured; listed = windows looked at
struct DockOs {
  virtual ~DockOs() = default;
  virtual uint32_t selfPid() = 0;
  virtual std::vector<RawWin> enumWindows() = 0;                                    // z-order front to back
  virtual void activate(const std::vector<int64_t>& hwnds, bool toggle) = 0;        // winutil.activate
  virtual void closeWindows(const std::vector<int64_t>& hwnds) = 0;                 // SC_CLOSE / WM_CLOSE
  virtual void forceClose(const std::vector<int64_t>& hwnds) = 0;                   // TerminateProcess fallback
  virtual void descriptions(const std::vector<std::string>& exes, std::function<void(std::map<std::string, std::string>)> cb) = 0; // FileDescription, async (cb on the main thread through pump())
  virtual ShortcutInfo readShortcut(const std::string& lnk) = 0;
  virtual bool fileExists(const std::string& path) = 0;
  virtual std::string iconDataUrl(const std::string& src, int index) = 0;           // real icon (<=256px) -> PNG data URL; "" when nothing works
  virtual std::string pngFileDataUrl(const std::string& path) = 0;                  // a Store app's logo file as a data URL
  virtual std::optional<std::vector<std::string>> taskbarPinFiles() = 0;           // full paths of the *.lnk in the taskbar's User Pinned folder; nullopt when unreadable
  virtual std::vector<uint8_t> taskbandBlob() = 0;                                  // HKCU ...\Explorer\Taskband\Favorites
  virtual void queryStoreApps(const std::vector<std::string>& aumids, std::function<void(std::vector<StoreApp>)> cb) = 0; // async
  virtual void launch(const std::string& target) = 0;                               // shell:AppsFolder\..., URL schemes, paths
  virtual void openRecycleBin() = 0;
  virtual void emptyRecycleBin() = 0;
  virtual bool unpinFromTaskbar(const std::string& target) = 0;
  virtual void openDownloads() = 0;
  virtual std::string aumidOfWindow(int64_t) { return {}; }                        // packaged (Store) app id of a window; "" for ordinary programs
  virtual void acceptDrops(HWND, std::function<void(std::vector<DropItem>)>) {}    // OLE drop target on a Dock window (composition-hosted pages get no drops themselves)
  virtual void stopDrops(HWND) {}
  virtual bool peekLive(bool on, int64_t target, int64_t keepOnTop) = 0;           // DwmpActivateLivePreview (dwmapi ordinal 113)
  virtual void captureThumbs(const std::vector<int64_t>& hwnds, std::function<void(ThumbResult)> cb) = 0; // async; may never call back (the controller times out after 6 s)
  virtual POINT cursor() = 0;                                                       // physical px
  virtual bool leftDown() = 0;
  virtual void noteForeground() = 0;                                                // remember the last foreground window that is not ours
  virtual std::string sysRoot() = 0;                                                // C:\Windows
  virtual void pump() = 0;                                                          // run completions queued by worker threads (main thread)
};
std::unique_ptr<DockOs> MakeWindowsDockOs();
}
