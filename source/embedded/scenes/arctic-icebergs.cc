/* Native port of library/pieces/arctic-icebergs.js.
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
#include <algorithm>
#include <cmath>
namespace {
constexpr int C = 100, R = 36;
constexpr uint32_t P[] = {
    0x03060f, 0x050c1a, 0x061224, 0x09182f, 0x0c1e39, 0x102543, 0x152c4e,
    0x1a3458, 0x0e4a3a, 0x15704d, 0x209864, 0x34c280, 0x60dda0, 0x9af0c0,
    0x1a3a5a, 0x284f74, 0x36658e, 0x4f7fa7, 0x6c9ac0, 0x89b4d4, 0xa6cbe3,
    0xc2dff1, 0xdaedf8, 0xf2fbff, 0x02050c, 0x040c17, 0x071423, 0x0b1d30,
    0x10283f, 0x173350, 0x0e3a52, 0x1a5a72, 0x8090b0, 0xe0e8ff};
constexpr iscreen_scene_tone_t tone = {C, R, false, 0, 0, 0, -1, 0, 0};
float cl(float v) { return fmaxf(0, fminf(1, v)); }
int pal(int off, int n, float v) {
  return off + std::min(n - 1, std::max(0, int(floorf(v * n))));
}
float noise(float x, float y, int seed) {
  return pilot::noise_fast(x, y, seed);
}
float fbm(float x, float y, int oct, int seed) {
  float v = 0, a = .5f, n = 0;
  for (int i = 0; i < oct; ++i) {
    v += a * noise(x, y, seed + i * 17);
    n += a;
    a *= .5f;
    x *= 2;
    y *= 2;
  }
  return v / n;
}
double rnd(uint32_t &a) {
  a += 0x6d2b79f5u;
  uint32_t t = (a ^ (a >> 15)) * (a | 1u);
  t ^= t + (t ^ (t >> 7)) * (t | 61u);
  return double(t ^ (t >> 14)) / 4294967296.0;
}
struct State {
  iscreen_scene_cell_t cells[C * R];
  float ink[4];
  struct Star {
    int x, y;
    float b, ph;
  } stars[70];
  float prof[4][33];
};
void put(State &s, float xx, float yy, uint32_t ch, int p) {
  int x = int(floorf(xx)), y = int(floorf(yy));
  if (x >= 0 && y >= 0 && x < C && y < R)
    s.cells[x + y * C] = {P[p], iscreen_scene_ink(ch)};
}
void reset(void *m) {
  State &s = *static_cast<State *>(m);
  for (int i = 0; i < 4; ++i)
    s.ink[i] = iscreen_scene_ink(i == 3 ? 0x2588 : 0x2591 + i);
  uint32_t seed = 61;
  for (auto &v : s.stars) {
    v.x = int(rnd(seed) * C);
    v.y = int(rnd(seed) * 19);
    v.b = rnd(seed);
    v.ph = rnd(seed) * 6.28;
  }
  const int widths[] = {16, 9, 12, 4}, heights[] = {11, 6, 9, 3};
  for (int k = 0; k < 4; ++k)
    for (int i = -widths[k]; i <= widths[k]; ++i) {
      double u = double(i) / widths[k];
      double base = heights[k] * pow(fmax(0, 1 - u * u), .35) *
                    (.6 + .45 * pilot::noise(i * .2, (k + 1) * 3, 4));
      double jag =
          (pilot::noise(i * .5, (k + 1) * 10, 7) - .5) * heights[k] * .3;
      s.prof[k][i + widths[k]] = fmax(0, base + jag);
    }
}
bool render(void *m, uint32_t us, uint8_t *grid) {
  State &s = *static_cast<State *>(m);
  const float t = us / 1000000.0f;
  for (int y = 0; y < 21; ++y)
    for (int x = 0; x < C; ++x) {
      float v = y / 21.f, cy = 5 + sinf(x * .06f + t * .25f) * 2.5f +
                               sinf(x * .021f - t * .15f) * 2;
      float rays = fbm(x * .25f + t * .15f, t * .1f, 2, 13),
            d = (y - cy) / (3 + rays * 3);
      float a = expf(-d * d) * (.3f + rays) *
                (.65f + .35f * sinf(t * .4f + x * .03f));
      put(s, x, y,
          a > .32f ? (a > .75f  ? 0x2593
                      : a > .5f ? 0x2592
                                : 0x2591)
                   : (v > .6f ? 0x2592 : 0x2591),
          a > .32f ? pal(8, 6, a) : std::min(7, int(floorf(v * 7 + rays))));
    }
  for (auto v : s.stars) {
    uint32_t c = s.cells[v.x + v.y * C].rgb;
    bool aur = false;
    for (int i = 8; i < 14; ++i)
      aur |= c == P[i];
    if (!aur && sinf(t * 1.5f + v.ph) > -.3f)
      put(s, v.x, v.y, v.b > .85f ? '*' : 0xb7, 32 + (v.b > .6f));
  }
  for (int y = 21; y < R; ++y)
    for (int x = 0; x < C; ++x) {
      float d = (y - 21) / 15.f,
            w = fbm(x * .06f - t * .25f, y * .5f + t * .15f, 3, 3),
            sw = sinf(x * .12f + y * .9f - t * 1.6f) * .15f;
      float a = (x - 50 - sinf(t * .25f) * 20) / 30;
      float aur = expf(-a * a) * (w > .55f) * (1 - d),
            v = cl(.35f + d * .3f + (w - .5f) * .7f + sw);
      put(s, x, y,
          aur > .45f ? '-'
          : v > .6f  ? 0x2593
          : v > .35f ? 0x2592
                     : 0x2591,
          aur > .45f ? 10 : pal(24, 6, v));
    }
  const int cx[] = {22, 62, 84, 44}, width[] = {16, 9, 12, 4},
            phase[] = {0, 2, 4, 1};
  for (int k = 0; k < 4; ++k) {
    float bob = sinf(t * .9f + phase[k]) * .6f,
          drift = sinf(t * .05f + phase[k]) * 3;
    for (int i = 0; i <= 2 * width[k]; ++i) {
      int x = int(floorf(cx[k] + drift + .5f)) + i - width[k];
      float top = 21 - s.prof[k][i] + bob,
            slope = s.prof[k][std::min(2 * width[k], i + 1)] -
                    s.prof[k][std::max(0, i - 1)];
      for (int y = int(floorf(top)); y < 21; ++y) {
        float lit =
            cl(.62f - float(i - width[k]) / width[k] * .4f - (y - top) * .035f +
               slope * .06f + (noise(x * .4f, y * .7f, 3) - .5f) * .3f +
               (y == int(floorf(top)) ? .2f : 0));
        put(s, x, y,
            lit > .75f   ? 0x2588
            : lit > .45f ? 0x2593
                         : 0x2592,
            pal(14, 10, lit));
      }
      int shelf = int(floorf(s.prof[k][i] * .5f + .5f));
      for (int y = 21; y < std::min(R, 21 + shelf); ++y) {
        bool wob = sinf(y * 2 + t * 2 + x * .3f) > .2f;
        put(s, x + wob, y, wob ? 0x2592 : 0x2591, 30 + (y - 21 < 2));
      }
      put(s, x, 21, 0x2580, 22);
    }
  }
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_arctic_icebergs = {
    "arctic-icebergs", sizeof(State), reset, render};
