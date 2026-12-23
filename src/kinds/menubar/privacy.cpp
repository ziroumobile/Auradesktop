#include "privacy.h"
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <wrl/client.h>
#include <regex>
#include <fstream>
#include <map>
#include <set>
#include <algorithm>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

namespace dgn::s3 {
static const std::wstring BASE = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\";
static int64_t FtToMs(uint64_t ft) { return (int64_t)(ft / 10000ULL) - 11644473600000LL; }
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

std::wstring PrivacyDetector::prettyPackage(const std::wstring& fam) {
  std::wstring n = fam.substr(0, fam.find(L'_'));
  std::vector<std::wstring> parts; size_t i = 0;
  while (true) { size_t j = n.find(L'.', i); parts.push_back(n.substr(i, j == std::wstring::npos ? j : j - i)); if (j == std::wstring::npos) break; i = j + 1; }
  static const std::wregex vendor(L"^(Microsoft|MicrosoftCorporationII|Google|Mozilla|Spotify|Discord)$", std::regex::icase), hash(L"^[0-9][0-9A-Za-z]{5,}$");
  if (parts.size() > 1 && (std::regex_match(parts[0], vendor) || std::regex_match(parts[0], hash))) parts.erase(parts.begin());
  std::wstring j; for (size_t k = 0; k < parts.size(); k++) { if (k) j += L' '; j += parts[k]; }
  std::wstring o; // insert a space between a lower-case letter / digit and an upper-case letter, underscores to spaces
  for (size_t k = 0; k < j.size(); k++) {
    if (k && ((j[k - 1] >= L'a' && j[k - 1] <= L'z') || (j[k - 1] >= L'0' && j[k - 1] <= L'9')) && j[k] >= L'A' && j[k] <= L'Z') o += L' ';
    o += j[k] == L'_' ? L' ' : j[k];
  }
  size_t a = o.find_first_not_of(L" \t"), b = o.find_last_not_of(L" \t");
  o = a == std::wstring::npos ? L"" : o.substr(a, b - a + 1);
  return o.empty() ? fam : o;
}

std::wstring PrivacyDetector::nameOf(const PrivApp& a) {
  if (!a.exe.empty()) {
    std::wstring d = n_.fileDescription(a.exe); if (!d.empty()) return d;
    size_t s = a.exe.find_last_of(L'\\'); std::wstring b = a.exe.substr(s == std::wstring::npos ? 0 : s + 1);
    if (b.size() > 4 && Lower(b.substr(b.size() - 4)) == L".exe") b.resize(b.size() - 4);
    if (!b.empty()) b[0] = (wchar_t)towupper(b[0]);
    return b;
  }
  return prettyPackage(a.id);
}

std::vector<PrivApp> PrivacyDetector::using_(const std::wstring& cap, int64_t bootMs) {
  std::vector<PrivApp> out;
  std::wstring root = BASE + cap;
  auto check = [&](const std::wstring& path, const std::wstring& id, bool np) {
    auto start = r_.qword(path, L"LastUsedTimeStart"), stop = r_.qword(path, L"LastUsedTimeStop");
    if (!start || *start == 0) return;
    if (stop && !(*stop == 0 || *start > *stop)) return;
    int64_t sMs = FtToMs(*start); if (sMs < bootMs) return;       // left over from an earlier session of Windows
    if (Lower(id).find(L"deskglass") != std::wstring::npos || Lower(id).find(L"auradesktop") != std::wstring::npos) return; // our own window thumbnails are not a recording
    if (np) {
      std::wstring exe = id; std::replace(exe.begin(), exe.end(), L'#', L'\\');
      if (exe.size() < 3 || !iswalpha(exe[0]) || exe[1] != L':' || exe[2] != L'\\') return;
      bool ok = false; for (auto c : p_.startsOf(exe)) if (c <= sMs + 5000) { ok = true; break; }
      if (!ok) return;                                               // no such process is running any more: a stale entry
      out.push_back({id, exe, L""});
    } else out.push_back({id, L"", L""});
  };
  for (auto& sub : r_.subKeys(root)) {
    if (sub == L"NonPackaged") { for (auto& s2 : r_.subKeys(root + L"\\NonPackaged")) check(root + L"\\NonPackaged\\" + s2, s2, true); }
    else check(root + L"\\" + sub, sub, false);
  }
  for (auto& a : out) a.name = nameOf(a);
  return out;
}

namespace {
std::wstring ExeNameByPid(DWORD pid) {
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (s == INVALID_HANDLE_VALUE) return L"";
  PROCESSENTRY32W pe{sizeof(pe)};
  std::wstring res;
  for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
    if (pe.th32ProcessID == pid) { res = pe.szExeFile; break; }
  }
  CloseHandle(s);
  return res;
}

std::vector<PrivApp> ActiveWasapiMicApps(INames& names) {
  std::vector<PrivApp> out;
  std::set<std::wstring> seen;
  DWORD selfPid = GetCurrentProcessId();
  ComPtr<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return out;
  ComPtr<IMMDeviceCollection> col;
  if (FAILED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) || !col) return out;
  UINT dc = 0;
  col->GetCount(&dc);
  for (UINT i = 0; i < dc; ++i) {
    ComPtr<IMMDevice> dev;
    if (FAILED(col->Item(i, &dev)) || !dev) continue;
    ComPtr<IAudioSessionManager2> sm;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&sm)) || !sm) continue;
    ComPtr<IAudioSessionEnumerator> se;
    if (FAILED(sm->GetSessionEnumerator(&se)) || !se) continue;
    int sc = 0;
    se->GetCount(&sc);
    for (int j = 0; j < sc; ++j) {
      ComPtr<IAudioSessionControl> c;
      if (FAILED(se->GetSession(j, &c)) || !c) continue;
      ComPtr<IAudioSessionControl2> c2;
      if (FAILED(c.As(&c2)) || !c2) continue;
      AudioSessionState st = AudioSessionStateInactive;
      if (FAILED(c2->GetState(&st)) || st != AudioSessionStateActive) continue;
      DWORD pid = 0;
      c2->GetProcessId(&pid);
      if (pid == 0 || pid == selfPid) continue;
      std::wstring exe;
      HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
      if (h) {
        wchar_t nb[1040]{}; DWORD sz = 520;
        if (QueryFullProcessImageNameW(h, 0, nb, &sz)) exe.assign(nb, sz);
        CloseHandle(h);
      }
      std::wstring id = !exe.empty() ? Lower(exe) : (L"pid:" + std::to_wstring(pid));
      if (id.find(L"deskglass") != std::wstring::npos || id.find(L"auradesktop") != std::wstring::npos || seen.count(id)) continue;
      seen.insert(id);
      std::wstring disp;
      if (!exe.empty()) disp = names.fileDescription(exe);
      if (disp.empty()) {
        std::wstring base = !exe.empty() ? exe.substr(exe.find_last_of(L'\\') + 1) : ExeNameByPid(pid);
        if (base.size() > 4 && Lower(base.substr(base.size() - 4)) == L".exe") base.resize(base.size() - 4);
        if (!base.empty()) base[0] = (wchar_t)towupper(base[0]);
        disp = base.empty() ? (L"PID " + std::to_wstring(pid)) : base;
      }
      out.push_back({id, exe, disp});
    }
  }
  return out;
}

// Fallback when Windows ConsentStore stops updating NonPackaged capture entries: detect active outgoing Discord Go Live screen share
// directly from %APPDATA%\discord\logs\renderer_js.log (requires [startStreamWithSource] -> RTC_CONNECTED on that stream id, and a live Discord.exe).
bool ParseLocalLogTsMs(const std::string& line, int64_t& outMs) {
  if (line.size() < 24 || line[0] != '[') return false;
  int Y = 0, Mo = 0, D = 0, h = 0, m = 0, s = 0, ms = 0;
  if (sscanf_s(line.c_str() + 1, "%4d-%2d-%2d %2d:%2d:%2d.%3d", &Y, &Mo, &D, &h, &m, &s, &ms) != 7) return false;
  SYSTEMTIME loc{}, utc{};
  loc.wYear = (WORD)Y; loc.wMonth = (WORD)Mo; loc.wDay = (WORD)D;
  loc.wHour = (WORD)h; loc.wMinute = (WORD)m; loc.wSecond = (WORD)s; loc.wMilliseconds = (WORD)ms;
  if (!TzSpecificLocalTimeToSystemTime(nullptr, &loc, &utc)) return false;
  FILETIME ft{}; if (!SystemTimeToFileTime(&utc, &ft)) return false;
  uint64_t u = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
  outMs = (int64_t)(u / 10000ULL) - 11644473600000LL;
  return true;
}

bool FindRunningDiscord(std::wstring& exeOut, int64_t& earliestStartMs) {
  exeOut.clear(); earliestStartMs = 0;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W pe{sizeof(pe)};
  bool found = false;
  for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
    if (_wcsicmp(pe.szExeFile, L"Discord.exe") != 0) continue;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
    if (!h) continue;
    FILETIME c{}, e{}, k{}, u{};
    if (GetProcessTimes(h, &c, &e, &k, &u)) {
      int64_t ms = (int64_t)((((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime) / 10000ULL) - 11644473600000LL;
      if (!found || ms < earliestStartMs) earliestStartMs = ms;
    }
    if (exeOut.empty()) {
      wchar_t nb[1040]{}; DWORD sz = 520;
      if (QueryFullProcessImageNameW(h, 0, nb, &sz)) exeOut.assign(nb, sz);
    }
    found = true;
    CloseHandle(h);
  }
  CloseHandle(snap);
  return found;
}

bool ActiveDiscordShareApp(INames& names, PrivApp& outApp) {
  std::wstring exe; int64_t discordStartMs = 0;
  if (!FindRunningDiscord(exe, discordStartMs)) return false;
  wchar_t appdata[MAX_PATH]{};
  if (!GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH)) return false;
  std::wstring logPath = std::wstring(appdata) + L"\\discord\\logs\\renderer_js.log";
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExW(logPath.c_str(), GetFileExInfoStandard, &fad)) return false;
  uint64_t fsize = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
  uint64_t mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) | fad.ftLastWriteTime.dwLowDateTime;

  static uint64_t s_lastSize = 0, s_lastMtime = 0;
  static bool s_cachedActive = false;
  static int64_t s_cachedStartMs = 0;
  if (fsize != s_lastSize || mtime != s_lastMtime) {
    s_lastSize = fsize; s_lastMtime = mtime;
    s_cachedActive = false; s_cachedStartMs = 0;
    HANDLE hf = CreateFileW(logPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf != INVALID_HANDLE_VALUE) {
      const uint64_t kTail = 262144;
      LARGE_INTEGER li{}; li.QuadPart = (LONGLONG)(fsize > kTail ? fsize - kTail : 0);
      SetFilePointerEx(hf, li, nullptr, FILE_BEGIN);
      std::string buf((size_t)(fsize - (uint64_t)li.QuadPart), '\0');
      DWORD rd = 0;
      if (!buf.empty() && ReadFile(hf, buf.data(), (DWORD)buf.size(), &rd, nullptr)) {
        buf.resize(rd);
        int64_t pendingMs = 0, activeMs = 0;
        std::string myStreamId;
        bool active = false;
        size_t pos = 0;
        while (pos < buf.size()) {
          size_t nl = buf.find('\n', pos);
          std::string line = buf.substr(pos, nl == std::string::npos ? buf.size() - pos : nl - pos);
          pos = nl == std::string::npos ? buf.size() : nl + 1;
          int64_t tsMs = 0;
          if (!ParseLocalLogTsMs(line, tsMs)) continue;
          if (line.find("[GatewaySocket] [CONNECT]") != std::string::npos) {
            pendingMs = 0; active = false; activeMs = 0; myStreamId.clear();
            continue;
          }
          if (line.find("[startStreamWithSource]") != std::string::npos) {
            pendingMs = tsMs;
            active = true;
            activeMs = tsMs;
            myStreamId.clear();
            continue;
          }
          size_t rc = line.find("[RTCConnection(");
          if (rc != std::string::npos) {
            size_t st = line.find(", stream)]", rc);
            if (st != std::string::npos) {
              std::string id = line.substr(rc + 15, st - (rc + 15));
              bool isConnected = (line.find("=> RTC_CONNECTED") != std::string::npos);
              bool isStopped = (line.find("=> DISCONNECTED") != std::string::npos ||
                                line.find("=> RTC_DISCONNECTED") != std::string::npos ||
                                line.find("Destroy RTCConnection") != std::string::npos);
              if (pendingMs > 0 && tsMs >= pendingMs && tsMs - pendingMs <= 25000 &&
                  (isConnected || line.find("=> CONNECTING") != std::string::npos || line.find("=> AUTHENTICATING") != std::string::npos)) {
                myStreamId = id;
                active = true;
                activeMs = pendingMs;
                pendingMs = 0;
              } else if (isStopped && (myStreamId.empty() || id == myStreamId)) {
                active = false;
                pendingMs = 0;
                activeMs = 0;
                myStreamId.clear();
              }
            }
          }
        }
        s_cachedActive = active;
        s_cachedStartMs = activeMs;
      }
      CloseHandle(hf);
    }
  }
  if (!s_cachedActive || s_cachedStartMs < discordStartMs - 5000) return false;
  std::wstring disp = !exe.empty() ? names.fileDescription(exe) : L"";
  if (disp.empty()) disp = L"Discord";
  outApp = { !exe.empty() ? Lower(exe) : L"discord", exe, disp };
  return true;
}
}  // namespace

PrivSnapshot PrivacyDetector::snapshot(int64_t nowMs, double uptimeSec) {
  int64_t bootMs = nowMs - (int64_t)(uptimeSec * 1000) - 60000;
  PrivSnapshot s;
  try {
    s.mic = using_(L"microphone", bootMs);
    if (&r_ == &RealReg()) {
      std::set<std::wstring> have;
      for (auto& a : s.mic) have.insert(Lower(!a.exe.empty() ? a.exe : a.id));
      for (auto& a : ActiveWasapiMicApps(n_)) {
        std::wstring k = Lower(!a.exe.empty() ? a.exe : a.id);
        if (!have.count(k)) { have.insert(k); s.mic.push_back(std::move(a)); }
      }
    }
    s.cam = using_(L"webcam", bootMs);
    s.scr = using_(L"graphicsCaptureProgrammatic", bootMs);
    for (auto& a : using_(L"graphicsCaptureWithoutBorder", bootMs)) s.scr.push_back(a);
    {
      std::set<std::wstring> seenScr;
      std::vector<PrivApp> dedup;
      for (auto& a : s.scr) {
        std::wstring k = Lower(!a.exe.empty() ? a.exe : a.id);
        if (seenScr.insert(k).second) dedup.push_back(std::move(a));
      }
      if (&r_ == &RealReg()) {
        PrivApp ds;
        if (ActiveDiscordShareApp(n_, ds)) {
          std::wstring k = Lower(!ds.exe.empty() ? ds.exe : ds.id);
          if (seenScr.insert(k).second) dedup.push_back(std::move(ds));
        }
      }
      s.scr = std::move(dedup);
    }
    static const wchar_t* kShare[] = {
      L"discord", L"teams", L"zoom", L"slack", L"line", L"wechat", L"telegram",
      L"skype", L"webex", L"anydesk", L"parsec", L"rustdesk", L"teamviewer",
      L"chrome", L"msedge", L"brave", L"firefox", L"opera", L"vivaldi",
      L"meet", L"sunshine", L"moonlight"
    };
    static const wchar_t* kRec[] = {
      L"obs", L"bandicam", L"sharex", L"camtasia", L"gamebar", L"screenclip",
      L"snippingtool", L"nvcontainer", L"shadowplay", L"geforce", L"amddvr",
      L"radeon", L"fraps", L"streamlabs", L"ffmpeg", L"screenrecord", L"recorder"
    };
    for (auto& a : s.scr) {
      std::wstring hay = Lower(a.id + L" " + a.exe + L" " + a.name);
      bool isShare = false, isRec = false;
      for (auto* k : kRec) if (hay.find(k) != std::wstring::npos) { isRec = true; break; }
      if (!isRec) for (auto* k : kShare) if (hay.find(k) != std::wstring::npos) { isShare = true; break; }
      if (isShare) s.share.push_back(a);
      else s.rec.push_back(a);
    }
  } catch (...) {}
  return s;
}

// ---------------- real implementations
namespace {
struct Reg : IRegReader {
  std::vector<std::wstring> subKeys(const std::wstring& p) override {
    std::vector<std::wstring> out; HKEY h;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, p.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return out;
    wchar_t buf[512];
    for (DWORD i = 0; i < 4000; i++) { DWORD n = 512; if (RegEnumKeyExW(h, i, buf, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break; out.emplace_back(buf, n); }
    RegCloseKey(h); return out;
  }
  std::optional<uint64_t> qword(const std::wstring& p, const std::wstring& name) override {
    HKEY h; if (RegOpenKeyExW(HKEY_CURRENT_USER, p.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return std::nullopt;
    uint64_t v = 0; DWORD t = 0, n = 8; LONG r = RegQueryValueExW(h, name.c_str(), nullptr, &t, (LPBYTE)&v, &n); RegCloseKey(h);
    if (r != ERROR_SUCCESS || n < 8) return std::nullopt; return v;
  }
};
struct Procs : IProcs {
  std::vector<int64_t> startsOf(const std::wstring& exe) override {
    std::vector<int64_t> res; std::wstring want = Lower(exe), base = want.substr(want.find_last_of(L'\\') + 1);
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (s == INVALID_HANDLE_VALUE) return res;
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
      if (Lower(pe.szExeFile) != base) continue;
      HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID); if (!h) continue;
      wchar_t nb[1040]; DWORD sz = 520;
      if (QueryFullProcessImageNameW(h, 0, nb, &sz) && Lower(std::wstring(nb, sz)) == want) {
        FILETIME c, e, k, u; if (GetProcessTimes(h, &c, &e, &k, &u)) res.push_back(FtToMs(((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime));
      }
      CloseHandle(h);
    }
    CloseHandle(s); return res;
  }
};
struct Names : INames {
  std::map<std::wstring, std::wstring> cache;
  std::wstring fileDescription(const std::wstring& exe) override {
    auto it = cache.find(exe); if (it != cache.end()) return it->second;
    std::wstring d; DWORD h = 0, sz = GetFileVersionInfoSizeW(exe.c_str(), &h);
    if (sz > 0) {
      std::vector<char> data(sz);
      if (GetFileVersionInfoW(exe.c_str(), 0, sz, data.data())) {
        std::vector<std::wstring> langs; void* p = nullptr; UINT l = 0;
        if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &p, &l) && l >= 4) { wchar_t b[16]; swprintf_s(b, L"%04x%04x", ((WORD*)p)[0], ((WORD*)p)[1]); langs.push_back(b); }
        langs.push_back(L"040904b0"); langs.push_back(L"040904e4");
        for (auto& lc : langs) {
          void* q = nullptr; UINT ql = 0;
          if (VerQueryValueW(data.data(), (L"\\StringFileInfo\\" + lc + L"\\FileDescription").c_str(), &q, &ql) && ql > 1) {
            d.assign((wchar_t*)q, ql - 1); while (!d.empty() && iswspace(d.back())) d.pop_back(); size_t a = d.find_first_not_of(L" \t"); d = a == std::wstring::npos ? L"" : d.substr(a);
            if (!d.empty()) break;
          }
        }
      }
    }
    cache[exe] = d; return d;
  }
};
}
IRegReader& RealReg() { static Reg r; return r; }
IProcs& RealProcs() { static Procs p; return p; }
INames& RealNames() { static Names n; return n; }
int64_t NowMs() { FILETIME f; GetSystemTimeAsFileTime(&f); return FtToMs(((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime); }
double UptimeSec() { return (double)GetTickCount64() / 1000.0; }
}  // namespace dgn::s3
