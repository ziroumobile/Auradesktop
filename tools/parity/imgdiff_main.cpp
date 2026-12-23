// imgdiff a.png b.png [--heat out.png] [--threshold 2.0]            -> prints "percent=.. pass|FAIL", exit 0 pass / 1 fail
// imgdiff --dirs refDir testDir outDir [--threshold 2.0]            -> per-page table, heatmaps in outDir, pages.json + pages.md
#include "imgdiff.h"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>
using namespace dgn::parity;
static std::vector<std::wstring> Pngs(const std::wstring& d) { std::vector<std::wstring> v; WIN32_FIND_DATAW f; HANDLE h = FindFirstFileW((d + L"\\*.png").c_str(), &f); if (h == INVALID_HANDLE_VALUE) return v; do v.push_back(f.cFileName); while (FindNextFileW(h, &f)); FindClose(h); return v; }
static std::string U8(const std::wstring& w) { int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr) - 1; std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n + 1, nullptr, nullptr); return s; }
int wmain(int argc, wchar_t** argv) {
  double thr = 2.0; std::wstring heat; std::vector<std::wstring> pos; bool dirs = false;
  for (int i = 1; i < argc; i++) { std::wstring a = argv[i]; if (a == L"--threshold" && i + 1 < argc) thr = _wtof(argv[++i]); else if (a == L"--heat" && i + 1 < argc) heat = argv[++i]; else if (a == L"--dirs") dirs = true; else pos.push_back(a); }
  if (!dirs) {
    if (pos.size() < 2) { fprintf(stderr, "usage: imgdiff a.png b.png [--heat out.png] [--threshold N]\n"); return 2; }
    Img a, b, h; if (!LoadPng(pos[0], a) || !LoadPng(pos[1], b)) { fprintf(stderr, "cannot load images\n"); return 2; }
    auto r = Compare(a, b, heat.empty() ? nullptr : &h); if (!heat.empty()) SavePng(heat, h);
    bool pass = r.percent <= thr; printf("percent=%.4f changedPct=%.3f size=%dx%d%s %s\n", r.percent, r.changedPct, r.w, r.h, r.sizeMismatch ? " SIZE-MISMATCH" : "", pass ? "pass" : "FAIL"); return pass ? 0 : 1;
  }
  if (pos.size() < 3) { fprintf(stderr, "usage: imgdiff --dirs ref test out [--threshold N]\n"); return 2; }
  CreateDirectoryW(pos[2].c_str(), nullptr); int fails = 0; std::string json = "[\n", md = "| page | diff % | changed px % | size | result |\n|---|---|---|---|---|\n"; bool first = true;
  for (auto& n : Pngs(pos[0])) {
    Img a, b, h; std::string name = U8(n);
    bool okB = LoadPng(pos[1] + L"\\" + n, b), okA = LoadPng(pos[0] + L"\\" + n, a); char buf[600];
    if (!okA || !okB) { fails++; md += "| " + name + " | - | - | - | FAIL (missing in test dir) |\n"; snprintf(buf, sizeof buf, "%s{\"page\":\"%s\",\"pass\":false,\"error\":\"missing\"}", first ? "" : ",\n", name.c_str()); json += buf; first = false; continue; }
    auto r = Compare(a, b, &h); SavePng(pos[2] + L"\\heat-" + n, h); bool pass = r.percent <= thr; if (!pass) fails++;
    snprintf(buf, sizeof buf, "| %s | %.3f | %.2f | %dx%d%s | %s |\n", name.c_str(), r.percent, r.changedPct, a.w, a.h, r.sizeMismatch ? " vs different" : "", pass ? "pass" : "FAIL"); md += buf;
    snprintf(buf, sizeof buf, "%s{\"page\":\"%s\",\"percent\":%.4f,\"changedPct\":%.3f,\"sizeMismatch\":%s,\"pass\":%s}", first ? "" : ",\n", name.c_str(), r.percent, r.changedPct, r.sizeMismatch ? "true" : "false", pass ? "true" : "false"); json += buf; first = false;
  }
  json += "\n]\n"; auto W = [&](const wchar_t* f, const std::string& s) { FILE* o = nullptr; if (!_wfopen_s(&o, (pos[2] + L"\\" + f).c_str(), L"wb") && o) { fwrite(s.data(), 1, s.size(), o); fclose(o); } };
  W(L"pages.json", json); W(L"pages.md", md); printf("%s\nfails=%d threshold=%.2f\n", md.c_str(), fails, thr); return fails ? 1 : 0;
}
