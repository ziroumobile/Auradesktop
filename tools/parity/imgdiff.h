// Step 6 parity tooling: PNG load/save through WIC, mean-abs-diff, heatmap.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
namespace dgn { namespace parity {
struct Img { int w = 0, h = 0; std::vector<uint8_t> px; };   // RGBA8 straight alpha, row-major
bool LoadPng(const std::wstring& path, Img& out);
bool SavePng(const std::wstring& path, const Img& img);
struct DiffResult { double meanAbs = 0; /* 0..255 per channel (RGBA) */ double percent = 0; /* meanAbs/255*100 */ double changedPct = 0; /* pixels with any channel diff > 8 */ bool sizeMismatch = false; int w = 0, h = 0; };
// Compares the common top-left area; if sizes differ sizeMismatch=true and percent is forced to 100.
// heat (optional): red intensity = 4x the per-pixel max channel diff on a darkened copy of `a`.
DiffResult Compare(const Img& a, const Img& b, Img* heat);
}}  // namespace
