// Live Liquid Glass under a popup: a small D3D11 window directly below the overlay that owns it, fed by DXGI desktop
// duplication (GPU only, nothing leaves the card), bending the picture with the curve measured on iOS.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vector>
namespace dgn {
// css px, relative to the owner's client area. veil < 0: the popup look; blur > 0 softens what is seen through it.
struct LiquidRect { float l, t, w, h, r, veil = -1, blur = 0; };
// Empty `panes` closes the glass. While it is open the owner and the glass are left out of screen captures (or the
// glass would be bending its own picture); the owner gets its previous setting back when it closes.
void LiquidPanes(HWND owner, const std::vector<LiquidRect>& panes, bool light);
}
