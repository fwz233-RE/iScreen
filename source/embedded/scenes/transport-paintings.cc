/* Native ports of switchback-dusk-drive, viaduct-steam-train,
 * autumn-road-cyclist and canal-golden-hour from the Studio MIT library.
 * Immutable artwork only is baked; motion retains original time and order.
 *
 * MIT License
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED
 * "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
 * LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 * WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
#include "pilot-scene-native.h"
#include <initializer_list>
#include <stdlib.h>

namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
struct Random {
  uint32_t a;
  double next() {
    a += 0x6d2b79f5u;
    uint32_t t = (a ^ (a >> 15)) * (a | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return double(t ^ (t >> 14)) / 4294967296.;
  }
};
struct Point {
  double x, y;
};
struct Star {
  int x, y;
  double start;
  bool big;
};
struct Leaf {
  double x, speed, phase, sway;
  int col;
  bool big;
};
struct State {
  Painting f;
  uint8_t layer[N];
  int8_t adj[N];
  double palette_luma[ISCREEN_SCENE_PALETTE_COLORS];
};
// These original painters cache a bin's first floating-point color, unlike
// scene.js's integer encoder. Keep that cache and its row-major encounter
// order.
void finish(State &s, const float *pal, const uint32_t *packed, int count,
            int low, uint8_t *grid) {
  static const float coverage[] = {.135f, .257f, .378f, .51f,
                                   .635f, .757f, .878f, 1};
  if (s.f.first_frame) {
    for (int k = 0; k < count; ++k) {
      s.palette_luma[k] = (.2126 * pal[k * 3] + .7152 * pal[k * 3 + 1] +
                           .0722 * pal[k * 3 + 2]) / 255;
    }
  }
  const auto encode = [&](int i, const float *p) {
    const float r = p[i * 3], g = p[i * 3 + 1], b = p[i * 3 + 2];
    const int key =
        ((int(r) >> 3) << 10) | ((int(g) >> 3) << 5) | (int(b) >> 3);
    int k = s.f.nearest[key];
    if (k == 255) {
      double best = 1e30;
      for (int j = 0; j < count; ++j) {
        const double dr = double(pal[j * 3]) - r;
        const double dg = double(pal[j * 3 + 1]) - g;
        const double db = double(pal[j * 3 + 2]) - b;
        const double d = dr * dr * .3 + dg * dg * .59 + db * db * .11;
        if (d < best) {
          best = d;
          k = j;
        }
      }
      s.f.nearest[key] = uint8_t(k);
    }
    const float y = (.2126f * r + .7152f * g + .0722f * b) * (1.0f / 255);
    const float ramp = 5.5f + (y - float(s.palette_luma[k])) * 12.0f;
    int step = int(floorf(ramp));
    bool bright = y > .86f;
    const float fraction = ramp - step;
    constexpr float edge_margin = 1.0f / 32768;
    if (fabsf(y - .86f) < edge_margin ||
        (step + s.adj[i] >= low && step + s.adj[i] <= 7 &&
         (fraction < edge_margin || fraction > 1.0f - edge_margin))) {
      const double exact_y = (.2126 * r + .7152 * g + .0722 * b) / 255;
      bright = exact_y > .86;
      step = roundjs(5 + (exact_y - s.palette_luma[k]) * 12);
    }
    const int adjusted = step + s.adj[i];
    const int level = bright ? 7 : adjusted < low ? low : adjusted > 6 ? 6 : adjusted;
    const unsigned swatch = unsigned(k) * 8U + unsigned(level);
    if (!s.f.first_frame) {
      const unsigned prior = s.f.cell_palette_level[i];
      if (prior == swatch)
        return;
      --s.f.palette_counts[prior];
    }
    ++s.f.palette_counts[swatch];
    s.f.cell_palette_level[i] = uint16_t(swatch);
  };
  for (int word = 0; word < N / 32; ++word) {
    const uint32_t active = s.f.touched[word];
    uint32_t dirty = s.f.first_frame ? UINT32_MAX : s.f.previous[word] | active;
    s.f.previous[word] = active;
    while (dirty) {
      const int bit = __builtin_ctz(dirty);
      const float *source = (active & (UINT32_C(1) << bit)) ? s.f.rgb : s.f.background;
      encode(word * 32 + bit, source);
      dirty &= dirty - 1U;
    }
  }
  s.f.first_frame = false;
  static const iscreen_scene_tone_t tone = {W, H, true, 0, 0, 0, .82f, 0, 0};
  iscreen_scene_halftone_palette(s.f.cell_palette_level, &tone, packed, count,
                                 coverage, s.f.palette_counts, grid);
}
void start(State &s) {
  s.f.begin();
  memset(s.adj, 0, sizeof s.adj);
}
void add(State &s, double x, double y, uint32_t c, double alpha = 1,
         int level = 0, const uint8_t *mask = nullptr) {
  const int xx = roundjs(x), yy = roundjs(y);
  if (xx < 0 || yy < 0 || xx >= W || yy >= H ||
      (mask && mask[yy * W + xx] == 6))
    return;
  s.f.add(xx, yy, color(c), alpha);
  if (level)
    s.adj[yy * W + xx] = int8_t(level);
}
// canvas() uses ToInt32 rather than Math.round, including negative fractions.
void put_trunc(State &s, double x, double y, uint32_t c) {
  s.f.put(int(x), int(y), color(c));
}
void add_trunc(State &s, double x, double y, uint32_t c, double a) {
  s.f.add(int(x), int(y), color(c), a);
}
double picture_hash(int a, int b) {
  uint32_t h =
      (uint32_t(a) * 374761393u + uint32_t(b) * 668265263u) * 1274126177u;
  h ^= h >> 15;
  return double((h * 2246822519u) ^ (h >> 13)) / 4294967296.;
}

namespace switchback {
#include "switchback-dusk-drive.inc"
struct Scene : State {
  Point path[2048];
  double len[2048];
  int count, stars_count;
  Star stars[60];
};
void reset(void *p) {
  Scene &s = *static_cast<Scene *>(p);
  s.f.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
  s.f.reset_layer(base_layer_deflate, sizeof base_layer_deflate, s.layer);
  const Point road[] = {{124, 52}, {92, 55},  {138, 59}, {78, 64},  {150, 71},
                        {60, 80},  {168, 92}, {40, 108}, {-10, 118}};
  s.count = 0;
  for (int i = 1; i < 9; ++i) {
    const Point a = road[i - 1], b = road[i];
    const int n = int(ceil(hypot(b.x - a.x, b.y - a.y) * 2));
    for (int j = 0; j < n; ++j)
      s.path[s.count++] = {lerp(a.x, b.x, double(j) / n),
                           lerp(a.y, b.y, double(j) / n)};
  }
  for (int pass = 0; pass < 6; ++pass)
    for (int i = 1; i < s.count - 1; ++i) {
      s.path[i].x = (s.path[i - 1].x + s.path[i].x * 2 + s.path[i + 1].x) / 4;
      s.path[i].y = (s.path[i - 1].y + s.path[i].y * 2 + s.path[i + 1].y) / 4;
    }
  s.len[0] = 0;
  for (int i = 1; i < s.count; ++i)
    s.len[i] = s.len[i - 1] + hypot(s.path[i].x - s.path[i - 1].x,
                                    s.path[i].y - s.path[i - 1].y);
  Random r = {4};
  s.stars_count = 0;
  for (int i = 0; i < 60; ++i) {
    const int x = int(floor(r.next() * W)), y = int(floor(r.next() * 30));
    if (s.layer[y * W + x] == 1) {
      const double t = 2 + r.next() * 20;
      const bool big = r.next() < .2;
      s.stars[s.stars_count++] = {x, y, t, big};
    }
  }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  Scene &s = *static_cast<Scene *>(p);
  if (!s.f.valid_background)
    return false;
  start(s);
  const double t = us / 1e6, ct = fmod(t, 30), fade = clamp((30 - ct) / 3);
  for (int i = 0; i < s.stars_count; ++i) {
    const Star &v = s.stars[i];
    const double a = clamp((ct - v.start) / 2) * fade;
    if (a <= 0)
      continue;
    add_trunc(s, v.x, v.y, v.big ? 0xe8e8f8 : 0xc8c8e8, a);
    if (v.big) {
      add_trunc(s, v.x + 1, v.y, 0xc8c8e8, a * .6);
      add_trunc(s, v.x, v.y + 1, 0xc8c8e8, a * .6);
    }
  }
  const double phases[] = {0, .37, .7, .15};
  const int dirs[] = {1, 1, -1, -1};
  const double total = s.len[s.count - 1];
  for (int car = 0; car < 4; ++car) {
    const int dir = dirs[car];
    const double u = fmod(phases[car] + t / 40, 1),
                 distance =
                     clamp((dir > 0 ? u : 1 - u) * total, 0, total - .01);
    int lo = 0, hi = s.count - 1;
    while (hi - lo > 1) {
      const int m = (lo + hi) >> 1;
      if (s.len[m] <= distance)
        lo = m;
      else
        hi = m;
    }
    const Point a = s.path[lo],
                b = s.path[lo + 3 < s.count ? lo + 3 : s.count - 1];
    const double fx = (b.x - a.x) * dir, fy = (b.y - a.y) * dir,
                 fl = hypot(fx, fy), nx = fx / (fl ? fl : 1),
                 ny = fy / (fl ? fl : 1), scale = .6 + (a.y - 50) / 30, x = a.x,
                 y = a.y - .5;
    if (dir > 0) {
      for (int r = 1; r < 6 + scale * 6; ++r)
        for (double w = -r * .35; w <= r * .35; w += .5) {
          const int bx = int(floor(x + nx * r - ny * w)),
                    by = int(floor(y + ny * r + nx * w));
          if (bx >= 0 && bx < W && by >= 0 && by < H &&
              s.layer[by * W + bx] == 3)
            add_trunc(s, bx, by, 0xffe0a0, .55 * (1 - r / (7 + scale * 6)));
        }
      put_trunc(s, x, y, 0xfff6dc);
      put_trunc(s, x + nx, y + ny, 0xfff6dc);
      if (scale > 1.4)
        put_trunc(s, x - ny, y + nx, 0xfff6dc);
      put_trunc(s, x - nx * 2, y - ny * 2, 0xa02a30);
    } else {
      put_trunc(s, x, y, 0xff3a30);
      put_trunc(s, x - ny, y + nx, 0xff3a30);
      put_trunc(s, x + nx * 2, y + ny * 2, 0xffb860);
      for (int k = 1; k < 5; ++k)
        add_trunc(s, floor(x - nx * k), floor(y - ny * k), 0xa02a30,
                  .5 - k * .1);
    }
  }
  finish(s, palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 3,
         grid);
  return true;
}
} // namespace switchback

namespace canal {
#include "canal-golden-hour.inc"
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  if (!s.f.valid_background)
    return false;
  start(s);
  const double t = us / 1e6;
  for (int i = 0; i < 46; ++i) {
    const double a = picture_hash(i, 1), b = picture_hash(i, 2),
                 c = picture_hash(i, 3), v = b * b, L = 2 + v * 9;
    const int y = int(floor(62 + v * 45));
    const double x0 =
        fmod(fmod(a * W + t * (1 + v * 3) * (c > .5 ? 1 : -1), W) + W, W);
    for (int k = 0; k < L; ++k) {
      const int x = int(floor(x0 + k)) % W;
      if (s.layer[y * W + x] == 2)
        add_trunc(s, x, y, c > .35 ? 0x3a4a50 : 0xd0a464, .7);
    }
  }
  const uint32_t linen[] = {0xd4ccbc, 0xc84a3c, 0x4a6aa8, 0xe8d080, 0xd4ccbc};
  for (int li = 0; li < 2; ++li) {
    const double d = li ? .3 : .5;
    const int xa = roundjs(76 * (1 - d)), xb = W - xa, n = roundjs(6 + d * 6);
    const double ya = lerp(-30, 24, 1 - d) + 18 + d * 16, sag = 6 * d + 2;
    for (int x = xa; x <= xb; ++x) {
      const double u = double(x - xa) / (xb - xa);
      put_trunc(s, x, ya + sin(u * PI) * sag, 0x3e2620);
    }
    for (int k = 0; k < n; ++k) {
      const double u = (k + .7) / (n + .4), x = lerp(xa, xb, u),
                   y = ya + sin(u * PI) * sag,
                   sway = sin(t * 1.6 + k * .9 + li) * (.6 + d);
      const int w = roundjs(2 + d * 3 + picture_hash(k, li) * 2),
                h = roundjs(2 + d * 5 + picture_hash(k, li + 5) * 2);
      for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
          put_trunc(s, x + i + sway * (double(j) / h), y + 1 + j,
                    linen[(k + li * 2) % 5]);
    }
  }
  const double gx = lerp(-70, W + 70, fmod(t, 34) / 34), gy = 98,
               xl = 76 * (1 - .8) + 2, xr = W - xl;
  for (int i = -30; i <= 30; ++i) {
    const int x = roundjs(gx + i);
    if (x < xl || x > xr)
      continue;
    const double e = abs(i) / 30., lift = pow(e, 4) * 7,
                 th = fmax(1, 3 * (1 - e * e));
    for (int j = 0; j < th; ++j)
      put_trunc(s, x, gy - lift - j, 0x140c0a);
    if (i > 27)
      for (int j = 0; j < 4; ++j)
        put_trunc(s, x, gy - lift - j, 0x140c0a);
  }
  for (int k = 1; k < 30; ++k) {
    const int x = roundjs(gx - 30 - k);
    if (x >= xl && x <= xr)
      add_trunc(s, x, gy + 1, 0xd0a464, .6 - k / 60.);
  }
  const int sx = roundjs(gx - 30 * .62);
  const double sy = gy - 3;
  if (sx >= xl && sx <= xr) {
    for (double y = sy - 14; y < sy; ++y)
      for (int x = sx - 1; x <= sx + 1; ++x)
        if (y > sy - 12 || x == sx)
          put_trunc(s, x, y, 0x140c0a);
    for (int x = sx - 3; x <= sx + 3; ++x)
      put_trunc(s, x, sy - 15, 0x140c0a);
    for (int x = sx - 2; x <= sx + 2; ++x)
      put_trunc(s, x, sy - 16, 0x140c0a);
    const double oa = sin(t * 1.3) * .25 + .5;
    for (int r = 0; r < 20; ++r) {
      const double ox = sx + 2 + sin(oa) * r * .6;
      if (ox >= xl && ox <= xr)
        put_trunc(s, ox, sy - 9 + r, 0x140c0a);
    }
  }
  finish(s, palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 3,
         grid);
  return true;
}
} // namespace canal

namespace viaduct {
#include "viaduct-steam-train.inc"
double head(double t) {
  return fmod(fmod(t * 12 + 120, W + 140) + W + 140, W + 140);
}
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
void rect(State &s, double x0, int y0, double x1, int y1, uint32_t rgb) {
  const Color fill = color(rgb);
  const int left = int(fmax(0, floor(x0)));
  const int right = int(fmin(W - 1, floor(x1)));
  for (int y = y0; y <= y1; ++y) {
    for (int x = left; x <= right; ++x) {
      const int cell = y * W + x;
      if (s.layer[cell] != 6) s.f.add_cell(cell, fill, 1.0f);
    }
  }
}
void wheels(State &s, double x0, double x1, int r, double t) {
  for (double x = x0 + 2; x <= x1 - 2; x += r) {
    add(s, x, 56, 0x15131a, 1, 0, s.layer);
    add(s, x + 1, 56, ((int(x + floor(t * 8))) & 1) ? 0x9a3e2e : 0x2a2630, 1, 0,
        s.layer);
  }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  if (!s.f.valid_background)
    return false;
  start(s);
  const double t = us / 1e6;
  const Color mist = color(0xd6dde0);
  const float drift = float(t * .09);
  for (int y = 60; y < 90; ++y) {
    const float strength = (1.0f - abs(y - 74) * (1.0f / 16)) * .6f;
    const float noise_y = y * (1.0f / 5);
    for (int x = 0; x < W; ++x) {
      const int cell = y * W + x;
      if (s.layer[cell] != 3 && s.layer[cell] != 4)
        continue;
      const float noise = fbm3_fast(x * (1.0f / 26) - drift, noise_y, 31);
      const float opacity = fminf(1.0f, (noise - .5f) * 2.4f) * strength;
      if (opacity > .03f)
        s.f.add_cell(cell, mist, opacity);
    }
  }
  const double hx = head(t), Y = 56;
  for (int k = 0; k < 4; ++k) {
    const double x1 = hx - 36 - k * 20, x0 = x1 - 18;
    rect(s, x0, Y - 9, x1, Y - 1, 0x6e2622);
    rect(s, x0 + 1, Y - 10, x1 - 1, Y - 10, 0x2a2630);
    rect(s, x0, Y - 3, x1, Y - 3, 0x2a2630);
    for (double wx = x0 + 2; wx < x1 - 2; wx += 4)
      rect(s, wx, Y - 7, wx + 1, Y - 5, 0xf0c878);
    wheels(s, x0, x1, 5, t);
    rect(s, x1 + 1, Y - 4, x1 + 1, Y - 3, 0x15131a);
  }
  rect(s, hx - 34, Y - 7, hx - 24, Y - 1, 0x2a2630);
  rect(s, hx - 34, Y - 8, hx - 24, Y - 8, 0x15131a);
  wheels(s, hx - 34, hx - 24, 4, t);
  rect(s, hx - 23, Y - 12, hx - 16, Y - 1, 0x15131a);
  rect(s, hx - 24, Y - 13, hx - 15, Y - 13, 0x2a2630);
  rect(s, hx - 22, Y - 10, hx - 19, Y - 8, 0xf0c878);
  rect(s, hx - 16, Y - 8, hx - 2, Y - 2, 0x15131a);
  rect(s, hx - 16, Y - 6, hx - 2, Y - 6, 0x9a3e2e);
  rect(s, hx - 2, Y - 8, hx, Y - 1, 0x2a2630);
  rect(s, hx - 6, Y - 13, hx - 4, Y - 9, 0x15131a);
  rect(s, hx - 7, Y - 14, hx - 3, Y - 14, 0x15131a);
  rect(s, hx - 12, Y - 10, hx - 10, Y - 9, 0x2a2630);
  for (int j = 0; j < 3; ++j)
    rect(s, hx + 1 + j, Y - 2 + j, hx + 1 + j, Y - 2 + j, 0x15131a);
  for (double x = hx - 15; x <= hx - 3; x += 4) {
    add(s, x, Y, 0x15131a, 1, 0, s.layer);
    add(s, x + 1, Y, 0x15131a, 1, 0, s.layer);
    add(s, x + 2, Y - 1, 0x9a3e2e, 1, 0, s.layer);
  }
  wheels(s, hx - 23, hx - 16, 4, t);
  for (int n = int(floor((t - 6.5) / .3)); n <= t / .3; ++n) {
    const double te = n * .3, a = t - te;
    if (a < 0 || a > 6.5)
      continue;
    const double cx = head(te) - 5 - a * 3.2,
                 cy = Y - 15 - a * 4.2 + a * a * .28, r = 1.6 + a * 1.25,
                 fade = (1 - a / 6.5) * (a < .3 ? a / .3 : 1);
    const Color smoke = color(a < 1.5 ? 0xe0dcd4 : a < 3.5 ? 0xc8c6c4 : 0xaeb0b6);
    const int first_y = int(fmax(0, floor(cy - r)));
    const int last_y = int(fmin(H - 1, floor(cy + r)));
    const int first_x = int(fmax(0, floor(cx - r * 1.3)));
    const int last_x = int(fmin(W - 1, floor(cx + r * 1.3)));
    const float strength = float(fade * .85);
    if (strength <= .04f) continue;
    for (int y = first_y; y <= last_y; ++y) {
      const float dy = y - float(cy);
      for (int x = first_x; x <= last_x; ++x) {
        const int cell = y * W + x;
        if (s.layer[cell] == 6) continue;
        const float dx = (x - float(cx)) * (1.0f / 1.3f);
        const float opacity = fminf(1.0f, (float(r) - sqrtf(dx * dx + dy * dy)) * (1.0f / 1.6f)) * strength;
        if (opacity > .04f) {
          s.f.add_cell(cell, smoke, opacity);
          if (opacity > .5f) s.adj[cell] = 1;
        }
      }
    }
  }
  finish(s, palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 2,
         grid);
  return true;
}
} // namespace viaduct

namespace autumn {
#include "autumn-road-cyclist.inc"
struct Scene : State {
  Leaf leaves[46];
};
const uint32_t leaf_colors[] = {0xc8401e, 0xe2622a, 0xf08834, 0xf6ac40,
                                0xfcd060};
void reset(void *p) {
  Scene &s = *static_cast<Scene *>(p);
  s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
  Random r = {5};
  for (auto &v : s.leaves) {
    v.x = r.next() * W;
    v.speed = 4 + r.next() * 6;
    v.phase = r.next() * 100;
    v.sway = 3 + r.next() * 6;
    v.col = int(floor(r.next() * 5));
    v.big = r.next() > .7;
  }
}
void seg(State &s, double x0, double y0, double x1, double y1,
         uint32_t c = 0x120806, int th = 0) {
  const int n = int(ceil(fmax(fabs(x1 - x0), fabs(y1 - y0)) * 1.5)) + 1;
  for (int i = 0; i <= n; ++i) {
    const double x = lerp(x0, x1, double(i) / n),
                 y = lerp(y0, y1, double(i) / n);
    add(s, x, y, c, 1, -1, s.layer);
    if (th)
      add(s, x + 1, y, c, 1, -1, s.layer);
  }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  Scene &s = *static_cast<Scene *>(p);
  if (!s.f.valid_background)
    return false;
  start(s);
  const double t = us / 1e6, cx = lerp(-30, W + 30, fmod(t, 16) / 16), gy = 92,
               r = 5.2, rear = cx - 9, front = cx + 9, wy = gy - r;
  for (double wx : {rear, front}) {
    for (int k = 0; k < 40; ++k) {
      const double a = k / 40. * PI * 2;
      add(s, wx + cos(a) * r, wy + sin(a) * r, 0x120806, 1, -1, s.layer);
    }
    for (int k = 0; k < 3; ++k) {
      const double a = -t * 9 + k * PI / 3;
      seg(s, wx - cos(a) * r, wy - sin(a) * r, wx + cos(a) * r,
          wy + sin(a) * r);
    }
  }
  const Point crank = {cx - 1, wy}, seat = {cx - 4, wy - 9},
              bar = {cx + 6, wy - 10};
  seg(s, rear, wy, crank.x, crank.y);
  seg(s, rear, wy, seat.x, seat.y);
  seg(s, seat.x, seat.y, crank.x, crank.y, 0x120806, 1);
  seg(s, seat.x, seat.y + 1, bar.x - 1, bar.y + 2);
  seg(s, crank.x, crank.y, bar.x - 1, bar.y + 2, 0x120806, 1);
  seg(s, bar.x, bar.y, front, wy, 0x120806, 1);
  seg(s, bar.x, bar.y, bar.x + 2, bar.y - 1);
  const Point hip = {seat.x, seat.y - 2}, sh = {cx + 2, wy - 18},
              head = {cx + 4, wy - 21};
  seg(s, hip.x, hip.y, sh.x, sh.y, 0x120806, 1);
  seg(s, hip.x - 1, hip.y, sh.x - 1, sh.y);
  for (int yy = -2; yy <= 1; ++yy)
    for (int xx = -1; xx <= 2; ++xx)
      if (xx * xx + yy * yy < 4)
        add(s, head.x + xx, head.y + yy, 0x120806, 1, -1, s.layer);
  seg(s, sh.x - 1, sh.y + 1, cx - 3, sh.y + 3, 0x8a1e18);
  seg(s, sh.x - 1, sh.y + 2, cx - 4 - sin(t * 5), sh.y + 4, 0x8a1e18);
  seg(s, sh.x, sh.y + 1, bar.x + 1, bar.y - 1);
  for (int side = 0; side < 2; ++side) {
    const double a = t * 5.5 + side * PI;
    const Point pd = {crank.x + cos(a) * 3, crank.y + sin(a) * 3},
                mid = {lerp(hip.x, pd.x, .5) + 3, lerp(hip.y, pd.y, .5) - 1};
    seg(s, hip.x, hip.y, mid.x, mid.y, 0x120806, 1);
    seg(s, mid.x, mid.y, pd.x, pd.y);
    seg(s, pd.x - 1, pd.y, pd.x + 1, pd.y);
  }
  for (int x = int(floor(rear - 4)); x < front + 6; ++x)
    add(s, x, gy + 1, 0x7e6656, .7, 0, s.layer);
  for (const auto &v : s.leaves) {
    const double y = fmod(t * v.speed + v.phase * 7, H + 10) - 5,
                 x = fmod(
                     fmod(v.x + sin(t * .9 + v.phase) * v.sway - t * 2.5, W) +
                         W,
                     W);
    const bool flip = sin(t * 3 + v.phase) > 0;
    const uint32_t c = leaf_colors[v.col];
    add(s, x, y, c, 1, 1);
    if (v.big) {
      add(s, x + (flip ? 1 : 0), y + (flip ? 0 : 1), c, 1, 1);
      add(s, x + 1, y + 1, c, .8);
    } else
      add(s, x + (flip ? 1 : 0), y + (flip ? 0 : 1), c, .8);
  }
  finish(s, palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 2,
         grid);
  return true;
}
} // namespace autumn
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_switchback_dusk_drive = {
    "switchback-dusk-drive", sizeof(switchback::Scene), switchback::reset,
    switchback::render};
extern "C" const iscreen_scene_program_t iscreen_scene_canal_golden_hour = {
    "canal-golden-hour", sizeof(State), canal::reset, canal::render};
extern "C" const iscreen_scene_program_t iscreen_scene_viaduct_steam_train = {
    "viaduct-steam-train", sizeof(State), viaduct::reset, viaduct::render};
extern "C" const iscreen_scene_program_t iscreen_scene_autumn_road_cyclist = {
    "autumn-road-cyclist", sizeof(autumn::Scene), autumn::reset,
    autumn::render};
