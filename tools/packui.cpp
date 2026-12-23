// packui <uiDir> <out.pak>: packs a folder into the DGUI1 blob that is embedded as the UIPACK resource.
#include <windows.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdint>
#include <algorithm>
static void Walk(const std::wstring& root, const std::wstring& rel, std::vector<std::wstring>& out) {
  WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW((root + (rel.empty() ? L"" : L"\\" + rel) + L"\\*").c_str(), &d); if (h == INVALID_HANDLE_VALUE) return;
  do { std::wstring n = d.cFileName; if (n == L"." || n == L"..") continue; std::wstring r = rel.empty() ? n : rel + L"\\" + n;
    if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) Walk(root, r, out); else out.push_back(r); } while (FindNextFileW(h, &d));
  FindClose(h);
}
int wmain(int argc, wchar_t** argv) {
  if (argc < 3) { fprintf(stderr, "usage: packui <uiDir> <out.pak>\n"); return 2; }
  std::vector<std::wstring> files; Walk(argv[1], L"", files); std::sort(files.begin(), files.end());   // deterministic -> stable hash
  std::string blob = "DGUI1"; uint32_t n = (uint32_t)files.size(); blob.append((char*)&n, 4);
  for (auto& f : files) {
    std::wstring w = f; for (auto& c : w) if (c == L'\\') c = L'/';
    int l = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr) - 1; std::string u(l, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, u.data(), l + 1, nullptr, nullptr);
    HANDLE h = CreateFileW((std::wstring(argv[1]) + L"\\" + f).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) { fprintf(stderr, "cannot read %ls\n", f.c_str()); return 1; }
    DWORD sz = GetFileSize(h, nullptr); std::string data(sz, 0); DWORD r; ReadFile(h, data.data(), sz, &r, nullptr); CloseHandle(h);
    uint16_t pl = (uint16_t)u.size(); blob.append((char*)&pl, 2); blob += u; blob.append((char*)&sz, 4); blob += data;
  }
  FILE* o = nullptr; if (_wfopen_s(&o, argv[2], L"wb") || !o) return 1; fwrite(blob.data(), 1, blob.size(), o); fclose(o);
  printf("packed %u files, %zu bytes\n", n, blob.size()); return 0;
}
