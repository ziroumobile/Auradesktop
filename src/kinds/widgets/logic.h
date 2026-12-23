// Pure widget decisions (no windows, no COM): the layout, the glass mode, the coverage test and the backer list.
// Ported 1:1 from src/main.js (widgetsTop / widgetsRect / widgetsModeFor / widgetsCovered / widgetBackerPlan).
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace dgn::wd {
struct PxRect { int x = 0, y = 0, w = 0, h = 0; bool operator==(const PxRect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; } };
constexpr int kMbH = 28;          // the menu bar's height in DIP (MB_H in main.js)
constexpr int kWinW = 360;        // widgets window width in DIP
constexpr int kSide = 20;         // gap to the work area edge
constexpr int kMargin = 16;       // shadow room below the cards (already inside the page's padding)

inline int Rnd(double v) { return (int)std::floor(v + 0.5); }   // JS Math.round

// 'backers' only for the glass look over a live wallpaper, else the page paints the wallpaper file
inline const char* ModeFor(bool live, const std::string& theme) { return (theme == "glass" || theme == "glass-white") ? "clear" : (theme == "gaussian" && live ? "backers" : "file"); }

// widgets start 20 DIP into the work area, never above the menu bar (its height plus 12) while the bar is shown on that display. All in physical px.
inline int Top(const PxRect& bounds, const PxRect& work, bool showMenubar, double scale) {
  int top = work.y + Rnd(kSide * scale);
  return showMenubar ? std::max(top, bounds.y + Rnd(kMbH * scale) + Rnd(12 * scale)) : top;
}
// The window is only as tall as its cards (page-reported content height, DIP, shadow margin included), never taller than the work area allows.
inline PxRect Layout(const PxRect& bounds, const PxRect& work, bool showMenubar, const std::string& side, double contentHDip, double scale) {
  int wt = Top(bounds, work, showMenubar, scale), pad = Rnd(kSide * scale);
  int avail = std::max(Rnd(60 * scale), work.y + work.h - pad - wt);
  PxRect r; r.w = Rnd(kWinW * scale); r.y = wt;
  r.x = side == "left" ? work.x + pad : work.x + work.w - Rnd(380 * scale);
  r.h = contentHDip > 0 ? std::max(Rnd(24 * scale), std::min(avail, Rnd(contentHDip * scale))) : avail;
  return r;
}

struct Cover { PxRect r; bool max = false, main = true; };
// A main window covering >= 90 % of the widgets rectangle, or any maximised one overlapping it, or a fullscreen app on its display: not in view.
inline bool Covered(const std::vector<Cover>& zs, const PxRect& w, bool fullscreenOnDisplay, bool windowVisible) {
  if (!windowVisible || fullscreenOnDisplay) return true;
  double area = (double)w.w * w.h;
  for (auto& z : zs) {
    if (!z.main) continue;
    int iw = std::min(z.r.x + z.r.w, w.x + w.w) - std::max(z.r.x, w.x), ih = std::min(z.r.y + z.r.h, w.y + w.h) - std::max(z.r.y, w.y);
    if (iw <= 0 || ih <= 0) continue;
    if (z.max || (double)iw * ih >= area * 0.9) return true;
  }
  return false;
}

struct Card { double l = 0, t = 0, w = 0, h = 0, r = 0; };   // page-reported, css px relative to the window
struct Backer { std::string kind; PxRect rect; double radius = 0; };
// one native backer per reported card: kind wc0..wcN, screen px = window origin + css px * scale, radius scaled the same way
inline std::vector<Backer> BackerPlan(const std::vector<Card>& cards, const PxRect& win, double scale) {
  std::vector<Backer> out; int i = 0;
  for (auto& c : cards) {
    Backer b; b.kind = "wc" + std::to_string(i++);
    b.rect = {win.x + Rnd(c.l * scale), win.y + Rnd(c.t * scale), Rnd(c.w * scale), Rnd(c.h * scale)}; b.radius = c.r * scale; out.push_back(b);
  }
  return out;
}
}  // namespace dgn::wd
