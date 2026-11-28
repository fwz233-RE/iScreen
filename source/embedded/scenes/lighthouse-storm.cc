/* Native port of library/pieces/lighthouse-storm.js.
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
    0x06080e, 0x0b1019, 0x111823, 0x18212e, 0x202b39, 0x2a3645, 0x354352,
    0x435161, 0x566676, 0x6a7a8a, 0x6a6a50, 0xa29e6d, 0xd3ca8a, 0xf4e8a6,
    0xfff6c6, 0xfffbe8, 0x04101a, 0x081924, 0x0d212f, 0x122d3b, 0x183949,
    0x204758, 0x2b5869, 0x36687a, 0x7a9aa8, 0xc8dce4, 0xffffff, 0x121216,
    0x1e1e24, 0x2b2b33, 0x393943, 0x4c4c57, 0x62626e, 0x7a1414, 0xc42a24,
    0x9aa0a8, 0xe8ecf0, 0x14181e, 0x2a3038, 0xc8d8ff, 0xffffff, 0x5a6a7a,
    0x8a9aaa};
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
  float rock[C];
  int bolt[22];
  double drops[180][4], spray[60][3];
};
void put(State &s, float xx, float yy, uint32_t ch, int p) {
  int x = int(floorf(xx)), y = int(floorf(yy));
  if (x >= 0 && y >= 0 && x < C && y < R)
    s.cells[x + y * C] = {P[p], iscreen_scene_ink(ch)};
}
void shade(State &s, int x, int y, float v, int p) {
  s.cells[x + y * C] = {P[p],
                        s.ink[std::min(3, std::max(0, int(floorf(v * 4))))]};
}
void reset(void *m) {
  State &s = *static_cast<State *>(m);
  for (int i = 0; i < 4; ++i)
    s.ink[i] = iscreen_scene_ink(i == 3 ? 0x2588 : 0x2591 + i);
  uint32_t seed = 41;
  for (int x = 0; x < C; ++x) {
    double d = abs(x - 72);
    s.rock[x] =
        d < 18 ? 25 + d * d * .03 + (pilot::noise(x * .4, 0, 3) - .5) * 3 : 99;
  }
  double x = 24;
  for (int y = 0; y < 22; ++y) {
    s.bolt[y] = pilot::roundjs(x);
    x += (rnd(seed) - .5) * 3;
  }
  for (auto &v : s.drops) {
    v[0] = rnd(seed) * C;
    v[1] = rnd(seed) * R;
    v[2] = 26 + rnd(seed) * 14;
    v[3] = rnd(seed) < .3 ? 1 : 0;
  }
  for (auto &v : s.spray) {
    v[0] = (rnd(seed) - .5) * 2;
    v[1] = 6 + rnd(seed) * 10;
    v[2] = rnd(seed) * .6;
  }
}
bool render(void *m, uint32_t us, uint8_t *grid) {
  State &s = *static_cast<State *>(m);
  const float t = us / 1000000.0f;
  float dx = cosf(t * 1.2f), toward = sinf(t * 1.2f), ft = fmodf(t, 7),
        flash = ft < .12f || (ft > .22f && ft < .3f), len = 80 * fabsf(dx);
  for (int y = 0; y < 22; ++y)
    for (int x = 0; x < C; ++x) {
      float n = fbm(x * .05f - t * .35f, y * .18f + t * .05f, 4, 2),
            v = cl(.05f + (n - .3f) * 1.4f + y / 22.f * .2f + flash * .4f),
            xx = x - 70, yy = y - 6, b = 0;
      if (((xx > 0) - (xx < 0)) == ((dx > 0) - (dx < 0)) && fabsf(xx) < len) {
        float a = yy / (.6f + fabsf(xx) * .13f);
        b = expf(-a * a) * (1 - fabsf(xx) / (len + 1)) *
            (.45f + .55f * fabsf(dx));
      }
      b = fmaxf(b, expf(-hypotf(xx / 2, yy) / 3) * fmaxf(0, toward) * 1.2f);
      shade(s, x, y, b > .18f ? .3f + b : .4f + v * .6f,
            b > .18f ? pal(10, 6, cl(b * .8f + n * .3f)) : pal(0, 10, v));
    }
  if (flash)
    for (int y = 0; y < 22; ++y) {
      put(s, s.bolt[y], y, 0x2588, 40);
      put(s, s.bolt[y] + 1, y, 0x2593, 39);
    }
  for (int y = 22; y < R; ++y)
    for (int x = 0; x < C; ++x) {
      float d = (y - 22) / 14.f,
            w = fbm(x * .07f + t * .4f, y * .45f - t * .3f, 4, 7),
            sw = sinf(x * .18f - t * 2.2f + y * .9f);
      if (w > .6f && sw > .2f) {
        put(s, x, y, w > .68f ? 0x2588 : 0x2593,
            pal(24, 3, cl((w - .6f) * 10)));
        continue;
      }
      float lit = fmaxf(0, -dx) * expf(-fabsf(x - 50) / 25) * .25f;
      shade(
          s, x, y, .5f + w * .5f,
          pal(16, 8, cl(.2f + d * .3f + (w - .5f) * .9f + flash * .3f + lit)));
    }
  for (int x = 0; x < C; ++x)
    for (int y = int(ceilf(s.rock[x])); y < R; ++y) {
      float n = noise(x * .35f, y * .6f, 12);
      put(s, x, y, n > .55f ? 0x2593 : 0x2588,
          pal(27, 6,
              cl(n * .8f + (y == int(ceilf(s.rock[x])) ? .3f : 0) +
                 flash * .3f)));
    }
  for (int y = 9; y < 26; ++y) {
    float hw = 2 + (y - 6) * .09f;
    for (int x = int(floorf(70 - hw + .5f)); x <= int(floorf(70 + hw + .5f));
         ++x)
      put(s, x, y, 0x2588, ((y - 9) / 3 % 2 ? 33 : 35) + (x > 70));
  }
  const uint32_t rail[] = {0x2564, 0x2550, 0x2550, 0x2550,
                           0x2550, 0x2550, 0x2564},
                 roof[] = {0x2584, 0x2588, 0x2588, 0x2588, 0x2584};
  for (int i = 0; i < 7; ++i)
    put(s, 67 + i, 8, rail[i], 38);
  for (int i = 0; i < 5; ++i)
    put(s, 68 + i, 5, roof[i], 37);
  put(s, 70, 4, 0x25b2, 38);
  float lamp = .6f + .4f * fmaxf(fabsf(dx), toward);
  for (int y = 6; y <= 7; ++y) {
    put(s, 68, y, 0x2502, 38);
    put(s, 72, y, 0x2502, 38);
    for (int x = 69; x <= 71; ++x)
      put(s, x, y, 0x2588, pal(10, 6, lamp * (y == 7 ? .85f : 1)));
  }
  put(s, 71, 23, 0x2580, pal(10, 6, .5f));
  put(s, 69, 18, 0x2584, 37);
  for (int k = 0; k < 2; ++k) {
    float cyc = fmodf(t * .45f + k * .5f, 1);
    int bx = k ? 87 : 55;
    for (auto &v : s.spray) {
      float a = cyc * 2.2f - v[2];
      if (a < 0 || a > 1.6f)
        continue;
      float x = bx + v[0] * a * 6 * (k ? 1 : -1) + v[0] * 2,
            y = 26 - v[1] * a + 8 * a * a;
      if (y <= 27)
        put(s, x, y, a < .8f ? 0x2588 : 0x2593, pal(24, 3, cl(1.2f - a)));
    }
  }
  // Keep moving drop coordinates in source precision: floor boundaries affect
  // draw order.
  const double exact_t = us / 1000000.0;
  for (auto &v : s.drops) {
    double y = fmod(v[1] + exact_t * v[2], 38) - 1,
           x = fmod(fmod(v[0] - y * .45 - exact_t * 6, C) + C, C);
    put(s, float(x), float(y), '/', 41 + int(v[3]));
  }
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_lighthouse_storm = {
    "lighthouse-storm", sizeof(State), reset, render};
