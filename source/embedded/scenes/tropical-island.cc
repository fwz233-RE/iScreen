/* Native port of library/pieces/tropical-island.js.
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
constexpr int C = 96, R = 36;
constexpr uint32_t P[] = {
    0x1c64c8, 0x2772d0, 0x3180d8, 0x3c8ee0, 0x509ee5, 0x64adeb, 0x78bdf0,
    0x91cbf5, 0xabdafa, 0xc4e8ff, 0xfff6c8, 0xffffff, 0xb0cce8, 0xd3e4f5,
    0xedf5fd, 0xffffff, 0x06407e, 0x074f8d, 0x095f9d, 0x0b6fab, 0x0d83b5,
    0x0f96bf, 0x17a9c6, 0x26bacb, 0x34cccf, 0x4fd9d4, 0x6de4da, 0x8cf0e0,
    0xd8fff8, 0xffffff, 0xc89a58, 0xd6ac6b, 0xe5bf7e, 0xf0d095, 0xf7e0ae,
    0xfff0c8, 0x5a3a1e, 0x8a6034, 0x0e4a1e, 0x186725, 0x26852d, 0x40a537,
    0x62c040, 0x8ad84a, 0x3a2410};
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
struct State {
  iscreen_scene_cell_t cells[C * R];
  float ink[4];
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
}
bool render(void *m, uint32_t us, uint8_t *grid) {
  State &s = *static_cast<State *>(m);
  const float t = us / 1000000.0f;
  for (int y = 0; y < 14; ++y)
    for (int x = 0; x < C; ++x) {
      float d = hypotf((x - 22) / 2.f, y - 4),
            v = cl(y / 14.f * .9f + expf(-d / 7) * .6f),
            c = fbm(x * .06f - t * .08f, y * .3f, 4, 3) *
                (1 - fabsf(y - 8) / 6);
      if (d < 2.6f)
        put(s, x, y, 0x2588, 10 + (d < 1.6f));
      else if (c > .36f)
        put(s, x, y,
            c > .48f   ? 0x2588
            : c > .42f ? 0x2593
                       : 0x2592,
            pal(12, 4, cl((c - .36f) * 5 + (8 - y) * .08f)));
      else
        put(s, x, y, v > .5f ? 0x2588 : 0x2593, pal(0, 10, v));
    }
  for (int y = 14; y < R; ++y)
    for (int x = 0; x < C; ++x) {
      float d = (y - 14) / 22.f, isl = hypotf((x - 54) / 26.f, (y - 26) / 7.f),
            shallow = cl(1.4f - isl),
            w = fbm(x * .08f - t * .25f, y * .5f + t * .12f, 3, 5),
            a = (x - 22) / (3 + d * 6);
      float glit =
          expf(-a * a) * (.5f + .5f * sinf(t * 3 + x * .9f + y * 2.1f));
      if (glit > .7f && w > .45f) {
        put(s, x, y, 0x2593, 29);
        continue;
      }
      float v = cl(.15f + d * .35f + shallow * .55f + (w - .5f) * .5f);
      bool crest = sinf(x * .12f + y * 1.3f - t * 1.6f + w * 4) > .975f;
      put(s, x, y,
          crest     ? 0x2580
          : w > .6f ? 0x2593
                    : 0x2588,
          crest ? 28 : pal(16, 12, v));
    }
  for (int y = 22; y < 31; ++y)
    for (int x = 32; x <= 76; ++x) {
      float a = atan2f(y - 26, (x - 54) / 3.f),
            lap = .08f * sinf(t * 2.2f + a * 3) + .04f * sinf(t * 3.7f - a * 5),
            rr = hypotf((x - 54) / 19.f, (y - 26) / 3.6f);
      if (rr < .88f + lap)
        put(s, x, y, 0x2588,
            pal(30, 6, cl(.4f + (26 - y) * .12f + noise(x * .4f, y, 9) * .3f)));
      else if (rr < 1.08f + lap)
        put(s, x, y, 0x2593, 28 + (rr < 1 + lap));
      else if (rr < 1.18f + lap * 1.5f && sinf(a * 9 + t * 2) > 0)
        put(s, x, y, 0x2592, 28);
    }
  const int bx[] = {47, 56, 64}, by[] = {25, 24, 25}, h[] = {13, 16, 11},
            ph[] = {0, 2, 4};
  const float lean[] = {-.35f, .15f, .45f};
  for (int p = 0; p < 3; ++p) {
    float sway = sinf(t * 1.3f + ph[p]) * .6f, tx = bx[p], ty = by[p];
    for (int j = 0; j < h[p]; ++j) {
      float f = float(j) / h[p];
      tx = bx[p] + lean[p] * j + f * f * (lean[p] * 6 + sway);
      ty = by[p] - j;
      put(s, tx, ty, j % 2 ? 0x2593 : 0x2588, 36 + j % 2);
      put(s, tx + 1, ty, j % 2 ? 0x2592 : 0x2593, 36);
    }
    tx += .5f;
    ty -= .5f;
    for (int k = 0; k < 8; ++k) {
      float a = k / 8.f * 6.28318530718f + .2f +
                sinf(t * 1.6f + k + ph[p]) * .08f,
            dx = cosf(a), dir = sinf(a);
      int len = 9 + k % 3;
      for (int j = 0; j <= len; ++j) {
        float fx = tx + dx * j * 1.7f + sway * j * .1f,
              fy = ty + dir * j * .45f + .022f * j * j * 1.6f,
              v = cl(.25f + (1 - float(j) / len) * .4f + (dir < 0 ? .3f : 0));
        put(s, fx, fy, j == len ? 0x2592 : 0x2588, pal(38, 6, v));
        if (j > 2 && j < len - 1)
          put(s, fx, fy + 1, 0x2592, pal(38, 6, v * .6f));
      }
    }
    put(s, tx - 1, ty + 1, 0x25cf, 44);
    put(s, tx + 1, ty + 1, 0x25cf, 44);
  }

  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_tropical_island = {
    "tropical-island", sizeof(State), reset, render};
