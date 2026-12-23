#include "fit.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace dgn::wall {
const char* const kPos[6] = {"center", "tile", "stretch", "fit", "fill", "span"};

FitR FitRect(const std::string& mode, double iw, double ih, double W, double H, double ox, double oy) {
  double w, h;
  if (mode == "fit") { double k = std::min(W / iw, H / ih); w = iw * k; h = ih * k; }
  else if (mode == "stretch") { w = W; h = H; }
  else if (mode == "center" || mode == "tile") { w = iw; h = ih; }
  else { double k = std::max(W / iw, H / ih); w = iw * k; h = ih * k; }   // fill and span: cover
  if (mode == "tile") return {0, 0, w, h, true};
  return {(W - w) / 2 - ox, (H - h) / 2 - oy, w, h, false};
}

namespace {
inline int R(double v) { return (int)std::floor(v + 0.5); }   // JS Math.round
struct Tap { int i0; std::vector<float> w; };
std::vector<Tap> Taps(int in, int out) {
  std::vector<Tap> t(out); double sc = (double)in / out;
  for (int o = 0; o < out; o++) {
    Tap& k = t[o];
    if (sc > 1.0) {  // shrinking: every source pixel under the output pixel, weighted by overlap
      double a = o * sc, b = (o + 1) * sc; int i0 = (int)std::floor(a), i1 = std::min(in - 1, (int)std::ceil(b) - 1); k.i0 = i0; double sum = 0;
      for (int i = i0; i <= i1; i++) { double w = std::min<double>(i + 1, b) - std::max<double>(i, a); if (w < 0) w = 0; k.w.push_back((float)w); sum += w; }
      for (auto& w : k.w) w = (float)(w / sum);
    } else {         // growing / same size: bilinear on pixel centres
      double c = (o + 0.5) * sc - 0.5; int i0 = (int)std::floor(c); double f = c - i0; int a = std::clamp(i0, 0, in - 1), b = std::clamp(i0 + 1, 0, in - 1);
      if (a == b) { k.i0 = a; k.w = {1.f}; } else { k.i0 = a; k.w = {(float)(1 - f), (float)f}; }
    }
  }
  return t;
}
}  // namespace

Bitmap Resize(const Bitmap& s, int w, int h) {
  Bitmap o; if (s.empty() || w <= 0 || h <= 0) return o;
  o.w = w; o.h = h; o.bgra.resize((size_t)w * h * 4);
  if (s.w == w && s.h == h) { o.bgra = s.bgra; return o; }
  auto tx = Taps(s.w, w), ty = Taps(s.h, h);
  std::vector<uint8_t> tmp((size_t)w * s.h * 4);               // horizontal pass: w x s.h
  for (int y = 0; y < s.h; y++) {
    const uint8_t* row = &s.bgra[(size_t)y * s.w * 4];
    for (int x = 0; x < w; x++) {
      const Tap& k = tx[x]; float c[4] = {0, 0, 0, 0};
      for (size_t j = 0; j < k.w.size(); j++) { const uint8_t* p = row + (size_t)(k.i0 + j) * 4; for (int q = 0; q < 4; q++) c[q] += p[q] * k.w[j]; }
      uint8_t* d = &tmp[((size_t)y * w + x) * 4]; for (int q = 0; q < 4; q++) d[q] = (uint8_t)std::clamp((int)(c[q] + 0.5f), 0, 255);
    }
  }
  for (int y = 0; y < h; y++) {
    const Tap& k = ty[y];
    for (int x = 0; x < w; x++) {
      float c[4] = {0, 0, 0, 0};
      for (size_t j = 0; j < k.w.size(); j++) { const uint8_t* p = &tmp[((size_t)(k.i0 + j) * w + x) * 4]; for (int q = 0; q < 4; q++) c[q] += p[q] * k.w[j]; }
      uint8_t* d = &o.bgra[((size_t)y * w + x) * 4]; for (int q = 0; q < 4; q++) d[q] = (uint8_t)std::clamp((int)std::lround(c[q]), 0, 255);
    }
  }
  return o;
}

static void Blit(Bitmap& dst, const Bitmap& bm, int x, int y) {   // BGRA (premultiplied) over an opaque destination, clipped
  int x0 = std::max(0, x), x1 = std::min(dst.w, x + bm.w);
  if (x1 <= x0) return;
  for (int yy = std::max(0, y); yy < std::min(dst.h, y + bm.h); yy++) {
    const uint8_t* s = &bm.bgra[((size_t)(yy - y) * bm.w + (x0 - x)) * 4]; uint8_t* d = &dst.bgra[((size_t)yy * dst.w + x0) * 4];
    for (int xx = x0; xx < x1; xx++, s += 4, d += 4) {
      if (s[3] == 255) { memcpy(d, s, 4); continue; }
      int ia = 255 - s[3]; for (int q = 0; q < 3; q++) d[q] = (uint8_t)std::min(255, s[q] + (d[q] * ia + 127) / 255); d[3] = 255;
    }
  }
}

Bitmap Paint(const Bitmap* img, const std::string& mode, const uint8_t* bg, int W, int H, int pw, int ph, const VRect* virt, const Pt* disp) {
  Bitmap out; out.w = W; out.h = H; out.bgra.assign((size_t)W * H * 4, 255);
  if (!img || img->empty()) {   // no picture: a solid colour, or (bg == nullptr) the neutral dark glass gradient
    for (int y = 0; y < H; y++) {
      double t = (double)y / std::max(1, H - 1); int c[3] = {R(34 - 14 * t), R(36 - 15 * t), R(46 - 20 * t)};
      if (bg) for (int q = 0; q < 3; q++) c[q] = bg[q];
      for (int x = 0; x < W; x++) { uint8_t* d = &out.bgra[((size_t)y * W + x) * 4]; d[0] = (uint8_t)c[2]; d[1] = (uint8_t)c[1]; d[2] = (uint8_t)c[0]; d[3] = 255; }
    }
    return out;
  }
  uint8_t b[3] = {0, 0, 0}; if (bg) for (int q = 0; q < 3; q++) b[q] = bg[q];
  for (size_t o = 0; o < out.bgra.size(); o += 4) { out.bgra[o] = b[2]; out.bgra[o + 1] = b[1]; out.bgra[o + 2] = b[0]; out.bgra[o + 3] = 255; }
  double s = (double)W / std::max(1, pw); int iw = img->w, ih = img->h;
  bool span = mode == "span" && virt && disp; double AW = span ? virt->r - virt->l : pw, AH = span ? virt->b - virt->t : ph;
  FitR r = FitRect(mode, iw, ih, AW, AH, span ? disp->x - virt->l : 0, span ? disp->y - virt->t : 0);
  if (r.tile) {
    int tw = std::max(1, R(iw * s)), th = std::max(1, R(ih * s)); Bitmap t = Resize(*img, tw, th);
    for (int y = 0; y < H; y += th) for (int x = 0; x < W; x += tw) Blit(out, t, x, y);
  } else {
    int w = std::max(1, R(r.w * s)), h = std::max(1, R(r.h * s)); Bitmap t = Resize(*img, w, h);
    Blit(out, t, R(r.x * s), R(r.y * s));
  }
  return out;
}
}  // namespace dgn::wall
