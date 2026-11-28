/* Native ports of Studio summit-cloud-sea and balloon-valley-sunrise.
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
#include <algorithm>
namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
namespace summit {
#include "summit-cloud-sea.inc"
constexpr int TW = W * 3, TH = 48;
struct State {
  Painting f;
  uint8_t layer[N];
  float tex[TW * TH];
  float cloud_alpha[50 * W];
  uint8_t cloud_color[50 * W];
  int cloud_offset;
  int8_t adj[N];
};
double crest(double x) {
  return (x > 132 ? lerp(74, 98, (x - 132) / 60)
                  : lerp(92, 74, (x - 96) / 36)) +
         1.2 * noise(x / 4, 9, 2);
}
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
  s.cloud_offset = -1;
  for (unsigned k = 0; k < sizeof palette_rgb / sizeof *palette_rgb; ++k)
    s.f.palette_luma[k] = (.2126f * palette[k*3] + .7152f * palette[k*3+1] + .0722f * palette[k*3+2]) * (1.f/255.f);
  for (int y = 0; y < TH; ++y)
    for (int x = 0; x < TW; ++x) {
      const auto f = [](float xx, float yy) {
        return fbm3_fast(xx * (1.f/26.f), yy * (1.f/13.f), 71) * .82f +
               (2.f * noise_fast(xx * .125f, yy * (1.f/6.f), 73) +
                noise_fast(xx * .25f, yy * (1.f/3.f), 90)) * (.18f/3.f);
      };
      s.tex[y * TW + x] = ((TW - x) * f(x, y) + x * f(x - TW, y)) * (1.f / TW);
    }
}
void add(State &s, double xx, double yy, Color c, double a, int lv = 0) {
  const int x = roundjs(xx), y = roundjs(yy);
  if (x < 0 || x >= W || y < 0 || y >= H)
    return;
  s.f.add(x, y, c, a);
  if (lv)
    s.adj[y * W + x] = int8_t(lv);
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  Painting &f = s.f;
  if (!f.valid_background)
    return false;
  const double t = us / 1000000.0;
  f.begin();
  memset(s.adj, 0, sizeof s.adj);
  const double u = fmod(t, 48) / 48;
  const int plen = 217;
  const Color ink = color(0x0e0c1a);
  for (int k = 0; k < 5; ++k) {
    const int pos = int(floor((u * 1.3 - k * .036) * plen));
    if (pos < 0 || pos >= plen)
      continue;
    const double x = 200 - pos * .5, y = crest(fmin(W - 1, x));
    const int bob = sin(t * 4 + k * 1.3) > 0 ? 0 : 1, cx = roundjs(x),
              by = roundjs(y) - 1;
    const Color jacket = k % 2 == 0 ? color(0xc03030) : ink;
    add(s, cx, by, ink, 1, -1);
    add(s, cx + 1 + bob, by, ink, 1, -1);
    add(s, cx, by - 1, ink, 1, -1);
    add(s, cx + 1, by - 1, ink, 1, -1);
    for (int j = 2; j <= 5; ++j) {
      add(s, cx, by - j, jacket, 1, -1);
      add(s, cx + 1, by - j, jacket, 1, -1);
    }
    for (int j = 3; j <= 5; ++j)
      add(s, cx + 2, by - j, ink, 1, -1);
    for (int j = 6; j <= 7; ++j) {
      add(s, cx, by - j, ink, 1, -1);
      add(s, cx + 1, by - j, ink, 1, -1);
    }
    add(s, cx - 1, by - 3 - bob, ink, 1, -1);
    add(s, cx - 2, by - 2 - bob, ink, 1, -1);
    if (k < 4) {
      const int s2 = int(floor((u * 1.3 - (k + 1) * .036) * plen));
      if (s2 >= 0 && s2 < plen) {
        const double x2 = 200 - s2 * .5, y2 = crest(fmin(W - 1, x2));
        for (int q = 1; q < 4; ++q)
          add(s, lerp(cx + 2, x2, q / 4.0), lerp(by - 3, y2 - 4, q / 4.0) + .5,
              ink, .7);
      }
    }
  }
  const int off = int(floor(t * 2.2));
  const uint32_t clouds[] = {0x6a6aa0, 0x8a86b8, 0xa8a0cc,
                             0xc8b4d4, 0xe8c4c4, 0xf8d4bc};
  // Cloud parameters depend only on the integer scroll offset. Cache one
  // live offset, then blend over this frame's climbers in the original order.
  if (s.cloud_offset != off) {
    for (int y = 58; y < H; ++y) {
      const int ty = y - 60, row = (ty < 0 ? 0 : ty) * TW;
      const int up_row = (ty < 2 ? 0 : ty - 2) * TW;
      const float thr = .6f - (y - 58) * .016f;
      for (int x = 0; x < W; ++x) {
        const int i = y * W + x, at = (y - 58) * W + x, m = s.layer[i];
        float alpha = 0.f;
        int shade = 2;
        if (m != 4 || x <= 112) {
          const int tx = (x + off) % TW;
          const float d = s.tex[row + tx], up = s.tex[up_row + tx];
          alpha = fminf(1.f, fmaxf(0.f, (d - thr) * 9.f));
          if (m == 4) alpha *= fminf(1.f, fmaxf(0.f, (112-x) * (1.f/14.f)));
          const float light = fminf(1.f, fmaxf(0.f, .62f + (d-up)*9.f - (y-64)*(1.f/110.f) +
              fmaxf(0.f, 1.f-fabsf(x-156.f)*(1.f/60.f))*.25f));
          shade = light >= .75f ? 5 : 2 + int(light*4.f);
        }
        s.cloud_alpha[at] = alpha;
        s.cloud_color[at] = uint8_t(shade);
      }
    }
    s.cloud_offset = off;
  }
  for (int y = 58; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      const int at = (y-58)*W+x;
      if (s.cloud_alpha[at] > 0.f)
        f.add_cell(y*W+x, color(clouds[s.cloud_color[at]]), s.cloud_alpha[at]);
    }
  }
  // Summit's encoder uses fractional nearest RGB and per-cell climber ink.
  // Visit changed cells in row order to preserve first-use cache ties.
  for (int word = 0; word < N / 32; ++word) {
    const uint32_t active = f.touched[word];
    uint32_t dirty = f.first_frame ? UINT32_MAX : active | f.previous[word];
    f.previous[word] = active;
    while (dirty) {
    const int bit = __builtin_ctz(dirty), i = word * 32 + bit;
    dirty &= dirty - 1U;
    const float *src =
        (f.touched[i / 32] & (UINT32_C(1) << (i % 32))) ? f.rgb : f.background;
    const float r = src[i * 3], g = src[i * 3 + 1], b = src[i * 3 + 2];
    const int key =
        (((int)r >> 3) << 10) | (((int)g >> 3) << 5) | ((int)b >> 3);
    int k = f.nearest[key];
    if (k == 255) {
      float best = 1e9f;
      for (unsigned j = 0; j < sizeof palette_rgb / sizeof *palette_rgb; ++j) {
        const float dr = palette[j * 3] - r, dg = palette[j * 3 + 1] - g,
                     db = palette[j * 3 + 2] - b,
                     d = dr * dr * .3f + dg * dg * .59f + db * db * .11f;
        if (d < best) {
          best = d;
          k = int(j);
        }
      }
      f.nearest[key] = uint8_t(k);
    }
    const float Y = (.2126f*r + .7152f*g + .0722f*b) * (1.f/255.f),
                lum = f.palette_luma[k];
    const int lv =
        Y > .86f ? 7 : int(fminf(6.f, fmaxf(2.f, floorf(5.5f + (Y-lum)*12.f) + s.adj[i])));
    const unsigned swatch = k * 8 + lv;
    if (!f.first_frame) {
      const unsigned prior = f.cell_palette_level[i];
      if (prior == swatch) continue;
      --f.palette_counts[prior];
    }
    f.cell_palette_level[i] = uint16_t(swatch);
    ++f.palette_counts[swatch];
  }
  }
  f.first_frame = false;
  static const float coverage[] = {.135f,.257f,.378f,.51f,.635f,.757f,.878f,1};
  const iscreen_scene_tone_t tone = {W, H, true, 0, 0, 0, .82f, 0, 0};
  iscreen_scene_halftone_palette(f.cell_palette_level, &tone, palette_rgb, sizeof palette_rgb/sizeof *palette_rgb, coverage, f.palette_counts, out);
  return true;
}
} // namespace summit
namespace balloon {
#include "balloon-valley-sunrise.inc"
struct State {
  Painting f;
  uint8_t layer[N];
  float crests[3][W];
  // Spatial noise knots, never animation frames. Rebase when an octave crosses
  // a lattice column, so arbitrary render timestamps remain supported.
  float knots[3][3][20][34];
  int origin[3][3];
  float gain[3][20][W];
  uint32_t mask[3][20][W/32];
  struct Coordinate { int column; float weight; };
  Coordinate coord[3][W];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  reset_asset(s.f, s.layer);
  memset(s.mask, 0, sizeof s.mask);
  for (int k = 0; k < 3; ++k)
    for (int o = 0; o < 3; ++o) s.origin[k][o] = -1;
  const int base[] = {50, 60, 72}, amp[] = {6, 6, 7}, freq[] = {26, 20, 16},
            seed[] = {3, 7, 11};
  for (int k = 0; k < 3; ++k)
    for (int x = 0; x < W; ++x)
      s.crests[k][x] = float(
          base[k] -
          amp[k] * (fbm(x / double(freq[k]), seed[k], 4, seed[k]) * 1.8 - .4) -
          2 * sin(x / (freq[k] * 1.7) + seed[k]));
  const int top[] = {48,58,70}, bot[] = {60,72,90};
  for (int k = 0; k < 3; ++k)
    for (int y = top[k]; y < bot[k]; ++y)
      for (int x = 0; x < W; ++x) {
        const float depth = y - s.crests[k][x];
        if (s.layer[y*W+x] != k+1 || depth < 2.f) continue;
        s.gain[k][y-top[k]][x] = fminf(1.f,depth*.125f)*(.7f+k*.08f);
        s.mask[k][y-top[k]][x/32] |= UINT32_C(1) << (x%32);
      }
}
struct Balloon {
  double x, y, r;
  int d, c1, c2;
  double v;
  bool rise;
};
const uint32_t cols[][3] = {{0xff8a70, 0xe0503c, 0xa83030},
                            {0xffe080, 0xf0b830, 0xb88020},
                            {0x70d0c8, 0x30a0a0, 0x1e6a70},
                            {0xfff6e8, 0xd8ccc0, 0xa89c98},
                            {0xc890e0, 0x8a58b0, 0x5a3a80}};
// The six stripe boundaries in asin space map to fixed thresholds in u.
// Keep the original rounding for samples immediately next to a boundary.
int gore_index(float u) {
  constexpr float thresholds[] = {-.8660254f, -.5f, 0.f, .5f, .8660254f, 1.f};
  int index = 0;
  for (float threshold : thresholds) {
    if (fabsf(u - threshold) <= 1e-6f || u == -1.f)
      return int(floorf((asinf(u) / float(PI) + .5) * 6));
    if (u < threshold) break;
    ++index;
  }
  return index;
}
void draw(State &s, float cx, float cy, const Balloon &b) {
  Painting &f = s.f;
  const float r = b.r, haze = (3 - b.d) * .16, rr = r * 1.35f;
  const int top = std::max(0, int(floorf(cy - r - 1)));
  const int bottom = std::min(H - 1, int(floorf(cy + rr + 1)));
  for (int y = top; y <= bottom; ++y) {
    const float dy = y - cy;
    if (dy > rr)
      continue;
    const float hw = dy <= 0 ? sqrtf(fmaxf(0, r * r - dy * dy))
                            : r * (1 - powf(dy / rr, 1.6f) * .72);
    if (hw <= 0)
      continue;
    const double half_width = hw + .5;
    const double inverse_half_width = 1.0 / half_width;
    const double vertical_shadow = (dy / r) * .25;
    const int left = std::max(0, int(floorf(cx - hw)));
    const int right = std::min(W - 1, int(ceilf(cx + hw)));
    for (int x = left; x <= right; ++x) {
      if (s.layer[y * W + x] > b.d)
        continue;
      const float offset = x - cx;
      const float cov = clamp(half_width - fabsf(offset));
      if (cov <= 0)
        continue;
      const float u = clamp(offset * inverse_half_width, -1, 1);
      const int gore = gore_index(u);
      const uint32_t *set = cols[gore % 2 ? b.c2 : b.c1];
      const float light = clamp(.62 - u * .5 - vertical_shadow);
      const int cell = y * W + x, at = cell * 3;
      const uint32_t lo = set[light > .55f ? 1 : 2], hi = set[light > .55f ? 0 : 1];
      const float blend = light > .55f ? (light - .55f) * (1.f / .45f) : light * (1.f / .55f);
      float c[3];
      for (int channel = 0; channel < 3; ++channel) {
        const int shift = 16 - channel * 8;
        const float v = float((lo >> shift) & 255), w = float((hi >> shift) & 255);
        const float raw = v + (w - v) * blend;
        c[channel] = raw + (f.background[at + channel] - raw) * haze;
      }
      f.add_cell(cell, {c[0], c[1], c[2]}, cov);
    }
  }
  const float by = cy + rr + fmaxf(1, r * .35), bw = fmaxf(1, r * .22);
  const Color basket = color(0x3a2418);
  if (r > 3)
    for (double k = 0; k <= 1; k += .25) {
      f.add(lerp(cx - .28 * r, cx - bw, k), lerp(cy + rr, by, k), basket, .8,
            s.layer, b.d);
      f.add(lerp(cx + .28 * r, cx + bw, k), lerp(cy + rr, by, k), basket, .8,
            s.layer, b.d);
    }
  for (int y = roundjs(by); y <= by + fmaxf(1, r * .25); ++y)
    for (int x = roundjs(cx - bw); x <= roundjs(cx + bw); ++x)
      f.add(x, y, basket, 1, s.layer, b.d);
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  Painting &f = s.f;
  if (!f.valid_background)
    return false;
  const double t = us / 1000000.0;
  f.begin();
  for (int y = 30; y <= 46; ++y) {
    const int dy = y - 38;
    for (int x = 36; x <= 52; ++x) {
      const int dx = x - 44, distance_squared = dx * dx + dy * dy;
      const int cell = y * W + x;
      if (distance_squared < 64 && s.layer[cell] == 0)
        f.add_cell(cell, color(distance_squared <= 42 ? 0xfffaea : 0xfff0c0), 1.f);
    }
  }
  const int top[] = {48,58,70}, bot[] = {60,72,90};
  State::Coordinate (*coord)[W] = s.coord;
  for (int k = 0; k < 3; ++k) {
    for (int o = 0; o < 3; ++o) {
      const float scale = float(1 << o);
      const double drift = t * (.03 + k*.012) * scale;
      const int origin = int(floor(drift));
      for (int x = 0; x < W; ++x) {
        const float xx = float(x * (1.0/24.0) * scale + drift - origin);
        const int col = int(xx);
        const float u = xx-col;
        coord[o][x] = {col, u*u*(3.f-2.f*u)};
      }
      if (s.origin[k][o] == origin) continue;
      for (int y = top[k]; y < bot[k]; ++y) {
        const float yy = (y*.25f+k*5.f)*scale;
        const int iy = int(yy);
        const float v = yy-iy, smooth = v*v*(3.f-2.f*v);
        for (int x = 0; x < 34; ++x) {
          const float a = float(noise_hash(x+origin,iy,k*7+o*17)) * (1.f/4294967296.f);
          const float b = float(noise_hash(x+origin,iy+1,k*7+o*17)) * (1.f/4294967296.f);
          s.knots[k][o][y-top[k]][x] = a+(b-a)*smooth;
        }
      }
      s.origin[k][o] = origin;
    }
    for (int y = top[k]; y < bot[k]; ++y)
      for (int word = 0; word < W/32; ++word) {
        uint32_t active = s.mask[k][y-top[k]][word];
        while (active) {
          const int x = word*32+__builtin_ctz(active);
          active &= active-1U;
          float sum = 0.f;
          for (int o = 0; o < 3; ++o) {
            const State::Coordinate &c = coord[o][x];
            const float *row = s.knots[k][o][y-top[k]];
            sum += (row[c.column]+(row[c.column+1]-row[c.column])*c.weight) * float(4 >> o);
          }
          const float a = fminf(1.f, fmaxf(0.f,(sum*(1.f/7.f)-.32f)*2.4f)) * s.gain[k][y-top[k]][x];
          if (a > .03f) f.add_cell(y*W+x,color(k == 0 ? 0xf6e6e0 : 0xe8dce4),a);
        }
      }
  }
  const Balloon balloons[] = {
      {178, 20, 2.6, 1, 2, 3, .35, false}, {22, 34, 3.2, 1, 4, 1, .3, false},
      {96, 44, 4, 1, 0, 3, .4, false},     {150, 50, 5, 2, 1, 0, .5, false},
      {66, 28, 7, 2, 2, 3, .55, false},    {132, 30, 11, 3, 0, 1, .7, false},
      {104, 0, 6, 2, 4, 3, .2, true}};
  for (const auto &b : balloons) {
    double cx, cy;
    if (b.rise) {
      const double q = fmod(t * .022 + .35, 1);
      cx = b.x + q * 30;
      cy = lerp(92, -14, q);
    } else {
      cx = fmod(b.x + t * b.v + 20, W + 40) - 20;
      cy = b.y + sin(t * .35 + b.x) * 1.6;
    }
    draw(s, cx, cy, b);
  }
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true,
           out);
  return true;
}
} // namespace balloon
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_summit_cloud_sea = {
    "summit-cloud-sea", sizeof(summit::State), summit::reset, summit::render};
extern "C" const iscreen_scene_program_t iscreen_scene_balloon_valley_sunrise =
    {"balloon-valley-sunrise", sizeof(balloon::State), balloon::reset,
     balloon::render};
