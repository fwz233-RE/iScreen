/* Native ports of Studio mountain-sunrise, floating-islands and himalaya-peaks.
 * Source: sibling iScreen-Animation-Studio/library/pieces (ASCII Magic).
 * Caller-owned bounded storage, C++11, original draw order and live motion.
 * MIT License
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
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
namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
// Float noise keeps hot octave arithmetic on the Cortex-M33 FPU.
inline float motion_fbm(float x, float y, int oct, int seed) {
  float v = 0, amp = .5f, norm = 0;
  for (int i = 0; i < oct; ++i) {
    v += amp * noise_fast(x, y, seed + i * 17);
    norm += amp;
    amp *= .5f;
    x *= 2;
    y *= 2;
  }
  return v / norm;
}
struct Random {
  uint32_t a;
  double next() {
    a += UINT32_C(0x6d2b79f5);
    uint32_t t = a;
    t = (t ^ (t >> 15)) * (t | 1U);
    t ^= t + (t ^ (t >> 7)) * (t | 61U);
    return (t ^ (t >> 14)) / 4294967296.0;
  }
};
uint32_t shade(double v) {
  const uint32_t chars[] = {0x2591, 0x2592, 0x2593, 0x2588};
  return chars[v <= 0 ? 0 : v >= 1 ? 3 : int(floor(v * 4))];
}
inline float clampf(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
struct Grid {
  iscreen_scene_cell_t cells[100 * 36];
  uint32_t pal[64];
  int cols;
  void put(int x, int y, uint32_t ch, uint32_t rgb) {
    if (x >= 0 && x < cols && y >= 0 && y < 36)
      cells[y * cols + x] = {rgb, iscreen_scene_ink(ch)};
  }
  uint32_t group(int start, int n, float v) const {
    return pal[start + (v <= 0 ? 0 : v >= 1 ? n - 1 : int(v * n))];
  }
  void put(double xx, double yy, uint32_t ch, uint32_t rgb) {
    const int x = int(floor(xx)), y = int(floor(yy));
    if (x >= 0 && x < cols && y >= 0 && y < 36)
      cells[y * cols + x] = {rgb, iscreen_scene_ink(ch)};
  }
  void text(double x, double y, const uint32_t *chars, int n, uint32_t rgb) {
    for (int i = 0; i < n; ++i)
      put(x + i, y, chars[i], rgb);
  }
  uint32_t group(int start, int n, double v) const {
    return pal[start + (v <= 0 ? 0 : v >= 1 ? n - 1 : int(floor(v * n)))];
  }
  void gradient(int start, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
      const double t = (double(i) / (n - 1)) * (count - 1);
      const int j = int(fmin(count - 2, floor(t)));
      uint32_t rgb = 0;
      for (int shift = 0; shift <= 16; shift += 8)
        rgb |= uint32_t(roundjs(lerp((stops[j] >> shift) & 255,
                                     (stops[j + 1] >> shift) & 255, t - j)))
               << shift;
      pal[start + i] = rgb;
    }
  }
  void finish(uint8_t *out) {
    const iscreen_scene_tone_t tone = {
        unsigned(cols), 36, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, out);
  }
};
namespace sunrise {
struct Bird {
  double x, y, sp, p;
};
struct State {
  Grid g;
  float ridge[5][96], tex[96 * 36];
  int8_t layer[96 * 36];
  Bird birds[5];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  g.cols = 96;
  const uint32_t sky[] = {0x1b1f4d, 0x3f3a7a, 0x8a4f86,
                          0xd9637a, 0xf59a5f, 0xffd27f},
                 sun[] = {0xffc15e, 0xfff6cf};
  const uint32_t ranges[][3] = {{0xb08aae, 0xe7b9c0, 0xffd9c4},
                                {0x7a5f99, 0xb98aae, 0xf2b8a8},
                                {0x4a3c78, 0x7d5f98, 0xd9928e},
                                {0x272452, 0x473e70, 0xa8687a},
                                {0x0d0f26, 0x211f42, 0x6e4660}},
                 mist[] = {0xc9a3bd, 0xf6dcd6};
  g.gradient(0, 14, sky, 6);
  g.gradient(14, 4, sun, 2);
  for (int i = 0; i < 5; ++i)
    g.gradient(18 + i * 5, 5, ranges[i], 3);
  g.gradient(43, 4, mist, 2);
  g.pal[47] = 0x1c1530;
  const int base[] = {17, 21, 25, 29, 33}, amp[] = {12, 11, 10, 8, 6};
  const double freq[] = {.04, .05, .06, .075, .09};
  for (int i = 0; i < 5; ++i)
    for (int x = 0; x < 96; ++x) {
      const double n = fbm(x * freq[i] + i * 31, i * 7.3, 4, i),
                   sharp =
                       1 -
                       fabs(2 * noise(x * freq[i] * .7 + 9 * i, i, 50 + i) - 1);
      s.ridge[i][x] = float(base[i] - amp[i] * (.35 * n + .65 * sharp * sharp));
    }
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 96; ++x) {
      const int at = x + y * 96;
      s.tex[at] = float(fbm(x * .18, y * .35, 3, 3));
      s.layer[at] = -1;
      for (int i = 4; i >= 0; --i)
        if (y >= s.ridge[i][x]) {
          s.layer[at] = int8_t(i);
          break;
        }
    }
  Random r = {11};
  for (auto &b : s.birds) {
    b.x = r.next() * 96;
    b.y = 3 + r.next() * 9;
    b.sp = 2 + r.next() * 2;
    b.p = r.next() * 2 * PI;
  }
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  const float t = us / 1000000.0f;
  const float ph = (t / 40) * 2 * PI, sx = 96 * .58f, sy = 11 - 6 * sinf(ph),
              lift = clampf((16 - sy) / 10);
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 96; ++x) {
      if (s.layer[x + y * 96] >= 0)
        continue;
      const float dx = (x - sx) / 2, dy = y - sy, d = hypotf(dx, dy),
                  ray = .5f + .5f * sinf(atan2f(dy, dx) * 14 + t * .25f),
                  cloud = motion_fbm(x * .03f + t * .03f, y * .2f, 3, 5);
      const float v = clampf(
          .15f + (y / 22.0f) * .55f + expf(-d / 12) * (.4f + lift * .3f) +
          ray * expf(-d / 26) * .12f + (cloud - .5f) * .35f + lift * .1f);
      g.put(x, y, d < 5 ? 0x2588 : shade(.35f + v * .65f),
            d < 5 ? g.group(14, 4, 1.2f - d / 5) : g.group(0, 14, v));
    }
  for (int x = 0; x < 96; ++x)
    for (int y = 0; y < 36; ++y) {
      const int at = x + y * 96, i = s.layer[at];
      if (i < 0)
        continue;
      const float *r = s.ridge[i];
      const float slope =
                      (float(r[x < 95 ? x + 1 : 95]) - r[x > 0 ? x - 1 : 0]) *
                      (sx > x ? 1 : -1),
                  depth = y - r[x];
      float v = .35f + slope * .25f + (s.tex[at] - .5f) * .5f - depth * .03f +
                lift * .1f;
      if (depth < 1 && slope > 0)
        v = .92f + lift * .1f;
      v = clampf(v);
      g.put(x, y, shade(.4f + v * .6f), g.group(18 + i * 5, 5, v));
      if (i < 4) {
        const float m =
            clampf((depth - 2) / 6) *
            motion_fbm(x * .06f - t * .12f * (i + 1), y * .4f + i * 3, 3, 9);
        if (m > .34f)
          g.put(x, y,
                m > .52f   ? 0x2593
                : m > .42f ? 0x2592
                           : 0x2591,
                g.group(43, 4, m * 1.6f - .4f + lift * .2f));
      }
    }
  for (const auto &b : s.birds) {
    const float x = fmodf(b.x + t * b.sp, 106) - 5,
                y = b.y + sinf(t * .7f + b.p) * .8f;
    const uint32_t ch = sinf(t * 8 + b.p) > 0 ? 'v' : '-';
    g.put(x, y, ch, g.pal[47]);
    g.put(x + 1, y, ch, g.pal[47]);
  }
  g.finish(out);
  return true;
}
} // namespace sunrise
namespace islands {
struct Island {
  int cx, y, w, d;
  double ph;
  int falls, trees[3], nt, top[35], bot[35];
  uint8_t rock[3][35][20];
};
struct Far {
  double x, y, w;
};
struct State {
  Grid g;
  Island islands[4];
  Far far[3];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  g.cols = 100;
  const uint32_t sky[] = {0x2a6ac8, 0x4a8ee0, 0x7ab4f0, 0xb4d8fa, 0xe4f2ff},
                 cloud[] = {0x9ab4d8, 0xc8daf0, 0xeef6ff, 0xffffff},
                 rock[] = {0x1e1a24, 0x3a2e34, 0x6a5040, 0x9a7652, 0xc4a070};
  g.gradient(0, 12, sky, 5);
  g.gradient(12, 5, cloud, 4);
  g.gradient(21, 8, rock, 5);
  const uint32_t grass[] = {0x2a7a2a, 0x4aa83a, 0x8ad25a, 0xc4f07a},
                 tail[] = {0x1a5a2a, 0x2e8a3a, 0x5ac04a, 0x5a3a22, 0x8ac8f0,
                           0xd0eeff, 0xffffff, 0x7a9ac8, 0x9ab8e0};
  memcpy(g.pal + 17, grass, sizeof grass);
  memcpy(g.pal + 29, tail, sizeof tail);
  struct IslandSettings {
    int cx, y, width, depth;
    double phase;
    int falls, trees[3], tree_count;
  };
  static constexpr IslandSettings initial[] = {
      {26, 13, 17, 13, 0, 1, {-9, -3, 4}, 3},
      {72, 8, 13, 10, 2, -1, {-4, 3, 7}, 3},
      {86, 20, 7, 6, 4, 0, {0, 0, 0}, 1},
      {50, 22, 6, 5, 1, 1, {-1, 0, 0}, 1},
  };
  for (unsigned i = 0; i < sizeof initial / sizeof *initial; ++i) {
    const auto &settings = initial[i];
    auto &island = s.islands[i];
    island.cx = settings.cx;
    island.y = settings.y;
    island.w = settings.width;
    island.d = settings.depth;
    island.ph = settings.phase;
    island.falls = settings.falls;
    island.nt = settings.tree_count;
    memcpy(island.trees, settings.trees, sizeof island.trees);
  }
  for (auto &a : s.islands)
    for (int i = -a.w; i <= a.w; ++i) {
      const double u = fabs(double(i)) / a.w;
      a.top[i + a.w] =
          roundjs((noise(i * .3, a.cx, 3) - .5) * 1.4 + u * u * 1.5);
      a.bot[i + a.w] =
          int(fmax(1, roundjs(a.d * (1 - pow(u, 1.4)) *
                              (.7 + .5 * noise(i * .4, a.cx, 9)))));
    }
  // Only three integer bob positions occur. Bake their static rock and grass
  // swatches once; absolute y still selects the original rock noise.
  for (auto &a : s.islands)
    for (int bob = -1; bob <= 1; ++bob)
      for (int k = 0; k < 2 * a.w + 1; ++k) {
        const int x = a.cx - a.w + k, depth = a.bot[k],
                  ty = a.y + bob + a.top[k];
        const double u = double(k - a.w) / a.w;
        for (int j = 0; j <= depth + 1; ++j) {
          int glyph = 1, pal = 17;
          if (j == 0) {
            glyph = 0;
            pal = 19 + (noise(x * .5, 1, 4) > .5 ? 1 : 0);
          } else if (j == 1)
            pal = 17 + (k % 3 == 0 ? 0 : 1);
          else if (j == 2 && noise(x * .7, 2, 5) > .45)
            glyph = 2;
          else {
            const double n = noise(x * .5, (ty + j) * .8, 7),
                         lit = clamp(.75 - double(j) / (depth + 1) * .6 -
                                     u * .25 + (n - .5) * .4);
            glyph = j == depth + 1 ? 2 : lit > .55 ? 3 : lit > .3 ? 4 : 1;
            pal = 21 + (lit <= 0 ? 0 : lit >= 1 ? 7 : int(floor(lit * 8)));
          }
          a.rock[bob + 1][k][j] = uint8_t((glyph << 5) | pal);
        }
      }
  Random r = {44};
  for (auto &a : s.far) {
    a.x = r.next() * 100;
    a.y = 4 + r.next() * 14;
    a.w = 2 + r.next() * 3;
  }
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  const float t = us / 1000000.0f;
  uint8_t covered[3600] = {};
  for (const auto &a : s.islands) {
    const int by = roundjs(a.y + sinf(t * .6f + a.ph) * 1.2f);
    for (int k = 0; k < 2 * a.w + 1; ++k) {
      const int x = a.cx - a.w + k, ty = by + a.top[k];
      for (int j = 0; j <= a.bot[k] + 1; ++j)
        if (ty + j >= 0 && ty + j < 36)
          covered[(ty + j) * 100 + x] = 1;
    }
  }
  for (int y = 0; y < 31; ++y)
    for (int x = 0; x < 100; ++x) {
      if (covered[y * 100 + x])
        continue;
      const float c = motion_fbm(x * .035f + t * .05f, y * .18f, 4, 2),
                  v = clampf(y / 36.0f * .9f + (c > .6f ? (c - .6f) * 2 : 0) +
                             .05f);
      g.put(x, y, c > .62f ? 0x2588 : 0x2593, g.group(0, 12, v));
    }
  for (const auto &a : s.far) {
    const int yy = roundjs(a.y + sinf(t * .4f + a.x) * .5f);
    for (float i = -a.w * 2; i <= a.w * 2; ++i) {
      const int dd = roundjs((1 - fabs(i) / (a.w * 2)) * a.w);
      for (int j = 0; j <= dd; ++j)
        g.put(int(floor(a.x + i)), yy + j, j == 0 ? 0x2584 : 0x2593,
              g.pal[36 + (j == 0 ? 1 : 0)]);
    }
  }
  for (const auto &a : s.islands) {
    const int by = roundjs(a.y + sinf(t * .6f + a.ph) * 1.2f);
    // Use the existing glyph coverage rather than approximate constants.
    const uint32_t glyphs[] = {0x2584, 0x2588, 0x2580, 0x2593, 0x2592};
    float coverage[5];
    for (int i = 0; i < 5; ++i)
      coverage[i] = iscreen_scene_ink(glyphs[i]);
    for (int k = 0; k < 2 * a.w + 1; ++k) {
      const int x = a.cx - a.w + k, ty = by + a.top[k], depth = a.bot[k];
      for (int j = 0; j <= depth + 1; ++j) {
        const int y = ty + j;
        if (y < 0 || y >= 36)
          continue;
        const unsigned v = a.rock[by - a.y + 1][k][j];
        g.cells[y * 100 + x] = {g.pal[v & 31], coverage[v >> 5]};
      }
    }
    for (int i = 0; i < a.nt; ++i) {
      const int dx = a.trees[i], x = a.cx + dx, ty = by + a.top[dx + a.w] - 1,
                sway = sinf(t * 1.2f + x) > .6f ? 1 : 0;
      g.put(x, ty, 0x2588, g.pal[32]);
      const uint32_t crown[] = {0x2584, 0x2588, 0x2588, 0x2588, 0x2584},
                     tip[] = {0x2584, 0x2588, 0x2584};
      g.text(x - 2 + sway, ty - 1, crown, 5, g.pal[30]);
      g.text(x - 1 + sway, ty - 2, tip, 3, g.pal[31]);
      g.put(x - 2 + sway, ty - 1, 0x2584, g.pal[29]);
    }
    if (a.falls) {
      const int side = a.falls, fx = a.cx + side * (a.w - 1),
                fy = by + a.top[side > 0 ? 2 * a.w : 0];
      for (int y = fy; y < 30; ++y) {
        const float spread = (y - fy) * .08f;
        for (int x = int(floorf(fx + side * .5f - spread));
             x <= ceilf(fx + side * 1.5f + spread); ++x) {
          const float n = noise_fast(x * 1.7f, y * .3f - t * 6, 11);
          if (n > .3f)
            g.put(x, y,
                  n > .7f   ? 0x2588
                  : n > .5f ? 0x2502
                            : 0x2592,
                  g.pal[33 + (n > .7f   ? 2
                              : n > .5f ? 1
                                        : 0)]);
        }
      }
    }
  }
  for (int y = 25; y < 36; ++y)
    for (int x = 0; x < 100; ++x) {
      const float n = motion_fbm(x * .06f + t * .12f, y * .3f - t * .05f, 4,
                                 15),
                  top = 28 + (n - .5f) * 6;
      if (y < top)
        continue;
      const float v = clampf(.95f - (y - top) * .07f + (n - .5f) * .5f);
      g.put(x, y,
            v > .75f  ? 0x2588
            : v > .5f ? 0x2593
                      : 0x2592,
            g.group(12, 5, v));
    }
  g.finish(out);
  return true;
}
} // namespace islands
namespace himalaya {
struct State {
  Grid g;
  iscreen_scene_cell_t landscape[3600], ground[3600];
  uint8_t sky[3600];
  float lane[18];
  float main[102], far[100], tex[3600];
};
double ridged(double x, int seed, double freq) {
  double v = 0, a = .6;
  for (int o = 0; o < 4; ++o) {
    v += a * (1 - fabs(2 * noise(x * freq, o * 3, seed + o) - 1));
    a *= .5;
    freq *= 2;
  }
  return v;
}
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  g.cols = 100;
  const uint32_t sky[] = {0x0a2460, 0x1c4a9a, 0x4a82cc, 0x9cc4ec},
                 snow[] = {0x34446e, 0x6a80b0, 0xb4c6e4, 0xffffff},
                 rock[] = {0x1a1e2e, 0x2e3448, 0x4a5068},
                 cloud[] = {0xc0cce0, 0xe8eef8, 0xffffff},
                 ground[] = {0x1a120e, 0x3a2a1e, 0x5a4430};
  g.gradient(0, 10, sky, 4);
  g.gradient(10, 10, snow, 4);
  g.gradient(20, 5, rock, 3);
  g.pal[25] = 0x7a92c0;
  g.pal[26] = 0xa8bcdc;
  g.gradient(27, 4, cloud, 3);
  g.gradient(31, 5, ground, 3);
  const uint32_t tail[] = {0x4a3424, 0x8a6a48, 0xc8b8a0, 0x1a5ad8, 0x3a7aff,
                           0xd8dce4, 0xffffff, 0xc82020, 0xff3a3a, 0x1a9a3a,
                           0x3ad05a, 0xe8b800, 0xffdc3a};
  memcpy(g.pal + 36, tail, sizeof tail);
  for (int i = 0; i < 102; ++i) {
    const double x = i - 1;
    s.main[i] = float(33 - pow(ridged(x, 3, .035), 1.8) * 24 -
                      7 * exp(-pow((x - 58) / 16, 2)) -
                      3 * exp(-pow((x - 22) / 10, 2)));
  }
  for (int x = 0; x < 100; ++x)
    s.far[x] = float(18 - ridged(x + 40, 9, .05) * 10);
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 100; ++x)
      s.tex[x + y * 100] = float(noise(x * .5, y * .12, 5) * .6 +
                                 noise(x * .15, y * .3, 6) * .4);
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 100; ++x) {
      const int i = x + y * 100;
      s.landscape[i] = {ISCREEN_SCENE_EMPTY, 0};
      s.ground[i] = {ISCREEN_SCENE_EMPTY, 0};
      if (y >= s.far[x])
        s.landscape[i] = {
            g.pal[25 + (y - s.far[x] < 2 ? 1 : 0)],
            iscreen_scene_ink(y - s.far[x] < 2 ? 0x2593 : 0x2588)};
      const double top = s.main[x + 1],
                   slope = double(s.main[x + 2]) - s.main[x];
      if (y >= ceil(top)) {
        const double depth = y - top, tx = s.tex[i], snowline = 21 + tx * 6;
        if (y > snowline)
          s.landscape[i] = {g.group(20, 5, clamp(tx * .9 - depth * .01)),
                            iscreen_scene_ink(tx > .55 ? 0x2593 : 0x2588)};
        else {
          const double lit =
              clamp(.5 - slope * .7 + (tx - .5) * .6 - depth * .03);
          s.landscape[i] = {g.group(10, 10, lit),
                            iscreen_scene_ink(shade(.5 + lit))};
        }
      }
      s.sky[i] = s.landscape[i].rgb == ISCREEN_SCENE_EMPTY;
      if (y >= floor(30 + 2.5 * sin(x * .05) + noise(x * .2, 2, 9) * 2))
        s.ground[i] = {
            g.group(31, 5,
                    clamp(.3 + noise(x * .2, y * .5, 4) * .6 - (y - 30) * .05)),
            iscreen_scene_ink(noise(x * .4, y * .8, 3) > .6 ? 0x2593 : 0x2588)};
    }
  for (int y = 14; y < 32; ++y)
    s.lane[y - 14] = float(exp(-pow((y - 23) / 4.5, 2)));
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  Grid &g = s.g;
  const float t = us / 1000000.0f;
  memcpy(g.cells, s.landscape, sizeof s.landscape);
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 100; ++x)
      if (s.sky[y * 100 + x]) {
        const float v = clampf(
            y / 22.0f +
            (motion_fbm(x * .03f, y * .2f - t * .02f, 2, 1) - .5f) * .15f);
        g.put(x, y, 0x2588, g.group(0, 10, v));
      }
  for (int y = 14; y < 32; ++y) {
    const float lane = s.lane[y - 14];
    for (int x = 0; x < 100; ++x) {
      const float n = motion_fbm(x * .04f - t * .22f, y * .25f + t * .03f, 4,
                                 12),
                  c = n * lane * 1.8f - .5f;
      if (c > .04f)
        g.put(x, y, c > .18f ? 0x2588 : 0x2593,
              g.group(27, 4, clampf(c * 2.5f)));
    }
  }
  for (int i = 0; i < 3600; ++i)
    if (s.ground[i].rgb != ISCREEN_SCENE_EMPTY)
      g.cells[i] = s.ground[i];
  for (int y = 13; y < 33; ++y) {
    g.put(7, y, 0x2588, g.pal[37]);
    g.put(8, y, 0x258c, g.pal[36]);
  }
  g.put(7, 12, 0x25b2, g.pal[37]);
  for (int li = 0; li < 2; ++li) {
    const float y0 = li ? 20 : 15, y1 = li ? 29 : 21, sag = li ? 2.5f : 3;
    int k = 0;
    for (int x = 8; x < 100; ++x) {
      const float u = (x - 8) / 92.0f,
                  sagNow = sag * (1 + .1f * sinf(t * 1.3f + li)),
                  y = y0 + (y1 - y0) * u + sagNow * 4 * u * (1 - u);
      g.put(x, int(floorf(y)), 0x2500, g.pal[38]);
      if ((x - 8) % 4 == 1 && x + 2 < 100) {
        const int start = 39 + (k % 5) * 2;
        const float flap = sinf(t * 7 + x * .5f + li * 2);
        const int fy = int(floorf(y)) + 1;
        g.put(x, fy, 0x2588, g.pal[start + 1]);
        g.put(x + 1, fy, flap > -.4f ? 0x2588 : 0x2593,
              g.pal[start + (flap > 0 ? 1 : 0)]);
        if (flap > .3f)
          g.put(x + 2, fy, 0x258c, g.pal[start]);
        g.put(x + (flap > 0 ? 1 : 0), fy + 1, 0x2588, g.pal[start]);
        g.put(x + 1 + (flap > 0 ? 1 : 0), fy + 1, flap > .5f ? 0x2580 : 0x2593,
              g.pal[start]);
        ++k;
      }
    }
  }
  g.finish(out);
  return true;
}
} // namespace himalaya
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_mountain_sunrise = {
    "mountain-sunrise", sizeof(sunrise::State), sunrise::reset,
    sunrise::render};
extern "C" const iscreen_scene_program_t iscreen_scene_floating_islands = {
    "floating-islands", sizeof(islands::State), islands::reset,
    islands::render};
extern "C" const iscreen_scene_program_t iscreen_scene_himalaya_peaks = {
    "himalaya-peaks", sizeof(himalaya::State), himalaya::reset,
    himalaya::render};
