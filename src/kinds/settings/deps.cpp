#include "deps.h"
#include <shellapi.h>
#include "wallpaper/wallpaper.h"
#include "autostart/autostart.h"
#include "kinds/dock/apps.h"
#include "pagehost.h"
namespace dgn {
static bool Elevated() {
  HANDLE t = nullptr; bool r = false;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) { TOKEN_ELEVATION e{}; DWORD n = 0; if (GetTokenInformation(t, TokenElevation, &e, sizeof e, &n)) r = e.TokenIsElevated != 0; CloseHandle(t); }
  return r;
}
static void LaunchTarget(const std::string& target) {
  if (target.empty()) return;
  std::wstring t = W(target);
  if (target.rfind("shell:AppsFolder\\", 0) == 0) { ShellExecuteW(nullptr, L"open", L"explorer.exe", t.c_str(), nullptr, SW_SHOWNORMAL); return; }
  ShellExecuteW(nullptr, L"open", t.c_str(), nullptr, nullptr, SW_SHOWNORMAL);   // files, folders, lnk, urls and protocols alike
}
Deps& GetDeps() {
  static Deps d = [] {
    Deps x;
    x.wallpaperUrl = [](int64_t id, int w) { return WallpaperService::Instance().GetPictureDataUrl(id, w); };
    x.liveWallpaper = [] { return WallpaperService::Instance().LiveWallpaperActive(); };
    x.setAutostart = [](bool v) { return SetAutostart(v); }; x.getAutostart = [] { return GetAutostart(); };
    x.setRunAsAdmin = [](bool v) { return SetRunAsAdmin(v); }; x.getRunAsAdmin = [] { return GetRunAsAdmin(); };
    x.listApps = [] { Json a = Json::array(); for (auto& e : ListAllApps()) a.push_back({{"name", e.name}, {"target", e.target}, {"icon", e.icon.empty() ? Json() : Json(e.icon)}}); return a; };
    x.isElevated = Elevated;
    x.cursor = [] { POINT p{}; GetCursorPos(&p); return p; };
    x.launch = LaunchTarget;
    return x;
  }();
  return d;
}
}
