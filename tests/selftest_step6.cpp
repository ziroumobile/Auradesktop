// selftest_step6: autostart fake + real(test-named) backends, quit flag, version, manifest/resources, UI pack, crash report, imgdiff.
#include "autostart/autostart.h"
#include "autostart/quitflag.h"
#include "autostart/version.h"
#include "autostart/uipack.h"
#include "autostart/crash.h"
#include "../tools/parity/imgdiff.h"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <functional>
using namespace dgn;
using namespace dgn::autostart;

struct Res { int n; std::string item; bool pass; std::string ev; };
static std::vector<Res> R;
static void rec(int n, const char* item, bool pass, std::string ev = "") { R.push_back({n, item, pass, ev}); printf("[%s] %d %s %s\n", pass ? "PASS" : "FAIL", n, item, ev.c_str()); }
static std::string U8(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr) - 1; std::string s(n < 0 ? 0 : n, 0); if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n + 1, nullptr, nullptr); return s; }
static std::string JEsc(const std::string& s) { std::string o; for (char c : s) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if (c == '\n') o += "\\n"; else if ((unsigned char)c >= 32) o += c; } return o; }
static void MkDirs(const std::wstring& p) { for (size_t i = 3; i < p.size(); i++) if (p[i] == L'\\') CreateDirectoryW(p.substr(0, i).c_str(), nullptr); CreateDirectoryW(p.c_str(), nullptr); }

struct Fake : Backend {
  bool run = false, task = false, logon = false, elev = false, relaunched = false; int createCalls = 0, deleteCalls = 0; bool failCreate = false;
  bool RunKeyGet() override { return run; } bool RunKeySet(bool on) override { run = on; return true; }
  bool TaskExists() override { return task; } bool TaskHasLogon() override { return task && logon; }
  bool TaskCreate(bool l) override { createCalls++; if (failCreate) return false; task = true; logon = l; return true; }
  bool TaskDelete() override { deleteCalls++; task = false; logon = false; return true; }
  bool TaskRun() override { relaunched = true; return true; } bool Elevated() override { return elev; }
};

static bool ReadFileStr(const std::wstring& p, std::string& s) { std::ifstream f(p, std::ios::binary); if (!f) return false; std::stringstream ss; ss << f.rdbuf(); s = ss.str(); return true; }

int wmain(int argc, wchar_t** argv) {
  std::wstring root = L"D:\\deskglass-native"; std::wstring outDir = root + L"\\.verify\\step6"; MkDirs(outDir);
  std::wstring data = root + L"\\.test-profile\\step6"; MkDirs(data);
  std::wstring repo = argc > 1 ? argv[1] : L"D:\\deskglass-native-wt\\step6";
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  // 1. fake backend round trips
  { Fake f; SetBackend(&f); bool ok = true; std::string ev;
    ok &= !GetAutostart() && !GetRunAsAdmin();
    ok &= SetAutostart(true) && f.run && GetAutostart();                    // run key mode
    ok &= SetAutostart(true) && f.run;                                      // idempotent
    ok &= SetAutostart(false) && !f.run && !GetAutostart();
    ok &= SetAutostart(false);                                              // idempotent off
    SetAutostart(true);
    ok &= SetRunAsAdmin(true) && f.task && f.logon && !f.run && GetAutostart() && GetRunAsAdmin();   // autostart carried to task
    ok &= TakeRelaunch() == Relaunch::ViaTask && TakeRelaunch() == Relaunch::None;                   // non-elevated -> relaunch via task, cleared on read
    int c = f.createCalls; ok &= SetRunAsAdmin(true) && f.createCalls == c && TakeRelaunch() == Relaunch::None;  // idempotent
    ok &= SetAutostart(false) && f.task && !f.logon && !GetAutostart();     // task stays, logon trigger removed
    ok &= SetAutostart(true) && f.logon && GetAutostart();
    ok &= SetAutostart(true);                                               // idempotent
    f.elev = true;
    ok &= SetRunAsAdmin(false) && !f.task && f.run && GetAutostart() && !GetRunAsAdmin();             // reversible, autostart restored to Run key
    ok &= TakeRelaunch() == Relaunch::Plain;                                // elevated -> plain relaunch
    ok &= SetRunAsAdmin(false) && TakeRelaunch() == Relaunch::None;         // idempotent
    f.run = false; f.failCreate = true; ok &= !SetRunAsAdmin(true) && !f.task && TakeRelaunch() == Relaunch::None; // UAC refused
    f.failCreate = false; ok &= PerformRelaunch(Relaunch::ViaTask) && f.relaunched;
    ok &= IsElevated() == true;
    SetBackend(nullptr); rec(1, "autostart fake backend: run key / admin task round trips, idempotent, reversible, relaunch flags", ok); }

  // 2. real backend, uniquely named task + isolated registry key, created and removed inside the test (LeastPrivilege: no UAC)
  { RealOptions o; o.taskName = L"AuradesktopTest_" + std::to_wstring(GetCurrentProcessId()); o.runKeyPath = L"Software\\AuradesktopTest"; o.runValueName = o.taskName; o.highest = false; o.legacyTaskName.clear(); o.legacyRunValueName.clear();   // never touch real entries
    Backend* b = MakeRealBackend(o); SetBackend(b); bool ok = true; std::string ev;
    ok &= !GetRunAsAdmin() && !GetAutostart();
    ok &= SetAutostart(true) && b->RunKeyGet() && GetAutostart();
    ok &= SetRunAsAdmin(true); ev += std::string("createTask=") + (GetRunAsAdmin() ? "yes" : "NO");
    ok &= GetRunAsAdmin() && b->TaskHasLogon() && !b->RunKeyGet() && GetAutostart();
    TakeRelaunch();
    ok &= SetAutostart(false) && GetRunAsAdmin() && !b->TaskHasLogon() && !GetAutostart();
    ok &= SetAutostart(true) && b->TaskHasLogon();
    ok &= SetRunAsAdmin(false) && !GetRunAsAdmin() && b->RunKeyGet();
    ok &= SetAutostart(false) && !b->RunKeyGet();
    TakeRelaunch();
    bool leftover = b->TaskExists(); b->TaskDelete(); b->RunKeySet(false); RegDeleteKeyW(HKEY_CURRENT_USER, o.runKeyPath.c_str());
    SetBackend(nullptr); delete b; ok &= !leftover; ev += leftover ? " LEFTOVER" : " cleaned";
    rec(2, "autostart REAL backend (test-named task + HKCU\\Software\\AuradesktopTest, deleted in the test; real Auradesktop names untouched)", ok, ev); }

  // 3. quit flag
  { QuitFlagOverride() = data + L"\\q.flag"; ClearQuitFlag(); bool ok = !CheckQuitFlag() && WriteQuitFlag() && QuitFlagExists() && CheckQuitFlag() && !QuitFlagExists() && !CheckQuitFlag();
    QuitFlagOverride().clear(); std::wstring p = QuitFlagPath(); bool nm = p.find(L"Auradesktop-quit.flag") != std::wstring::npos && p.find(L"deskglass-quit.flag") == std::wstring::npos;
    rec(3, "quit flag read/clear, distinct name Auradesktop-quit.flag", ok && nm, U8(p)); }

  // 4. version
  { int v[4]; bool ok = DeriveVersion("0.1", 57) == "0.1.57" && DeriveVersion("0.1", -3) == "0.1.0" && ParseVersion("0.1.57", v) && v[0] == 0 && v[1] == 1 && v[2] == 57 && !ParseVersion("a.b", v) && !ParseVersion("1", v);
    std::string pv, gen; ReadFileStr(repo + L"\\packaging\\VERSION", pv); while (!pv.empty() && isspace((unsigned char)pv.back())) pv.pop_back();
    std::wstring cmd = L"powershell -NoProfile -ExecutionPolicy Bypass -File \"" + repo + L"\\packaging\\genver.ps1\" -Out \"" + data + L"\\ver.h\""; STARTUPINFOW si{sizeof si}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { WaitForSingleObject(pi.hProcess, 30000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    ReadFileStr(data + L"\\ver.h", gen); bool g = gen.find("DG_VER_STR \"" + pv + ".") != std::string::npos;
    rec(4, "version derivation (0.1.<git count>.0), genver.ps1 output matches VERSION", ok && g, gen.substr(0, 80)); }

  // 5. manifest + version resource + icon (text file AND the resource linked into this exe)
  { std::string m; ReadFileStr(repo + L"\\packaging\\Auradesktop.manifest", m); auto has = [&](const char* s) { return m.find(s) != std::string::npos; };
    bool file = has("level=\"asInvoker\"") && has("PerMonitorV2") && has("longPathAware") && has("true</longPathAware>") && has("UTF-8</activeCodePage>") && has("8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a") && !has("requireAdministrator") && !has("highestAvailable");
    HRSRC rm = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_MANIFEST); std::string em; if (rm) { em.assign((const char*)LockResource(LoadResource(nullptr, rm)), SizeofResource(nullptr, rm)); }
    bool emb = !em.empty() && em.find("asInvoker") != std::string::npos && em.find("PerMonitorV2") != std::string::npos;
    HRSRC ri = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_GROUP_ICON);
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); DWORD z; DWORD vs = GetFileVersionInfoSizeW(exe, &z); std::vector<char> vb(vs); std::string fv;
    if (vs && GetFileVersionInfoW(exe, 0, vs, vb.data())) { VS_FIXEDFILEINFO* ff; UINT l; if (VerQueryValueW(vb.data(), L"\\", (void**)&ff, &l)) fv = std::to_string(HIWORD(ff->dwFileVersionMS)) + "." + std::to_string(LOWORD(ff->dwFileVersionMS)) + "." + std::to_string(HIWORD(ff->dwFileVersionLS)); }
    int pv[4]; bool vok = !fv.empty() && ParseVersion(fv, pv) && pv[0] == 0 && pv[1] == 1;
    rec(5, "manifest content (asInvoker, PerMonitorV2, longPath, UTF-8, Win10/11) + embedded manifest + version resource + icon", file && emb && ri && vok, "fileVersion=" + fv + " icon=" + (ri ? "yes" : "no") + " manifestEmbedded=" + (emb ? "yes" : "no")); }

  // 6. UI pack: embedded resource -> extracted folder identical to ui\ ; traversal rejected
  { const void* blob = nullptr; size_t sz = 0; bool have = GetEmbeddedPack(&blob, &sz); std::vector<PackFile> fl; bool parsed = have && ParsePack(blob, sz, fl);
    std::wstring dir = EnsureUiDir(data + L"\\uiextract"); bool same = parsed && !dir.empty(); size_t cnt = 0, bad = 0;
    for (auto& f : fl) { std::wstring rel(f.path.begin(), f.path.end()); for (auto& c : rel) if (c == L'/') c = L'\\'; std::string a, b; if (!ReadFileStr(dir + L"\\" + rel, a) || !ReadFileStr(repo + L"\\ui\\" + rel, b) || a != b) bad++; cnt++; }
    bool again = EnsureUiDir(data + L"\\uiextract") == dir;     // marker: second call reuses
    std::string evil = "DGUI1"; uint32_t n1 = 1; evil.append((char*)&n1, 4); std::string pth = "../x"; uint16_t pl = 4; evil.append((char*)&pl, 2); evil += pth; uint32_t z0 = 0; evil.append((char*)&z0, 4);
    std::vector<PackFile> tmp; bool rej = !ParsePack(evil.data(), evil.size(), tmp) && !ParsePack("junk", 4, tmp);
    bool dockOk = false; for (auto& f : fl) if (f.path == "dock.html") dockOk = true;
    rec(6, "UI embedded as UIPACK resource, extracted via EnsureUiDir, bytes equal to ui\\, reuse marker, traversal rejected", have && parsed && same && bad == 0 && cnt > 0 && again && rej && dockOk, std::to_string(cnt) + " files, packBytes=" + std::to_string(sz) + ", mismatches=" + std::to_string(bad)); }

  // 7. crash report + webview2 check
  { std::wstring txt; InstallCrashHandler(data, "0.1.test"); txt = WriteCrashReportNow("selftest"); std::string c; bool t = ReadFileStr(txt, c) && c.find("selftest") != std::string::npos && c.find("0.1.test") != std::string::npos;
    std::wstring dmp = txt.substr(0, txt.size() - 4) + L".dmp"; WIN32_FILE_ATTRIBUTE_DATA a; bool d = GetFileAttributesExW(dmp.c_str(), GetFileExInfoStandard, &a) && a.nFileSizeLow > 1000;
    std::wstring wv; bool present = WebView2RuntimePresent(&wv); bool text = wcsstr(WebView2MissingText(), L"WebView2") && wcsstr(WebView2MissingText(), L"Evergreen");
    rec(7, "crash handler writes crash txt + minidump; WebView2 runtime check works and message text exists", t && d && text, U8(txt) + " runtime=" + (present ? U8(wv) : "missing")); }

  // 8. parity differ
  { using namespace dgn::parity; Img a; a.w = 200; a.h = 120; a.px.resize(200 * 120 * 4); for (int y = 0; y < 120; y++) for (int x = 0; x < 200; x++) { uint8_t* p = &a.px[(y * 200 + x) * 4]; p[0] = x; p[1] = y * 2; p[2] = 128; p[3] = 255; }
    Img b = a, c = a; for (int y = 20; y < 70; y++) for (int x = 30; x < 130; x++) { uint8_t* p = &c.px[(y * 200 + x) * 4]; p[0] = 255 - p[0]; p[1] = 255 - p[1]; }
    std::wstring pa = data + L"\\a.png", pb = data + L"\\b.png", pc = data + L"\\c.png", ph = outDir + L"\\heatmap-sample.png";
    bool sv = SavePng(pa, a) && SavePng(pb, b) && SavePng(pc, c); Img la, lb, lc, heat; bool ld = LoadPng(pa, la) && LoadPng(pb, lb) && LoadPng(pc, lc);
    DiffResult same = Compare(la, lb, nullptr), diff = Compare(la, lc, &heat); bool hs = SavePng(ph, heat); Img lh; bool hl = LoadPng(ph, lh) && lh.w == 200 && lh.h == 120;
    Img tiny; tiny.w = 100; tiny.h = 60; tiny.px.assign(100 * 60 * 4, 0); DiffResult mm = Compare(la, tiny, nullptr);
    double thr = 2.0; bool ok = sv && ld && same.meanAbs == 0 && same.percent <= thr && diff.percent > thr && diff.changedPct > 10 && hs && hl && mm.sizeMismatch && mm.percent == 100;
    char ev[200]; snprintf(ev, sizeof ev, "identical=%.4f modified=%.3f changed=%.1f%% sizeMismatch=%s heatmap=%s", same.percent, diff.percent, diff.changedPct, mm.sizeMismatch ? "flagged" : "no", U8(ph).c_str());
    rec(8, "parity differ: identical -> 0, modified -> above threshold, heatmap PNG produced, size mismatch flagged", ok, ev); }

  // results.json
  bool all = true; std::string j = "[\n"; for (size_t i = 0; i < R.size(); i++) { all &= R[i].pass; j += "  {\"n\":" + std::to_string(R[i].n) + ",\"item\":\"" + JEsc(R[i].item) + "\",\"pass\":" + (R[i].pass ? "true" : "false") + ",\"evidence\":\"" + JEsc(R[i].ev) + "\"}" + (i + 1 < R.size() ? ",\n" : "\n"); } j += "]\n";
  std::ofstream(outDir + L"\\results.json", std::ios::binary) << j; printf("ALL %s\n", all ? "PASS" : "FAIL"); return all ? 0 : 1;
}
