// Pure wallpaper maths and painting (port of fitRect / paint in D:\deskglass\src\wallpaper.js). No Windows, no COM: unit-testable.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace dgn::wall {
extern const char* const kPos[6];            // DESKTOP_WALLPAPER_POSITION: center, tile, stretch, fit, fill, span

struct FitR { double x, y, w, h; bool tile; };
// Where the picture (iw x ih) lands inside an area W x H, in the same unit. (ox, oy) is where the display sits inside a span area.
FitR FitRect(const std::string& mode, double iw, double ih, double W, double H, double ox = 0, double oy = 0);

struct Bitmap { int w = 0, h = 0; std::vector<uint8_t> bgra; bool empty() const { return w <= 0 || h <= 0; } };
Bitmap Resize(const Bitmap& src, int w, int h);          // area average when shrinking, bilinear when growing

struct VRect { long l, t, r, b; };                         // the virtual desktop (all monitors) in physical px
struct Pt { long x, y; };                                  // where the display sits in that desktop
// A W x H picture of one display, as Windows paints it. img == nullptr: bg given -> solid colour, bg == nullptr -> dark glass gradient.
// pw x ph is the display in physical px; W x H the picture size asked for (s = W / pw scales every distance).
Bitmap Paint(const Bitmap* img, const std::string& mode, const uint8_t* bgRgb, int W, int H, int pw, int ph, const VRect* virt, const Pt* disp);
}  // namespace dgn::wall
