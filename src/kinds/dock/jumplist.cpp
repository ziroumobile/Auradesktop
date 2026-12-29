#include "jumplist.h"
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <propkey.h>
#include <propsys.h>
#include <objbase.h>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

namespace fs = std::filesystem;
namespace dgn {
namespace {

std::wstring ToW(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
std::string ToU8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
std::wstring UpperW(std::wstring w) {
  if (!w.empty()) CharUpperBuffW(w.data(), (DWORD)w.size());
  return w;
}
std::wstring LowerW(std::wstring w) {
  if (!w.empty()) CharLowerBuffW(w.data(), (DWORD)w.size());
  return w;
}

// Windows Shell AppID CRC-64 (used for .customDestinations-ms / .automaticDestinations-ms filenames)
std::wstring AppIdHashHex(const std::wstring& appId) {
  static uint64_t tbl[256];
  static bool init = false;
  if (!init) {
    constexpr uint64_t poly = 0x92C64265D32139A4ULL;
    for (uint64_t i = 0; i < 256; i++) {
      uint64_t v = i;
      for (int j = 0; j < 8; j++) v = (v & 1) ? ((v >> 1) ^ poly) : (v >> 1);
      tbl[i] = v;
    }
    init = true;
  }
  const std::wstring u = UpperW(appId);
  const auto* bytes = reinterpret_cast<const uint8_t*>(u.data());
  const size_t len = u.size() * sizeof(wchar_t);
  uint64_t crc = 0xFFFFFFFFFFFFFFFFULL;
  for (size_t i = 0; i < len; i++) crc = (crc >> 8) ^ tbl[(crc ^ bytes[i]) & 0xFF];
  wchar_t buf[20];
  wsprintfW(buf, L"%I64x", crc);
  return buf;
}
std::wstring AppIdHashHexPadded(const std::wstring& appId) {
  std::wstring h = AppIdHashHex(appId);
  if (h.size() < 16) h.insert(0, 16 - h.size(), L'0');
  return h;
}

std::wstring RecentDir(const wchar_t* sub) {
  PWSTR p = nullptr;
  std::wstring out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Recent, 0, nullptr, &p)) && p) {
    out = std::wstring(p) + L"\\" + sub + L"\\";
    CoTaskMemFree(p);
  }
  return out;
}

std::string TitleOfLink(IShellLinkW* link, const std::wstring& target) {
  std::wstring title;
  IPropertyStore* ps = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&ps))) && ps) {
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(ps->GetValue(PKEY_Title, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal && pv.pwszVal[0])
      title = pv.pwszVal;
    PropVariantClear(&pv);
    ps->Release();
  }
  if (title.empty()) {
    wchar_t desc[512] = L"";
    if (SUCCEEDED(link->GetDescription(desc, 512)) && desc[0]) title = desc;
  }
  if (title.empty() && !target.empty()) {
    title = fs::path(target).filename().wstring();
    if (title.empty()) title = target;
  }
  // Strip trailing whitespace/newlines
  while (!title.empty() && (title.back() == L' ' || title.back() == L'\r' || title.back() == L'\n' || title.back() == L'\t'))
    title.pop_back();
  return ToU8(title);
}

bool ExtractLink(IStream* st, bool isTask, JumpItem& out) {
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
    return false;
  IPersistStream* persist = nullptr;
  bool ok = false;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))) && persist) {
    if (SUCCEEDED(persist->Load(st))) {
      wchar_t path[MAX_PATH * 2] = L"";
      wchar_t args[1024] = L"";
      wchar_t wd[MAX_PATH * 2] = L"";
      link->GetPath(path, MAX_PATH * 2, nullptr, SLGP_RAWPATH);
      link->GetArguments(args, 1024);
      link->GetWorkingDirectory(wd, MAX_PATH * 2);
      std::wstring target = path;
      if (target.empty()) {
        // Virtual shell item (e.g. URL / Explorer folder)
        PIDLIST_ABSOLUTE pidl = nullptr;
        if (SUCCEEDED(link->GetIDList(&pidl)) && pidl) {
          PWSTR name = nullptr;
          if (SUCCEEDED(SHGetNameFromIDList(pidl, SIGDN_DESKTOPABSOLUTEPARSING, &name)) && name) {
            target = name;
            CoTaskMemFree(name);
          }
          CoTaskMemFree(pidl);
        }
      }
      const std::string title = TitleOfLink(link, target);
      const bool allDigits = !title.empty() && std::all_of(title.begin(), title.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
      const bool junkTitle = title.empty() || allDigits || title[0] == '?' || title.find("token=") != std::string::npos || title.find("app_id=") != std::string::npos || title.find("native_sso") != std::string::npos || title.find("login?") != std::string::npos || title.find(".php?") != std::string::npos || title.find("%3A%2F%2F") != std::string::npos || title.find("%3a%2f%2f") != std::string::npos || title.find("http://") == 0 || title.find("https://") == 0;
      if (!junkTitle && !target.empty()) {
        out.title = title;
        out.target = ToU8(target);
        out.args = ToU8(args);
        out.workDir = ToU8(wd);
        out.isTask = isTask;
        ok = true;
      }
    }
    persist->Release();
  }
  link->Release();
  return ok;
}

bool ReadU32(const std::vector<uint8_t>& buf, size_t& pos, uint32_t& v) {
  if (pos + 4 > buf.size()) return false;
  memcpy(&v, buf.data() + pos, 4);
  pos += 4;
  return true;
}

void ParseCustomDestinations(const std::wstring& filePath, int maxItems, std::vector<JumpItem>& out, std::set<std::string>& seen) {
  std::ifstream f(fs::path(filePath), std::ios::binary);
  if (!f) return;
  std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (buf.size() < 12) return;
  size_t pos = 0;
  uint32_t ver = 0, catCount = 0, reserved = 0;
  if (!ReadU32(buf, pos, ver) || !ReadU32(buf, pos, catCount) || !ReadU32(buf, pos, reserved)) return;
  if (catCount > 32) return;

  std::vector<JumpItem> customItems;
  for (uint32_t c = 0; c < catCount; c++) {
    uint32_t catType = 0;
    if (!ReadU32(buf, pos, catType)) break;
    uint32_t itemCount = 0;
    if (catType == 0) {
      // Custom named category
      uint16_t nameLen = 0;
      if (pos + 2 > buf.size()) break;
      memcpy(&nameLen, buf.data() + pos, 2);
      pos += 2;
      if (pos + (size_t)nameLen * 2 > buf.size()) break;
      pos += (size_t)nameLen * 2;
      if (!ReadU32(buf, pos, itemCount)) break;
    } else if (catType == 1) {
      // Known category (Frequent / Recent) — no inline items
      uint32_t knownId = 0;
      if (!ReadU32(buf, pos, knownId)) break;
    } else if (catType == 2) {
      // Tasks
      if (!ReadU32(buf, pos, itemCount)) break;
    } else {
      break;
    }

    if (itemCount > 64) break;
    for (uint32_t i = 0; i < itemCount; i++) {
      if (pos + 16 > buf.size()) return;
      CLSID clsid{};
      memcpy(&clsid, buf.data() + pos, 16);
      pos += 16;
      if (!IsEqualCLSID(clsid, CLSID_ShellLink)) return;

      IStream* mem = SHCreateMemStream(buf.data() + pos, (UINT)(buf.size() - pos));
      if (!mem) return;
      JumpItem item;
      const bool ok = ExtractLink(mem, catType == 2, item);
      LARGE_INTEGER zero{};
      ULARGE_INTEGER cur{};
      mem->Seek(zero, STREAM_SEEK_CUR, &cur);
      mem->Release();
      pos += (size_t)cur.QuadPart;

      if (ok) {
        std::string k = item.title + "\n" + item.target + "\n" + item.args;
        if (seen.insert(k).second) {
          if (item.isTask) {
            if ((int)out.size() < maxItems) out.push_back(std::move(item));
          } else {
            customItems.push_back(std::move(item));
          }
        }
      }
    }
    // Category trailer: 0xBABFFBAB
    uint32_t trailer = 0;
    if (pos + 4 <= buf.size()) {
      ReadU32(buf, pos, trailer);
    }
  }
  for (auto& ci : customItems) {
    if ((int)out.size() >= maxItems) break;
    out.push_back(std::move(ci));
  }
}

struct DestEntry {
  uint64_t entryId = 0;
  uint64_t accessTime = 0;
  int32_t pinStatus = -1;
};

std::vector<DestEntry> ReadDestList(IStorage* stg) {
  std::vector<DestEntry> list;
  IStream* st = nullptr;
  if (FAILED(stg->OpenStream(L"DestList", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st)) || !st) return list;
  STATSTG ss{};
  if (FAILED(st->Stat(&ss, STATFLAG_NONAME)) || ss.cbSize.QuadPart < 32 || ss.cbSize.QuadPart > 2 * 1024 * 1024) {
    st->Release();
    return list;
  }
  std::vector<uint8_t> buf((size_t)ss.cbSize.QuadPart);
  ULONG got = 0;
  st->Read(buf.data(), (ULONG)buf.size(), &got);
  st->Release();
  if (got < 32) return list;

  size_t pos = 0;
  uint32_t ver = 0, total = 0;
  if (!ReadU32(buf, pos, ver) || !ReadU32(buf, pos, total)) return list;
  pos = 32; // fixed header size
  if (total > 500) total = 500;

  for (uint32_t i = 0; i < total; i++) {
    // 8 (checksum) + 64 (4 GUIDs) + 16 (netbios) = 88 bytes
    if (pos + 88 + 8 + 8 + 8 + 4 + 2 > buf.size()) break;
    pos += 88;
    DestEntry de;
    memcpy(&de.entryId, buf.data() + pos, 8); pos += 8;
    pos += 8; // unknown / access count float
    memcpy(&de.accessTime, buf.data() + pos, 8); pos += 8;
    memcpy(&de.pinStatus, buf.data() + pos, 4); pos += 4;
    if (ver >= 3) {
      if (pos + 16 + 2 > buf.size()) break;
      pos += 16; // Win10/11 v3/v4 extra fields (unknown, accessCount, unknown)
    }
    uint16_t pathLen = 0;
    memcpy(&pathLen, buf.data() + pos, 2); pos += 2;
    if (pos + (size_t)pathLen * 2 > buf.size()) break;
    pos += (size_t)pathLen * 2;
    if (ver >= 3) {
      if (pos + 4 <= buf.size()) pos += 4; // trailing 0
    }
    if (de.entryId > 0) list.push_back(de);
  }

  // Exact Windows order: pinned first (ascending pin index), then most recently accessed descending
  std::sort(list.begin(), list.end(), [](const DestEntry& a, const DestEntry& b) {
    const bool ap = a.pinStatus >= 0, bp = b.pinStatus >= 0;
    if (ap != bp) return ap;
    if (ap && a.pinStatus != b.pinStatus) return a.pinStatus < b.pinStatus;
    return a.accessTime > b.accessTime;
  });
  return list;
}

void ParseAutomaticDestinations(const std::wstring& filePath, int maxItems, std::vector<JumpItem>& out, std::set<std::string>& seen) {
  if (maxItems <= 0) return;
  IStorage* stg = nullptr;
  if (FAILED(StgOpenStorage(filePath.c_str(), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, &stg)) || !stg)
    return;
  const auto entries = ReadDestList(stg);
  if (!entries.empty()) {
    for (const auto& de : entries) {
      if ((int)out.size() >= maxItems) break;
      wchar_t name[32];
      wsprintfW(name, L"%I64x", de.entryId);
      IStream* st = nullptr;
      if (SUCCEEDED(stg->OpenStream(name, nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st)) && st) {
        JumpItem item;
        if (ExtractLink(st, false, item)) {
          std::string k = item.title + "\n" + item.target + "\n" + item.args;
          if (seen.insert(k).second) out.push_back(std::move(item));
        }
        st->Release();
      }
    }
  }
  stg->Release();
}

std::wstring AumidFromLnk(const std::wstring& lnkPath) {
  std::wstring out;
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link) return out;
  IPersistFile* pf = nullptr;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&pf))) && pf) {
    if (SUCCEEDED(pf->Load(lnkPath.c_str(), STGM_READ))) {
      IPropertyStore* ps = nullptr;
      if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&ps))) && ps) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal && pv.pwszVal[0])
          out = pv.pwszVal;
        PropVariantClear(&pv);
        ps->Release();
      }
    }
    pf->Release();
  }
  link->Release();
  return out;
}

std::vector<std::wstring> CandidateAppIds(const std::string& aumid, const std::string& exePath) {
  std::vector<std::wstring> ids;
  auto add = [&](const std::wstring& w) {
    if (w.empty()) return;
    if (std::find(ids.begin(), ids.end(), w) == ids.end()) ids.push_back(w);
  };
  if (!aumid.empty()) add(ToW(aumid));
  if (!exePath.empty()) {
    const std::wstring exeW = ToW(exePath);
    if (exeW.size() > 4 && _wcsicmp(exeW.c_str() + exeW.size() - 4, L".lnk") == 0) {
      add(AumidFromLnk(exeW));
    } else {
      add(exeW);
    }
  }
  // Also match any .lnk in Start Menu / Taskbar pinned whose target matches exePath, reading its real PKEY_AppUserModel_ID
  if (!exePath.empty()) {
    const std::wstring targetLow = LowerW(ToW(exePath));
    for (const KNOWNFOLDERID& fid : {FOLDERID_UserPinned, FOLDERID_Programs, FOLDERID_CommonPrograms}) {
      PWSTR dir = nullptr;
      if (FAILED(SHGetKnownFolderPath(fid, 0, nullptr, &dir)) || !dir) continue;
      std::error_code ec;
      for (auto it = fs::recursive_directory_iterator(fs::path(dir), fs::directory_options::skip_permission_denied, ec);
           it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        if (_wcsicmp(it->path().extension().c_str(), L".lnk") != 0) continue;
        IShellLinkW* link = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link) continue;
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&pf))) && pf) {
          if (SUCCEEDED(pf->Load(it->path().c_str(), STGM_READ))) {
            wchar_t p[MAX_PATH * 2] = L"";
            if (SUCCEEDED(link->GetPath(p, MAX_PATH * 2, nullptr, SLGP_RAWPATH)) && p[0] && LowerW(p) == targetLow) {
              IPropertyStore* ps = nullptr;
              if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&ps))) && ps) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(PKEY_AppUserModel_ID, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal && pv.pwszVal[0])
                  add(pv.pwszVal);
                PropVariantClear(&pv);
                ps->Release();
              }
            }
          }
          pf->Release();
        }
        link->Release();
      }
      CoTaskMemFree(dir);
    }
  }
  return ids;
}

}  // namespace

std::vector<JumpItem> ReadJumpList(const std::string& aumid, const std::string& exePath, int maxTasks, int maxRecent) {
  std::vector<JumpItem> tasks, recent;
  std::set<std::string> seen;
  const std::wstring customDir = RecentDir(L"CustomDestinations");
  const std::wstring autoDir = RecentDir(L"AutomaticDestinations");
  if (customDir.empty() && autoDir.empty()) return {};

  std::set<std::wstring> triedHex;
  for (const auto& id : CandidateAppIds(aumid, exePath)) {
    for (const std::wstring& hex : {AppIdHashHex(id), AppIdHashHexPadded(id)}) {
      if (!triedHex.insert(hex).second) continue;
      if (!customDir.empty() && (int)tasks.size() < maxTasks) {
        const std::wstring p = customDir + hex + L".customDestinations-ms";
        if (fs::exists(p)) ParseCustomDestinations(p, maxTasks, tasks, seen);
      }
      if (!autoDir.empty() && (int)recent.size() < maxRecent) {
        const std::wstring p = autoDir + hex + L".automaticDestinations-ms";
        if (fs::exists(p)) ParseAutomaticDestinations(p, maxRecent, recent, seen);
      }
    }
  }
  tasks.insert(tasks.end(), recent.begin(), recent.end());
  return tasks;
}

bool LaunchJumpItem(const JumpItem& item) {
  if (item.target.empty()) return false;
  const std::wstring target = ToW(item.target);
  const std::wstring args = ToW(item.args);
  const std::wstring wd = ToW(item.workDir);
  HINSTANCE h = ShellExecuteW(nullptr, L"open", target.c_str(),
                              args.empty() ? nullptr : args.c_str(),
                              wd.empty() ? nullptr : wd.c_str(), SW_SHOWNORMAL);
  return (intptr_t)h > 32;
}

}  // namespace dgn
