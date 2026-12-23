#include "sysaudio.h"
#include "util.h"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <set>
#include <cmath>
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;
namespace dgn::s3 {
namespace {
// undocumented but stable interface used by every "set default audio device" tool (same one audiodev.ps1 declares)
MIDL_INTERFACE("F8679F50-850A-41CF-9C72-430F290290C8") IPolicyConfigDG : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
  virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR, ERole) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
const CLSID CLSID_PolicyConfigDG = {0x870AF99C, 0x171D, 0x4F9E, {0xAF, 0x0D, 0xE6, 0x3D, 0xF4, 0x0C, 0x2B, 0xC9}};

struct Audio : IAudio {
  ComPtr<IMMDeviceEnumerator> en; ComPtr<IAudioEndpointVolume> ev; ComPtr<IAudioMeterInformation> mi; ComPtr<IAudioSessionManager2> sm;
  std::wstring cur; int calls = 0;
  bool ensureEnum() { if (!en) CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)); return en != nullptr; }
  bool open(bool force) {
    if (!ensureEnum()) return false;
    ComPtr<IMMDevice> d; if (FAILED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &d))) { ev.Reset(); mi.Reset(); sm.Reset(); cur.clear(); return false; }
    LPWSTR id = nullptr; d->GetId(&id); std::wstring ids = id ? id : L""; CoTaskMemFree(id);
    if (!force && ev && ids == cur) return true;
    cur = ids; ev.Reset(); mi.Reset(); sm.Reset();
    d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev);
    d->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, (void**)&mi);
    d->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&sm);
    return ev != nullptr;
  }
  bool ready() { if (!ev || (++calls % 40) == 0) return open(false); return true; }  // follows the default device when the user switches output
  bool vol(double& v, bool& m) override {
    if (!ready()) return false; float f = 0; BOOL b = FALSE;
    if (FAILED(ev->GetMasterVolumeLevelScalar(&f))) { open(true); return false; }
    ev->GetMute(&b); v = std::round(f * 1000.0) / 1000.0; m = b != FALSE; return true;
  }
  void setVol(double v) override { if (ready()) ev->SetMasterVolumeLevelScalar((float)std::max(0.0, std::min(1.0, v)), nullptr); }
  void setMute(bool m) override { if (ready()) ev->SetMute(m, nullptr); }
  double peak() override { if (!ready() || !mi) return 0; float p = 0; if (FAILED(mi->GetPeakValue(&p))) return 0; return std::round(p * 1000.0) / 1000.0; }
  static std::wstring PathOf(DWORD pid, std::wstring& name) {
    name.clear(); HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return L"";
    wchar_t b[1040]; DWORD n = 520; std::wstring path; if (QueryFullProcessImageNameW(h, 0, b, &n)) path.assign(b, n); CloseHandle(h);
    size_t s = path.find_last_of(L'\\'); name = path.substr(s == std::wstring::npos ? 0 : s + 1);
    if (name.size() > 4 && _wcsicmp(name.c_str() + name.size() - 4, L".exe") == 0) name.resize(name.size() - 4);
    return path;
  }
  template <class F> void eachSession(F f) {
    if (!ready() || !sm) return; ComPtr<IAudioSessionEnumerator> e; if (FAILED(sm->GetSessionEnumerator(&e))) return; int n = 0; e->GetCount(&n);
    for (int i = 0; i < n; i++) { ComPtr<IAudioSessionControl> c; if (FAILED(e->GetSession(i, &c))) continue; ComPtr<IAudioSessionControl2> c2; if (FAILED(c.As(&c2))) continue; f(c2); }
  }
  Json sessions() override {
    Json out = Json::array(); std::set<std::string> seen;
    eachSession([&](ComPtr<IAudioSessionControl2>& c) {
      DWORD pid = 0; c->GetProcessId(&pid); bool sys = pid == 0; AudioSessionState st; c->GetState(&st);
      if (st == AudioSessionStateExpired && !sys) return;
      std::wstring name, path; if (sys) name = L"@system"; else path = PathOf(pid, name);
      std::string key = U8(!path.empty() ? path : name); if (key.empty() || seen.count(key)) return; seen.insert(key);
      ComPtr<ISimpleAudioVolume> sv; if (FAILED(c.As(&sv))) return; float v = 0; BOOL mu = FALSE; sv->GetMasterVolume(&v); sv->GetMute(&mu);
      out.push_back({{"path", U8(path)}, {"name", U8(name)}, {"vol", std::round(v * 1000.0) / 1000.0}, {"mute", mu != FALSE}, {"active", st == AudioSessionStateActive}});
    });
    return out;
  }
  void setApp(const std::string& key, double vol, int mute) {
    eachSession([&](ComPtr<IAudioSessionControl2>& c) {
      DWORD pid = 0; c->GetProcessId(&pid); std::wstring name, path; if (pid == 0) name = L"@system"; else path = PathOf(pid, name);
      if (U8(!path.empty() ? path : name) != key) return;
      ComPtr<ISimpleAudioVolume> sv; if (FAILED(c.As(&sv))) return;
      if (vol >= 0) sv->SetMasterVolume((float)std::max(0.0, std::min(1.0, vol)), nullptr);
      if (mute >= 0) sv->SetMute(mute == 1, nullptr);
    });
  }
  void setAppVol(const std::string& k, double v) override { setApp(k, v, -1); }
  void setAppMute(const std::string& k, bool m) override { setApp(k, -1, m ? 1 : 0); }
  Json devices() override {
    Json out = Json::array(); if (!ensureEnum()) return out;
    ComPtr<IMMDeviceCollection> col; if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) return out; UINT n = 0; col->GetCount(&n);
    std::wstring defId; { ComPtr<IMMDevice> d; if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d))) { LPWSTR id = nullptr; d->GetId(&id); defId = id ? id : L""; CoTaskMemFree(id); } }
    for (UINT i = 0; i < n; i++) {
      ComPtr<IMMDevice> d; if (FAILED(col->Item(i, &d))) continue; LPWSTR id = nullptr; d->GetId(&id); std::wstring ids = id ? id : L""; CoTaskMemFree(id);
      std::wstring nm; ComPtr<IPropertyStore> ps; if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) { PROPVARIANT pv; PropVariantInit(&pv); if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) nm = pv.pwszVal; PropVariantClear(&pv); }
      for (auto& c : nm) if (c == L'"') c = L'\'';
      out.push_back({{"id", U8(ids)}, {"name", U8(nm)}, {"def", ids == defId}});
    }
    return out;
  }
  Json setDevice(const std::string& id) override {
    ComPtr<IPolicyConfigDG> pc; if (SUCCEEDED(CoCreateInstance(CLSID_PolicyConfigDG, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfigDG), (void**)&pc))) {
      std::wstring w = W(id); for (int r = 0; r < 3; r++) pc->SetDefaultEndpoint(w.c_str(), (ERole)r);
    }
    open(true); return devices();
  }
};
}
IAudio& RealAudio() { static Audio a; return a; }
}
