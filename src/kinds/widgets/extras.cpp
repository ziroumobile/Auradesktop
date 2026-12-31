#include "extras.h"
#include <windows.h>
#include <winhttp.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi1_2.h>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "dxgi.lib")

namespace dgn::wd {
namespace {
uint64_t FtToU64(const FILETIME& ft) {
  return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

double SampleCpu() {
  static std::mutex mu;
  static bool have = false;
  static uint64_t prevIdle = 0, prevKern = 0, prevUser = 0;
  static double lastCpu = 0.0;
  std::lock_guard<std::mutex> lk(mu);
  FILETIME idle{}, kern{}, user{};
  if (!GetSystemTimes(&idle, &kern, &user)) return lastCpu;
  uint64_t i = FtToU64(idle), k = FtToU64(kern), u = FtToU64(user);
  if (have) {
    uint64_t dk = k - prevKern, du = u - prevUser, di = i - prevIdle;
    uint64_t total = dk + du;
    if (total > 0) {
      double busy = total > di ? (double)(total - di) : 0.0;
      lastCpu = std::clamp(busy * 100.0 / (double)total, 0.0, 100.0);
    }
  }
  prevIdle = i; prevKern = k; prevUser = u; have = true;
  return lastCpu;
}

std::string HttpGet(const wchar_t* host, const wchar_t* path) {
  std::string out;
  HINTERNET ses = WinHttpOpen(L"Auradesktop/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) return out;
  WinHttpSetTimeouts(ses, 4000, 4000, 4000, 6000);
  HINTERNET con = WinHttpConnect(ses, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
  if (con) {
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (req) {
      if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
          WinHttpReceiveResponse(req, nullptr)) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
          std::string buf(avail, 0);
          DWORD read = 0;
          if (!WinHttpReadData(req, buf.data(), avail, &read) || read == 0) break;
          out.append(buf.data(), read);
          if (out.size() > 65536) break;
        }
      }
      WinHttpCloseHandle(req);
    }
    WinHttpCloseHandle(con);
  }
  WinHttpCloseHandle(ses);
  return out;
}

const char* WmoDesc(int code) {
  if (code == 0) return "晴朗";
  if (code == 1) return "大致晴朗";
  if (code == 2) return "局部多雲";
  if (code == 3) return "陰天";
  if (code == 45 || code == 48) return "有霧";
  if (code >= 51 && code <= 57) return "毛毛雨";
  if (code >= 61 && code <= 65) return "下雨";
  if (code >= 66 && code <= 67) return "凍雨";
  if (code >= 71 && code <= 77) return "降雪";
  if (code >= 80 && code <= 82) return "陣雨";
  if (code >= 85 && code <= 86) return "陣雪";
  if (code >= 95) return "雷雨";
  return "多雲";
}

std::mutex g_wMu;
Json g_weather = Json{{"ok", false}, {"loading", true}};
ULONGLONG g_wAt = 0;
std::atomic<bool> g_wBusy{false};
std::string g_wCity;   // the city the user chose ("" = wherever the network says we are); guarded by g_wMu

void FetchWeatherWorker() {
  double lat = 25.033, lon = 121.565;
  std::string city = "台北";
  std::string chosen;
  { std::lock_guard<std::mutex> lk(g_wMu); chosen = g_wCity; }
  bool placed = false;
  try {
    if (!chosen.empty()) {
      std::wstring q;
      for (unsigned char c : chosen) { wchar_t b[4]; swprintf_s(b, L"%%%02X", c); q += b; }
      auto g = Json::parse(HttpGet(L"geocoding-api.open-meteo.com", (L"/v1/search?count=1&language=zh&name=" + q).c_str()), nullptr, false);
      if (g.is_object() && g.contains("results") && g["results"].is_array() && !g["results"].empty()) {
        auto& r = g["results"][0];
        lat = r.value("latitude", lat); lon = r.value("longitude", lon); city = r.value("name", chosen); placed = true;
      }
      if (!placed) throw std::runtime_error("city not found");
    }
    std::string geoTxt = placed ? std::string() : HttpGet(L"ipwho.is", L"/");
    if (!geoTxt.empty()) {
      auto g = Json::parse(geoTxt, nullptr, false);
      if (g.is_object() && g.value("success", false)) {
        if (g.contains("latitude") && g["latitude"].is_number()) lat = g["latitude"].get<double>();
        if (g.contains("longitude") && g["longitude"].is_number()) lon = g["longitude"].get<double>();
        std::string c = g.value("city", std::string());
        if (!c.empty()) city = c;
      }
    }
    wchar_t path[256];
    swprintf_s(path, L"/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m&timezone=auto", lat, lon);
    std::string txt = HttpGet(L"api.open-meteo.com", path);
    if (!txt.empty()) {
      auto j = Json::parse(txt, nullptr, false);
      if (j.is_object() && j.contains("current") && j["current"].is_object()) {
        auto& cur = j["current"];
        int code = (int)cur.value("weather_code", 0.0);
        Json res = {
          {"ok", true},
          {"loading", false},
          {"city", city},
          {"lat", lat},
          {"lon", lon},
          {"temp", std::round(cur.value("temperature_2m", 0.0) * 10.0) / 10.0},
          {"feels", std::round(cur.value("apparent_temperature", 0.0) * 10.0) / 10.0},
          {"humidity", (int)std::round(cur.value("relative_humidity_2m", 0.0))},
          {"wind", std::round(cur.value("wind_speed_10m", 0.0) * 10.0) / 10.0},
          {"code", code},
          {"desc", WmoDesc(code)},
        };
        std::lock_guard<std::mutex> lk(g_wMu);
        g_wBusy = false;
        if (g_wCity != chosen) { g_wAt = 0; return; }   // changed while we were fetching: the next call asks again
        g_weather = res;
        g_wAt = GetTickCount64();
        return;
      }
    }
  } catch (...) {}
  std::lock_guard<std::mutex> lk(g_wMu);
  if (g_wCity != chosen) { g_wAt = 0; g_wBusy = false; return; }
  if (!g_weather.value("ok", false)) {
    g_weather = Json{{"ok", false}, {"loading", false}, {"error", "無法取得天氣"}};
  }
  g_wAt = GetTickCount64() - 240000ULL;  // retry after ~1 min on failure
  g_wBusy = false;
}
}  // namespace

double SampleGpu(std::string& outName) {
  static std::mutex mu;
  static bool initDone = false;
  static PDH_HQUERY query = nullptr;
  static PDH_HCOUNTER counter = nullptr;
  static double lastGpu = 0.0;
  static std::string gpuName = "顯示卡";
  std::lock_guard<std::mutex> lk(mu);
  if (!initDone) {
    initDone = true;
    // Detect primary hardware GPU name via DXGI
    IDXGIFactory1* fac = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac)) && fac) {
      SIZE_T bestMem = 0;
      IDXGIAdapter1* ad = nullptr;
      for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
          if (desc.DedicatedVideoMemory >= bestMem) {
            bestMem = desc.DedicatedVideoMemory;
            int n = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
            if (n > 1) {
              std::string s(n - 1, 0);
              WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, s.data(), n, nullptr, nullptr);
              // Shorten common prefixes for the compact ring sublabel
              for (const char* pre : {"NVIDIA GeForce ", "AMD Radeon ", "Intel(R) ", "Microsoft "}) {
                size_t pl = strlen(pre);
                if (s.rfind(pre, 0) == 0) { s = s.substr(pl); break; }
              }
              if (s.size() > 14) s = s.substr(0, 14);
              gpuName = s;
            }
          }
        }
        ad->Release();
      }
      fac->Release();
    }
    if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
      if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &counter) == ERROR_SUCCESS) {
        PdhCollectQueryData(query);
      } else {
        PdhCloseQuery(query);
        query = nullptr;
      }
    }
  }
  outName = gpuName;
  if (!query || !counter) return lastGpu;
  if (PdhCollectQueryData(query) != ERROR_SUCCESS) return lastGpu;
  DWORD bufSz = 0, count = 0;
  PDH_STATUS st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSz, &count, nullptr);
  if (st != PDH_MORE_DATA || bufSz == 0) return lastGpu;
  std::vector<BYTE> buf(bufSz);
  auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
  if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bufSz, &count, items) == ERROR_SUCCESS) {
    // Sum 3D engine utilization per physical adapter (luid_..._phys_...), then take the busiest adapter.
    std::map<std::wstring, double> byAdapter;
    for (DWORD i = 0; i < count; ++i) {
      if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
      double v = items[i].FmtValue.doubleValue;
      if (!(v > 0.0)) continue;
      std::wstring nm = items[i].szName ? items[i].szName : L"";
      size_t p = nm.find(L"_phys_");
      std::wstring key = p != std::wstring::npos ? nm.substr(0, p + 7) : L"gpu0";
      byAdapter[key] += v;
    }
    double best = 0.0;
    for (auto& kv : byAdapter) best = std::max(best, kv.second);
    lastGpu = std::clamp(best, 0.0, 100.0);
  }
  return lastGpu;
}

Json SamplePerf() {
  static std::mutex cacheMu;
  static uint64_t lastAt = 0;
  static Json cached;
  {
    std::lock_guard<std::mutex> lk(cacheMu);
    uint64_t now = GetTickCount64();
    if (!cached.is_null() && now - lastAt < 1000) return cached;
  }
  double cpu = std::round(SampleCpu());
  double ramPct = 0.0, ramUsedGb = 0.0, ramTotalGb = 0.0;
  MEMORYSTATUSEX ms{sizeof(ms)};
  if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) {
    ramPct = (double)ms.dwMemoryLoad;
    ramTotalGb = (double)ms.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
    ramUsedGb = (double)(ms.ullTotalPhys - ms.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
  }
  std::string gpuName;
  double gpu = std::round(SampleGpu(gpuName));
  double vramPct = 0.0, vramUsedGb = 0.0, vramTotalGb = 0.0;
  {
    static bool vInit = false;
    static PDH_HQUERY vQuery = nullptr;
    static PDH_HCOUNTER vCounter = nullptr;
    static double vTotal = 0.0;
    if (!vInit) {
      vInit = true;
      IDXGIFactory1* fac = nullptr;
      if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&fac))) && fac) {
        IDXGIAdapter1* ad = nullptr;
        SIZE_T bestMem = 0;
        for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
          DXGI_ADAPTER_DESC1 desc{};
          if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            if (desc.DedicatedVideoMemory > bestMem) bestMem = desc.DedicatedVideoMemory;
          }
          ad->Release();
        }
        fac->Release();
        if (bestMem > 0) vTotal = (double)bestMem / (1024.0 * 1024.0 * 1024.0);
      }
      if (PdhOpenQueryW(nullptr, 0, &vQuery) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(vQuery, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &vCounter) == ERROR_SUCCESS) {
          PdhCollectQueryData(vQuery);
        } else {
          PdhCloseQuery(vQuery);
          vQuery = nullptr;
        }
      }
    }
    vramTotalGb = vTotal;
    if (vQuery && vCounter && PdhCollectQueryData(vQuery) == ERROR_SUCCESS) {
      DWORD bufSz = 0, count = 0;
      if (PdhGetFormattedCounterArrayW(vCounter, PDH_FMT_DOUBLE, &bufSz, &count, nullptr) == PDH_MORE_DATA && bufSz > 0) {
        std::vector<BYTE> buf(bufSz);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if (PdhGetFormattedCounterArrayW(vCounter, PDH_FMT_DOUBLE, &bufSz, &count, items) == ERROR_SUCCESS) {
          double bestUsed = 0.0;
          for (DWORD i = 0; i < count; ++i) {
            if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
            bestUsed = std::max(bestUsed, items[i].FmtValue.doubleValue);
          }
          vramUsedGb = bestUsed / (1024.0 * 1024.0 * 1024.0);
        }
      }
    }
    if (vramTotalGb > 0.0) vramPct = std::clamp(std::round(vramUsedGb * 100.0 / vramTotalGb), 0.0, 100.0);
  }
  double diskPct = 0.0, diskFreeGb = 0.0, diskTotalGb = 0.0;
  ULARGE_INTEGER freeBytes{}, totalBytes{}, totalFree{};
  if (GetDiskFreeSpaceExW(L"C:\\", &freeBytes, &totalBytes, &totalFree) && totalBytes.QuadPart > 0) {
    diskTotalGb = (double)totalBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
    diskFreeGb = (double)freeBytes.QuadPart / (1024.0 * 1024.0 * 1024.0);
    diskPct = std::round((diskTotalGb - diskFreeGb) * 100.0 / diskTotalGb);
  }
  Json out{
    {"cpu", cpu},
    {"ram", ramPct},
    {"ramUsed", std::round(ramUsedGb * 10.0) / 10.0},
    {"ramTotal", std::round(ramTotalGb * 10.0) / 10.0},
    {"gpu", gpu},
    {"gpuName", gpuName},
    {"vram", vramPct},
    {"vramUsed", std::round(vramUsedGb * 10.0) / 10.0},
    {"vramTotal", std::round(vramTotalGb * 10.0) / 10.0},
    {"disk", diskPct},
    {"diskFree", std::round(diskFreeGb)},
    {"diskTotal", std::round(diskTotalGb)},
  };
  {
    std::lock_guard<std::mutex> lk(cacheMu);
    cached = out;
    lastAt = GetTickCount64();
  }
  return out;
}

void SetWeatherCity(const std::string& city) {
  std::lock_guard<std::mutex> lk(g_wMu);
  if (city == g_wCity) return;
  g_wCity = city; g_wAt = 0;
  g_weather = Json{{"ok", false}, {"loading", true}};   // never show the old city under the new choice
}
Json GetWeather(bool force) {
  ULONGLONG now = GetTickCount64();
  bool need = false;
  Json snap;
  {
    std::lock_guard<std::mutex> lk(g_wMu);
    snap = g_weather;
    if (snap.value("ok", false) && g_wAt > 0 && now >= g_wAt) {
      snap["ageSec"] = (int64_t)((now - g_wAt) / 1000ULL);
    }
    need = force || g_wAt == 0 || (now - g_wAt >= 300000ULL);  // 5 min cache
  }
  if (need && !g_wBusy.exchange(true)) {
    std::thread(FetchWeatherWorker).detach();
  }
  return snap;
}
}  // namespace dgn::wd
