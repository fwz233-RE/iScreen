/* Native ports of sibling Studio rice-terraces.js and lavender-fields.js.
 * Original geometry, layer order and time retained. No animation frames.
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
float fb(float x, float y, int oct, int seed) {
  float v = 0, a = .5f, n = 0;
  for (int i = 0; i < oct; ++i) {
    v += a * noise_fast(x, y, seed + i * 17);
    n += a;
    a *= .5f;
    x *= 2;
    y *= 2;
  }
  return v / n;
}
int group(float v, int n) { return v <= 0 ? 0 : v >= 1 ? n - 1 : int(v * n); }
template <int C> struct Field {
  iscreen_scene_cell_t cells[C * 36];
  float ink[10];
  void reset() {
    const uint32_t glyph[] = {0x20,   0x2591, 0x2592, 0x2593, 0x2588,
                              0x2584, 0x2580, 0x258c, 0x25aa, 0x257f};
    for (int i = 0; i < 10; ++i)
      ink[i] = iscreen_scene_ink(glyph[i]);
  }
  void set(int x, int y, int glyph, int k, const uint32_t *pal) {
    if (x >= 0 && y >= 0 && x < C && y < 36)
      cells[y * C + x] = {glyph ? pal[k] : ISCREEN_SCENE_EMPTY, ink[glyph]};
  }
  void text(int x, int y, const char *str, int k, const uint32_t *pal) {
    for (int j = 0; str[j]; ++j)
      set(x + j, y, str[j] - '0', k, pal);
  }
  void finish(uint8_t *grid) {
    static const iscreen_scene_tone_t tone = {C, 36, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, grid);
  }
};
namespace rice {
#include "rice-terraces.inc"
struct State : Field<96> {
  int16_t band[96 * 36];
  uint8_t wet[96 * 16];
  float m1[96], m2[96], lane[36];
  int hut_y[2];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.Field<96>::reset();
  for (int x = 0; x < 96; ++x) {
    s.m1[x] = 3 + 3 * fb(x * .04f, 1, 3, 4);
    s.m2[x] = 5 + 2.5f * fb(x * .06f + 5, 2, 3, 5);
    for (int k = 0; k < 16; ++k)
      s.wet[x + k * 96] = k % 3 == 2 && noise(x * .06, k * 3, 4) > .45;
    for (int y = 0; y < 36; ++y) {
      int b = -1;
      for (int k = 0; k < 14; ++k) {
        double e = 9 + 2.4 * k + .1 * k * k -
                   (1 - k / 16.0) * (7 * exp(-pow((x - 22) / 17.0, 2)) +
                                     6 * exp(-pow((x - 74) / 15.0, 2)) -
                                     2 * exp(-pow((x - 49) / 8.0, 2))) +
                   1.2 * sin(x * .07 + k * .6);
        if (y >= e)
          b = k;
      }
      s.band[x + y * 96] = b;
    }
  }
  for (int y = 0; y < 36; ++y)
    s.lane[y] = expf(-powf((y - 13) / 4.f, 2)) * .7f +
                expf(-powf((y - 24) / 3.f, 2)) * .55f;
  for (int i = 0; i < 2; ++i) {
    int x = i ? 66 : 30, y = 0;
    while (y < 35 && s.band[x + y * 96] < 0)
      ++y;
    s.hut_y[i] = y + 4;
  }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  float t = us / 1000000.f;
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 96; ++x) {
      int b = s.band[x + y * 96];
      if (b < 0) {
        if (y >= s.m2[x])
          s.set(x, y, 4, 6 + group(.1f + (y - s.m2[x]) * .1f, 5), palette_rgb);
        else if (y >= s.m1[x])
          s.set(x, y, 3, 6 + group(.6f, 5), palette_rgb);
        else
          s.set(
              x, y, y < 2 ? 4 : 3,
              group(y / 5.f + fb(x * .05f - t * .05f, y * .4f, 2, 1) * .3f, 6),
              palette_rgb);
        continue;
      }
      int below = y < 35 ? s.band[x + (y + 1) * 96] : b,
          above = y > 0 ? s.band[x + (y - 1) * 96] : b;
      float haze = clamp(1 - y / 18.f) * .35f;
      if (below != b)
        s.set(x, y, 4, 21 + group(clamp(.2f + haze * 2), 4), palette_rgb);
      else if (s.wet[x + b * 96]) {
        float ripple = sinf(x * .4f + t * 1.2f + y) * .5f + .5f;
        bool shoot = (x + b * 3) % 3 == 0 && above == b;
        s.set(x, y, shoot ? 3 : 4,
              shoot ? 30 : 25 + group(clamp(.2f + haze + ripple * .4f), 4),
              palette_rgb);
      } else {
        float wave = sinf(x * .3f - t * 1.5f + y * .8f + b) * .5f + .5f,
              v = clamp(.3f + haze + (b % 2) * .18f + wave * .1f +
                        (above != b ? .3f : 0));
        s.set(x, y, 4, 11 + group(v, 10), palette_rgb);
      }
    }
  for (int i = 0; i < 2; ++i) {
    int x = i ? 66 : 30, y = s.hut_y[i];
    s.text(x - 2, y - 2, "54445", 37, palette_rgb);
    s.text(x - 3, y - 1, "6666666", 37, palette_rgb);
    s.text(x - 1, y, "474", 35, palette_rgb);
  }
  for (int y = 6; y < 32; ++y)
    for (int x = 0; x < 96; ++x) {
      float n = fb(x * .045f + t * (y < 18 ? .25f : -.18f), y * .22f, 4, 9),
            c = n * s.lane[y] * 1.7f - .45f;
      if (c > .06f)
        s.set(x, y, c > .2f ? 4 : 3, 31 + group(clamp(c * 2.5f), 4),
              palette_rgb);
    }
  s.finish(grid);
  return true;
}
} // namespace rice
namespace lavender {
#include "lavender-fields.inc"
struct State : Field<100> {
  int hill[100];
  float glow[1500];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.Field<100>::reset();
  for (int x = 0; x < 100; ++x)
    s.hill[x] = 14 - roundjs(fbm(x * .04, 3, 3, 8) * 5 + sin(x * .05) * 1.5);
  for (int y = 0; y <= 14; ++y)
    for (int x = 0; x < 100; ++x)
      s.glow[y * 100 + x] = expf(-hypotf((x - 30) / 2.f, y - 6) / 8);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  float t = us / 1000000.f;
  for (int y = 0; y <= 14; ++y)
    for (int x = 0; x < 100; ++x) {
      float c = fb(x * .03f + t * .03f, y * .3f, 3, 4);
      float v =
          clamp(y / 14.f * .75f + s.glow[y * 100 + x] * .4f + (c - .5f) * .25f);
      s.set(x, y, c > .62f ? 3 : v > .75f ? 4 : 2, group(v, 12), palette_rgb);
    }
  for (int y = 4; y <= 8; ++y)
    for (int x = 25; x <= 35; ++x) {
      float d = hypotf((x - 30) / 5.f, (y - 6) / 2.5f);
      if (d < 1)
        s.set(x, y, 4, 12 + (d > .7f), palette_rgb);
    }
  for (int x = 0; x < 100; ++x)
    for (int y = s.hill[x]; y <= 14; ++y)
      s.set(x, y, y == s.hill[x] ? 5 : 4,
            14 + (y == s.hill[x] ? 2
                  : y < 13       ? 1
                                 : 0),
            palette_rgb);
  s.text(60, 7, "0054445", 37, palette_rgb);
  s.text(60, 8, "04444444", 38, palette_rgb);
  s.text(60, 9, "06444446", 37, palette_rgb);
  s.text(63, 10, "4", 39, palette_rgb);
  s.text(63, 11, "4", 39, palette_rgb);
  s.text(67, 10, "00555555", 34, palette_rgb);
  s.text(67, 11, "054444445", 35, palette_rgb);
  s.text(67, 12, "00466464", 32, palette_rgb);
  s.text(67, 13, "00487484", 33, palette_rgb);
  bool lit = sin(us / 1e6 * .5) > -.4;
  s.set(70, 13, 8, 32 + (lit ? 4 : 1), palette_rgb);
  s.set(73, 13, 8, 32 + (lit ? 4 : 1), palette_rgb);
  s.set(73, 9, 5, 35, palette_rgb);
  for (int y = 15; y < 36; ++y) {
    // Exact rational row geometry avoids changing stripe membership at integer
    // seams.
    const double dy = y - 14, depth = 1 / dy, near = dy / 22;
    for (int x = 0; x < 100; ++x) {
      const double X = (x - 46) / dy, vx = X * 1.6, f = vx - floor(vx);
      const float wave = sinf(depth * 40 - t * 2.4f + X * .6f) * .5f + .5f;
      const float gust = fb(X * .6f - t * .3f, depth * 8 - t * .6f, 2, 5);
      if (f < .68 - near * .12) {
        bool edge = fmin(f, .68 - near * .12 - f) < .12;
        double v = clamp(.25 + near * .3 + wave * .25 + (gust - .5) * .5 +
                         (edge ? -.12 : 0));
        int glyph = near > .55   ? (wave > .6     ? 9
                                    : (x + y) % 2 ? 3
                                                  : 2)
                    : near > .2f ? 3
                                 : 4;
        s.set(x, y, glyph, 17 + group(v, 12), palette_rgb);
      } else
        s.set(x, y, near > .4f ? 2 : 3, 29 + group(near, 3), palette_rgb);
    }
  }
  s.finish(grid);
  return true;
}
} // namespace lavender
} // namespace
extern "C" {
extern const iscreen_scene_program_t iscreen_scene_rice_terraces = {
    "rice-terraces", sizeof(rice::State), rice::reset, rice::render};
extern const iscreen_scene_program_t iscreen_scene_lavender_fields = {
    "lavender-fields", sizeof(lavender::State), lavender::reset,
    lavender::render};
}
