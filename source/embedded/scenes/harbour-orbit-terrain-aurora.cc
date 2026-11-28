/* Native ports of harbour-neon-skyline, orbit-window-earth, terrain-flyover,
 * and aurora-cabin-snowfall from the sibling Studio library.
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
 *
 * Generator entries/markers (return immutable objects before these statements):
 * harbour: `const base = C.rgb.slice(), out = C.rgb, enc = encoder(PAL);`
 *   {rgb:C.rgb,pal:PAL,windows:windows.flat()}
 * orbit: same marker; {rgb:C.rgb,pal:PAL,sph:sph.flat(),
 *   sun:sunPix.flatMap(([x,y,c,a])=>[x,y,...c,a])}. RGB uses layout 4:
 *   byte integers plus packed 4-bit fractions, row-delta integer channels.
 *   Geometry is concatenated sphere then sun float32, losslessly compressed.
 *   Land/cloud are regenerated at reset with float noise arithmetic; trig
 *   longitude values are reused across rows. Full timeline parity is verified.
 * terrain: metadata palette only; original 256-square height field,
 *   normalization and exponent are regenerated with float arithmetic at reset.
 * Rebuild all assets with bake-harbour-orbit-terrain-aurora.mjs <library-root>.
 * All three painted backgrounds use the fractional layout described above.
 * aurora: `const F = makeFrame(rgb, layer, PAL);` -> {rgb,layer,pal:PAL}
 * Packed blocks have a DEFLATE codec prefix; no frames or timing are baked.
 */
#include "pilot-scene-native.h"
#include <algorithm>
namespace {
using namespace pilot;
inline float sat(float x) { return fminf(1, fmaxf(0, x)); }
inline float reset_fbm(float x, float y, int oct, int seed) {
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
// These two originals use truncating canvas coordinates, unlike Painting::put.
inline void trunc_put(Painting &f, double x, double y, Color c) {
  f.put((int)x, (int)y, c);
}
inline void trunc_add(Painting &f, double x, double y, Color c, double a) {
  f.add((int)x, (int)y, c, a);
}
inline double city_hash(int a, int b) {
  uint32_t h =
      (uint32_t(a) * 374761393u + uint32_t(b) * 668265263u) * 1274126177u;
  h ^= h >> 15;
  return double((h * 2246822519u) ^ (h >> 13)) / 4294967296.0;
}
namespace harbour {
#include "harbour-neon-skyline.inc"
struct State {
  Painting f;
};
void reset(void *p) {
  static_cast<State *>(p)->f.reset_background(
      base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  Painting &f = static_cast<State *>(p)->f;
  if (!f.valid_background)
    return false;
  const double t = us / 1000000.0;
  f.begin();
  const Color win[] = {color(0xf0bc68), color(0xe09a50), color(0xc87e46)};
  for (unsigned j = 0; j < sizeof windows / sizeof *windows; j += 3) {
    int i = windows[j + 2],
        k = (int)floor(t / (4 + (i % 7) * 1.7) + city_hash(i, 1) * 9);
    trunc_put(f, windows[j], windows[j + 1],
              city_hash(i, k) < .42 ? win[i % 3] : color(0x14172e));
  }
  for (int r = 0; r < 14; ++r) {
    int y = 77 + (int)floor(city_hash(r, 5) * 30);
    double len = 6 + city_hash(r, 6) * 14,
           x = fmod(fmod(city_hash(r, 7) * W - t * (2 + city_hash(r, 8) * 3),
                         W + 30) +
                        W + 30,
                    W + 30) -
               15;
    for (int xx = 0; xx < len; ++xx)
      trunc_add(f, x + xx, y, color(0x090d26), .6);
  }
  double fx = fmod(t * 4 + 70, W + 70) - 35;
  const int fy = 84;
  for (int k = 1; k < 34; ++k) {
    int spread = k / 6;
    trunc_add(f, fx - k, fy + 1 + spread, color(0xffc49a), .7 - k / 50.0);
    trunc_add(f, fx - k, fy + 1 - std::min(spread, 1), color(0xffc49a),
              .4 - k / 90.0);
  }
  for (int x = 0; x < 26; ++x)
    for (int y = 0; y < 3; ++y)
      if (x > y && x < 25 - (y == 2))
        trunc_put(f, fx + x, fy - y + 1, color(0x06070f));
  for (int x = 4; x < 21; ++x) {
    trunc_put(f, fx + x, fy - 2, color(0xe8e8f2));
    trunc_put(f, fx + x, fy - 3, color(x % 2 ? 0xf0bc68 : 0xe8e8f2));
  }
  for (int x = 7; x < 18; ++x) {
    trunc_put(f, fx + x, fy - 4, color(0x9aa0c0));
    trunc_put(f, fx + x, fy - 5, color(x % 2 ? 0xf0bc68 : 0xe8e8f2));
  }
  for (int y = 6; y < 9; ++y) {
    trunc_put(f, fx + 12, fy - y, color(0xff3a3a));
    trunc_put(f, fx + 13, fy - y, color(0x06070f));
  }
  for (int i = 0; i < 9; ++i) {
    double u = fmod(city_hash(i, 3) + t * (.05 + city_hash(i, 9) * .03), 1),
           bx = i % 2 ? lerp(W + 4, 118, u) : lerp(118, W + 4, u);
    int by = roundjs(70 - 9 * (bx - 118) / 74) - 1;
    if (bx < 119 || bx >= W)
      continue;
    if (i % 2) {
      trunc_put(f, bx, by + 1, color(0xfff4dc));
      trunc_put(f, bx + 1, by + 1, color(0xf0bc68));
    } else {
      trunc_put(f, bx, by + 2, color(0xff3a3a));
      trunc_put(f, bx - 1, by + 2, color(0xff3a3a));
    }
  }
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true,
           grid);
  return true;
}
} // namespace harbour
namespace orbit {
#include "orbit-window-earth.inc"
struct Surface {
  uint32_t row;
  uint16_t cell;
  float longitude, lit, factor, alpha, warm;
};
struct State {
  Painting f;
  Surface surface[sphere_values / 5];
  float land[512 * 256], cloud[512 * 256];
  float sphere[sphere_values], sun_pixels[sun_values];
  bool valid;
};
void restore_geometry(const uint8_t *planes, float *values, unsigned count,
                      unsigned stride) {
  static_assert(sizeof(float) == sizeof(uint32_t), "Geometry requires float32");
  for (unsigned field = 0; field < stride; ++field) {
    uint32_t word = 0;
    const uint8_t *bytes = planes + field * 4 * count;
    for (unsigned i = 0; i < count; ++i) {
      const uint32_t delta = uint32_t(bytes[i]) |
          (uint32_t(bytes[count + i]) << 8) |
          (uint32_t(bytes[2 * count + i]) << 16) |
          (uint32_t(bytes[3 * count + i]) << 24);
      word += delta;
      memcpy(values + i * stride + field, &word, sizeof word);
    }
  }
}
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background(base_rgb_asset, sizeof base_rgb_asset, 4);
  // Reuse land texture storage until the geometry has been restored.
  static_assert(sphere_values % 5 == 0 && sun_values % 6 == 0,
                "Incomplete geometry record");
  static_assert((sphere_values + sun_values) * sizeof(float) <= sizeof s.land,
                "Geometry scratch exceeds the land texture storage");
  auto *planes = reinterpret_cast<uint8_t *>(s.land);
  s.valid = Painting::unpack_background(geometry_asset, sizeof geometry_asset,
                                        planes, (sphere_values + sun_values) * sizeof(float));
  if (!s.valid)
    return;
  restore_geometry(planes, s.sphere, sphere_values / 5, 5);
  restore_geometry(planes + sizeof s.sphere, s.sun_pixels, sun_values / 6, 6);
  for (unsigned j = 0; j < sphere_values; j += 5) {
    Surface &q = s.surface[j / 5];
    q.cell = (uint16_t)s.sphere[j];
    q.row =
        (uint32_t)floor((s.sphere[j + 2] / 3.141592653589793 + .5) * 255) * 512;
    q.longitude = (float)(s.sphere[j + 1] * (512.0 / 6.28318530717958647692));
    q.lit = sat(s.sphere[j + 3] * 1.6f + .1f);
    q.factor = .25f + .75f * q.lit;
    const float edge = s.sphere[j + 4] > .985f ? .6f : 1;
    q.alpha = q.lit * edge + (1 - edge) * .3f;
    q.warm = sat(1 - q.lit * 3) * .5f;
  }
  constexpr float pi = 3.14159265358979323846f;
  float longitude_cos[512], longitude_sin[512];
  for (int i = 0; i < 512; ++i) {
    float lon = i * (2 * pi / 512);
    longitude_cos[i] = cosf(lon);
    longitude_sin[i] = sinf(lon);
  }
  for (int j = 0; j < 256; ++j) {
    const float lat = (j / 256.0f - .5f) * pi, clat = cosf(lat), cy = sinf(lat);
    for (int i = 0; i < 512; ++i) {
      const float cx = clat * longitude_cos[i], cz = clat * longitude_sin[i];
      s.land[j * 512 + i] =
          reset_fbm(cx * 2.2f + 5, cz * 2.2f + cy * 1.3f, 5, 3) * .6f +
          reset_fbm(cy * 2.4f + 9, cx * 1.6f - cz, 4, 7) * .4f;
      const float band = sinf(lat * 9 + reset_fbm(cx * 2, cz * 2, 3, 11) * 4);
      s.cloud[j * 512 + i] =
          sat(reset_fbm(cx * 4 + cy * 2, cz * 4 - cy, 4, 13) * 1.2f - .25f +
              band * .18f);
    }
  }
}
inline bool inwin(int x, int y) {
  int dx = abs(x - 96), dy = abs(y - 54);
  return dx <= 49 && dy <= 49 && dx + dy <= 49 * 1.4;
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  Painting &f = s.f;
  if (!s.valid || !f.valid_background)
    return false;
  f.begin();
  const double t = us / 1000000.0, TAU = 6.28318530717958647692;
  const float land_shift = (float)(t * .012 * (512.0 / TAU));
  const float cloud_shift = (float)(t * .02 * (512.0 / TAU));
  const float *sun_pixels = s.sun_pixels;
  const auto texture_index = [&](const Surface &q, unsigned j, float shift,
                                 double rate) {
    const float x = q.longitude + shift;
    const int base = (int)x - (x < (int)x);
    // Float addition may straddle an integer texel boundary. Only those rare
    // cases use the original double expression, including its wrap semantics.
    if (fabsf(x - base) < .0002f || fabsf(x - base - 1) < .0002f)
      return (int)floor(
                 fmod(fmod((s.sphere[j + 1] + t * rate) / TAU, 1) + 1, 1) *
                 512) %
             512;
    return base & 511;
  };
  for (unsigned j = 0; j < sphere_values; j += 5) {
    const Surface &q = s.surface[j / 5];
    const int ul = texture_index(q, j, land_shift, .012),
              uc = texture_index(q, j, cloud_shift, .02);
    const float h = s.land[q.row + ul], cl = s.cloud[q.row + uc];
    float r, g, b;
    if (q.lit <= .02f) {
      const bool city = h > .6f && cl < .5f && (ul * 7 + q.row) % 13 == 0;
      r = city ? 224 : 10;
      g = city ? 160 : 16;
      b = city ? 64 : 32;
    } else {
      const uint32_t c = h > .56f ? (h > .66f   ? 0xc0a878
                                     : h > .62f ? 0xa08a60
                                     : h > .59f ? 0x4a7040
                                                : 0x2e4a2c)
                                  : (h > .5f    ? 0x3a7ac8
                                     : h > .42f ? 0x1e5aa8
                                                : 0x163a78);
      r = (float)((c >> 16) & 255);
      g = (float)((c >> 8) & 255);
      b = (float)(c & 255);
      if (cl > .38f) {
        const float a = sat((cl - .38f) * 3.5f);
        r += (208 - r) * a;
        g += (216 - g) * a;
        b += (224 - b) * a;
      }
      r = 10 + (r * q.factor + 120 * q.warm - 10) * q.alpha;
      g = 16 + (g * q.factor + 60 * q.warm - 16) * q.alpha;
      b = 32 + (b * q.factor - 32) * q.alpha;
    }
    const int i = q.cell, k = i * 3;
    f.touched[i / 32] |= UINT32_C(1) << (i % 32);
    f.rgb[k] = r;
    f.rgb[k + 1] = g;
    f.rgb[k + 2] = b;
  }
  for (unsigned j = 0; j < sun_values; j += 6)
    trunc_add(f, sun_pixels[j], sun_pixels[j + 1],
              {sun_pixels[j + 2], sun_pixels[j + 3], sun_pixels[j + 4]},
              sun_pixels[j + 5]);
  double sx = fmod(t * 3.2 + 30, W + 60) - 30, sy = 30 + (sx - 96) * .12;
  const auto put = [&](double x, double y, uint32_t c) {
    int xx = roundjs(x), yy = roundjs(y);
    if (inwin(xx, yy))
      f.put(xx, yy, color(c));
  };
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      put(sx + dx, sy + dy, dx == 1 && dy == 1 ? 0xe0a040 : 0xc8ccd4);
  for (int k = 2; k < 12; ++k)
    for (int dy = -2; dy <= 2; ++dy) {
      put(sx - k, sy + dy, k == 2 ? 0x3a3e4a : 0x8090b8);
      put(sx + k, sy + dy, k == 2 ? 0x3a3e4a : 0x8090b8);
    }
  put(sx, sy - 2, 0xc8ccd4);
  put(sx, sy - 3, 0xc8ccd4);
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true,
           grid);
  return true;
}
} // namespace orbit
namespace terrain {
#include "terrain-flyover.inc"
struct State {
  float hm[256 * 256];
  iscreen_scene_cell_t cells[3600];
  bool valid;
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  const auto sample = [](float x, float y) {
    const float r = 1 - fabsf(reset_fbm(x * .018f, y * .018f, 5, 4) * 2 - 1);
    return r * r * .7f + reset_fbm(x * .05f, y * .05f, 3, 9) * .3f;
  };
  float lo = 1, hi = 0;
  for (int y = 0; y < 256; ++y)
    for (int x = 0; x < 256; ++x) {
      const float u = x / 256.0f, v = y / 256.0f;
      const float h = (float)(sample(x, y) * (1 - u) * (1 - v) +
                              sample(x + 256, y) * u * (1 - v) +
                              sample(x, y + 256) * (1 - u) * v +
                              sample(x + 256, y + 256) * u * v);
      s.hm[x + y * 256] = h;
      lo = std::min(lo, h);
      hi = std::max(hi, h);
    }
  for (float &h : s.hm)
    h = powf((h - lo) / (hi - lo), 1.35f) * 46;
  s.valid = true;
}
inline float height(const State &s, float x, float z) {
  int xi = (int)floorf(x), zi = (int)floorf(z);
  float fx = x - xi, fz = z - zi;
  float a = s.hm[(xi & 255) + (zi & 255) * 256],
        b = s.hm[((xi + 1) & 255) + (zi & 255) * 256],
        c = s.hm[(xi & 255) + ((zi + 1) & 255) * 256],
        d = s.hm[((xi + 1) & 255) + ((zi + 1) & 255) * 256];
  return a + (b - a) * fx + (c - a) * fz * (1 - fx) + (d - b) * fz * fx;
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  if (!s.valid)
    return false;
  const float t = us * 1e-6f;
  const auto put = [&](int x, int y, int pal, uint32_t ch) {
    s.cells[y * 100 + x] = {palette_rgb[pal], iscreen_scene_ink(ch)};
  };
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 100; ++x) {
      float v = sat(y / 19.0f);
      put(x, y, std::min(9, (int)floorf(v * 10)), v > .55f ? 0x2592 : 0x2591);
    }
  for (int y = 8; y < 16; ++y)
    for (int x = 60; x < 86; ++x) {
      float d = hypotf((x - 72) / 6.0f, (y + .5f - 12) / 3);
      if (d < 1)
        put(x, y, d < .6f ? 31 : 30, d < .6f ? 0x2588 : 0x2593);
    }
  float camZ = t * 9, camX = 40 * sinf(t * .05f) + 128,
        yaw = .25f * sinf(t * .07f),
        camH =
            std::max(std::max(height(s, camX, camZ), height(s, camX, camZ + 5)),
                     std::max(height(s, camX, camZ + 12) - 3, 24.0f)) +
            5,
        cy = cosf(yaw), sy = sinf(yaw);
  for (int x = 0; x < 100; ++x) {
    float rx = (x - 50) / 46.0f, dx = rx * cy + sy, dz = cy - rx * sy;
    float d = 1.2f;
    int pz = (int)floorf((camZ + dz * d) / 5), yb = 36;
    while (d < 150 && yb > 0) {
      float wx = camX + dx * d, wz = camZ + dz * d, h = height(s, wx, wz);
      int y0 = (int)floorf(13 + ((camH - h) / d) * 23);
      if (y0 < yb) {
        float fog = sat((d - 30) / 110), hv = sat(h / 46),
              slope = sat(.55f + (height(s, wx - 1, wz - 1) - h) * .12f);
        bool gx = d < 55 &&
                  fabsf(wx / 5 - floorf(wx / 5 + .5f)) < (d / 46) / 5 * .55f,
             gz = d < 55 && (int)floorf(wz / 5) != pz;
        int li = (int)floorf(hv * 13 + slope * 5);
        li =
            std::max(0, std::min(17, (int)floorf(li * (1 - fog * .55f) + .5f)));
        float v = slope * (1 - fog * .6f);
        for (int y = std::max(0, y0); y < yb; ++y) {
          int co = fog > .75f ? (fog > .9f ? 29 : 28) : 10 + li;
          uint32_t ch = v > .62f   ? 0x2588
                        : v > .45f ? 0x2593
                        : v > .3f  ? 0x2592
                                   : 0x2591;
          if ((gz && y == std::max(0, y0)) || gx) {
            ch = 0x2593;
            co = 10 + std::min(17, li + 2);
          }
          put(x, y, co, ch);
        }
        yb = std::max(0, y0);
      }
      pz = (int)floorf(wz / 5);
      d += .12f + d * .012f;
    }
  }
  static const iscreen_scene_tone_t tone = {100, 36, false, 0, 0, 0, -1, 0, 0};
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace terrain
namespace aurora {
#include "aurora-cabin-snowfall.inc"
struct State {
  MaskedPainting f;
  float exp_y[H];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  for (int y = 0; y < H; ++y)
    s.exp_y[y] = expf(y / 15.0f);
  s.f.reset_background_mask(
      base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout,
      base_layer_deflate, sizeof base_layer_deflate);
}
// Integral coordinates and float channels keep cell blending on the M33 FPU.
inline void add_float(MaskedPainting &f, int x, int y, float r, float g,
                      float b, float alpha, int limit) {
  if (x < 0 || x >= W || y < 0 || y >= H || alpha <= 0)
    return;
  const int i = y * W + x;
  if (f.layer[i] > limit)
    return;
  const int k = i * 3;
  uint32_t &word = f.touched[i / 32];
  const uint32_t bit = UINT32_C(1) << (i % 32);
  const float *source = word & bit ? f.rgb : f.background;
  word |= bit;
  f.rgb[k] = source[k] + (r - source[k]) * alpha;
  f.rgb[k + 1] = source[k + 1] + (g - source[k + 1]) * alpha;
  f.rgb[k + 2] = source[k + 2] + (b - source[k + 2]) * alpha;
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  MaskedPainting &f = s.f;
  if (!f.valid_background)
    return false;
  f.begin();
  const double t = us / 1000000.0;
  for (int x = 0; x < W; ++x) {
    float b = (float)(30 + 7 * sin(x / 38.0 + t * .06) +
                      4 * sin(x / 15.0 - t * .11) + 3 * sin(x / 61.0 + 2));
    float I = sat(.3f + sat(fbm3_fast((float)(x / 3.2 + t * .35),
                                      (float)(t * .04), 21) *
                                1.8f -
                            .5f) *
                            .8f) *
              (float)(.78 + .22 * sin(x / 50.0 + t * .03 + 1));
    if (I < .03f)
      continue;
    // exp(-(b-y)/15) factors into one dynamic column term and a static row.
    const float column_exp = expf(-b / 15.0f);
    for (int y = std::max(0, (int)floorf(b - 34)); y <= b + 2; ++y) {
      if (y >= H || f.layer[y * W + x] > 0)
        continue;
      const float up = b - y;
      const float a = (up < 0 ? sat(1 + up / 2.5f)
                              : column_exp * s.exp_y[y]) * I * 1.5f;
      if (a < .04f)
        continue;
      float r, g, blue;
      if (a > 1.05f && up < 4) {
        r = 208; g = 255; blue = 224;
      } else if (up < 3) {
        r = 138; g = 255; blue = 184;
      } else if (up < 12) {
        const float u = (up - 3) / 9;
        r = 138 - 58 * u; g = 255 - 47 * u; blue = 184 - 32 * u;
      } else if (up < 22) {
        const float u = (up - 12) / 10;
        r = 80 - 32 * u; g = 208 - 48 * u; blue = 152 - 16 * u;
      } else {
        const float u = sat((up - 22) / 10);
        r = 48 + 90 * u; g = 160 - 80 * u; blue = 136 + 40 * u;
      }
      add_float(f, x, y, r, g, blue, sat(a), 0);
    }
  }
  for (int j = 0; j < 14; ++j) {
    double a = fmod(t * .12 + j / 14.0, 1),
           px = 87.5 + a * 22 + sin(t * .5 + j) * 1.5 * a, py = 57 - a * 30,
           rad = 1.2 + a * 4;
    const int x0 = (int)floor(px - rad), y0 = (int)floor(py - rad);
    const float dx0 = (float)(x0 - px), dy0 = (float)(y0 - py);
    const float inv_rad = 1.0f / (float)rad;
    const float opacity = (float)((1 - a * .8) * .85);
    const int x1 = (int)floor(px + rad), y1 = (int)floor(py + rad);
    for (int y = y0; y <= y1; ++y) {
      const float dy = dy0 + (y - y0);
      for (int x = x0; x <= x1; ++x) {
        if (x < 0 || x >= W || y < 0 || y >= H || f.layer[y * W + x] > 1)
          continue;
        const float dx = dx0 + (x - x0);
        const float d = sqrtf(dx * dx + dy * dy) * inv_rad;
        if (d < 1)
          add_float(f, x, y, 160, 172, 192, (1 - d) * opacity, 1);
      }
    }
  }
  for (int i = 0; i < 2; ++i) {
    int x = i ? 83 : 57;
    double flicker = .85 + .15 * sin(t * 6.1 + i * 2) * sin(t * 2.3 + i);
    Color c = mix(color(0xe09040), color(0xfff0c0), flicker * .8);
    for (int yy = 77; yy < 84; ++yy)
      for (int xx = x; xx < x + 7; ++xx)
        f.add(xx, yy, xx == x + 3 || yy == 80 ? color(0x2a1a14) : c, 1);
  }
  for (int i = 0; i < 150; ++i) {
    double ph = ((i * 71) % 173) / 173.0,
           p = fmod(ph + t * (.04 + (i % 5) * .012), 1), y = -2 + p * 112,
           x = ((i * 131) % 197) - 2 + sin(t * .8 + ph * 12) * (1 + i % 3) +
               p * 6;
    f.add(x, y, color(0xe4eefa), .9);
    if (i % 6 == 0)
      f.add(x + 1, y, color(0xc8d8ec), .7);
  }
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true,
           grid);
  return true;
}
} // namespace aurora
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_harbour_neon_skyline = {
    "harbour-neon-skyline", sizeof(harbour::State), harbour::reset,
    harbour::render};
extern "C" const iscreen_scene_program_t iscreen_scene_orbit_window_earth = {
    "orbit-window-earth", sizeof(orbit::State), orbit::reset, orbit::render};
extern "C" const iscreen_scene_program_t iscreen_scene_terrain_flyover = {
    "terrain-flyover", sizeof(terrain::State), terrain::reset, terrain::render};
extern "C" const iscreen_scene_program_t iscreen_scene_aurora_cabin_snowfall = {
    "aurora-cabin-snowfall", sizeof(aurora::State), aurora::reset,
    aurora::render};
