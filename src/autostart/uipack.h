// Step 6: the UI folder embedded in the exe.
// Decision: embed the `ui` folder as ONE RCDATA resource ("UIPACK") and extract it at startup into
// <dataDir>\ui-<hash>\ ; the virtual host https://dg.local/ is then mapped to that folder exactly as with a loose
// folder (SetVirtualHostNameToFolderMapping). Why not a WebResourceRequested handler: it needs changes in step 1's
// WebView setup and every request would be served by our code on the UI thread; the folder mapping is the proven
// spike path, keeps process-per-site working (one origin), and gives a single portable exe. Extraction is ~0.1 MB,
// done once per pack hash (a marker file skips it on later starts).
// Integration (step 1): `std::wstring ui = dgn::EnsureUiDir(dataDir);` and map the virtual host to `ui`.
// If a `ui` folder sits next to the exe it wins (developer override); nothing is extracted then.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
namespace dgn {
struct PackFile { std::string path; const uint8_t* data; uint32_t size; };
bool ParsePack(const void* blob, size_t size, std::vector<PackFile>& out);       // false if malformed
bool ExtractPack(const void* blob, size_t size, const std::wstring& destDir);
uint64_t PackHash(const void* blob, size_t size);                                 // FNV-1a 64
bool GetEmbeddedPack(const void** blob, size_t* size);                            // the exe's UIPACK resource
std::wstring EnsureUiDir(const std::wstring& dataDir);                            // "" when nothing is available
}  // namespace dgn
