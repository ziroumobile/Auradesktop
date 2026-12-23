#include "uipack.h"
#include <windows.h>
#include <cstring>
#include <cstdio>

namespace dgn {
namespace {
std::wstring Widen(const std::string& s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n); return w; }
void MkDirs(const std::wstring& p) { for (size_t i = 3; i < p.size(); i++) if (p[i] == L'\\') CreateDirectoryW(p.substr(0, i).c_str(), nullptr); CreateDirectoryW(p.c_str(), nullptr); }
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
}

bool ParsePack(const void* blob, size_t size, std::vector<PackFile>& out) {
  const uint8_t* p = (const uint8_t*)blob; const uint8_t* e = p + size; out.clear();
  if (size < 9 || memcmp(p, "DGUI1", 5)) return false; p += 5;
  uint32_t n; memcpy(&n, p, 4); p += 4;
  for (uint32_t i = 0; i < n; i++) {
    if (e - p < 2) return false; uint16_t pl; memcpy(&pl, p, 2); p += 2;
    if (e - p < (ptrdiff_t)pl + 4) return false; std::string path((const char*)p, pl); p += pl;
    uint32_t sz; memcpy(&sz, p, 4); p += 4; if ((size_t)(e - p) < sz) return false;
    if (path.find("..") != std::string::npos || path.empty() || path[0] == '/' || path.find(':') != std::string::npos) return false;   // no traversal
    out.push_back({path, p, sz}); p += sz;
  }
  return true;
}

uint64_t PackHash(const void* blob, size_t size) { uint64_t h = 1469598103934665603ull; const uint8_t* p = (const uint8_t*)blob; for (size_t i = 0; i < size; i++) { h ^= p[i]; h *= 1099511628211ull; } return h; }

bool ExtractPack(const void* blob, size_t size, const std::wstring& dest) {
  std::vector<PackFile> fs; if (!ParsePack(blob, size, fs)) return false;
  MkDirs(dest);
  for (auto& f : fs) {
    std::wstring rel = Widen(f.path); for (auto& c : rel) if (c == L'/') c = L'\\';
    std::wstring full = dest + L"\\" + rel; size_t sl = full.find_last_of(L'\\'); MkDirs(full.substr(0, sl));
    HANDLE h = CreateFileW(full.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0; bool ok = f.size == 0 || WriteFile(h, f.data, f.size, &w, nullptr); CloseHandle(h); if (!ok) return false;
  }
  return true;
}

bool GetEmbeddedPack(const void** blob, size_t* size) {
  HRSRC r = FindResourceW(nullptr, L"UIPACK", RT_RCDATA); if (!r) return false;
  HGLOBAL g = LoadResource(nullptr, r); if (!g) return false;
  *blob = LockResource(g); *size = SizeofResource(nullptr, r); return *blob && *size;
}

std::wstring EnsureUiDir(const std::wstring& dataDir) {
  wchar_t b[32768]; DWORD n = GetModuleFileNameW(nullptr, b, 32768); std::wstring exe(b, n);
  std::wstring beside = exe.substr(0, exe.find_last_of(L'\\')) + L"\\ui";
  if (Exists(beside + L"\\dock.html")) return beside;
  const void* blob; size_t sz; if (!GetEmbeddedPack(&blob, &sz)) return L"";
  wchar_t hex[20]; swprintf_s(hex, L"%016llx", (unsigned long long)PackHash(blob, sz));
  std::wstring dir = dataDir + L"\\ui-" + hex;
  if (Exists(dir + L"\\.complete")) return dir;
  if (!ExtractPack(blob, sz, dir)) return L"";
  HANDLE h = CreateFileW((dir + L"\\.complete").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  return dir;
}
}  // namespace dgn
