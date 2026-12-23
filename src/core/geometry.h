// Sizing rules of the overlay windows (DOCK_H, dockRect, MB_H / MB_WIN, widgetsRect, island) from the Electron main.js.
// Constants are DIP, multiplied by the display's scale; results are physical pixels.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include "api.h"

namespace dgn::geo {
constexpr int DOCK_H = 340;      // tall enough for window previews above the bar
constexpr int DOCK_MAX_W = 2200; // wide enough for many running apps; the empty part is click-through
constexpr int MB_H = 28;         // the bar itself
constexpr int MB_WIN = 40;       // the bar's smallest window (a panel makes it as tall as that panel needs)
constexpr int ISLAND_W = 460, ISLAND_H = 192;
constexpr int WIDGETS_W = 360;

inline int px(double dip, double s) { return (int)std::lround(dip * s); }
inline Rect DockRect(const Display& d) {
  const Rect& wa = d.workArea; int dw = std::min(px(DOCK_MAX_W, d.scale), wa.w), h = px(DOCK_H, d.scale);
  return Rect{wa.x + (int)std::lround((wa.w - dw) / 2.0), wa.y + wa.h - h, dw, h};
}
inline Rect BarRect(const Display& d, bool tall, int tallH) { return Rect{d.bounds.x, d.bounds.y, d.bounds.w, px(tall ? tallH : MB_WIN, d.scale)}; }
inline Rect IslandRect(const Display& d, bool showMenubar) {
  int w = px(ISLAND_W, d.scale), h = px(ISLAND_H, d.scale);
  return Rect{d.bounds.x + (int)std::lround((d.bounds.w - w) / 2.0), d.bounds.y + px((showMenubar ? MB_H : 0) + 4, d.scale), w, h};
}
// widgets start 20 px into the work area, but never above the menu bar (its height plus a gap) while the bar is shown
inline int WidgetsTop(const Display& d, bool showMenubar) {
  int top = d.workArea.y + px(20, d.scale); return showMenubar ? std::max(top, d.bounds.y + px(MB_H + 12, d.scale)) : top;
}
// only as tall as its cards (the page reports the height in dip, shadow margin included), never taller than the work area allows
inline Rect WidgetsRect(const Display& d, bool showMenubar, const std::string& side, int contentHdip) {
  const Rect& wa = d.workArea; int wt = WidgetsTop(d, showMenubar);
  int avail = std::max(px(60, d.scale), wa.y + wa.h - px(20, d.scale) - wt), ch = contentHdip > 0 ? px(contentHdip, d.scale) : 0;
  int h = ch > 0 ? std::max(px(24, d.scale), std::min(avail, ch)) : avail;
  int x = side == "left" ? wa.x + px(20, d.scale) : wa.x + wa.w - px(380, d.scale);
  return Rect{x, wt, px(WIDGETS_W, d.scale), h};
}
}  // namespace dgn::geo
