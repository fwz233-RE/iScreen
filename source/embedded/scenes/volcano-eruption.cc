/* Native port of library/pieces/volcano-eruption.js.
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
    0x04030a, 0x0a050e, 0x100613, 0x190814, 0x250b14, 0x330d14, 0x461213,
    0x5a1612, 0x140c10, 0x201417, 0x2b1c1e, 0x372525, 0x442e2c, 0x58342d,
    0x753727, 0x943e23, 0xba5026, 0xe0622a, 0x080406, 0x110708, 0x1a090a,
    0x260d0c, 0x33120f, 0x461911, 0x5e2314, 0x782d17, 0x963a19, 0xb4461c,
    0xa8200c, 0xc83a0f, 0xe85411, 0xf57117, 0xfc901d, 0xffae32, 0xffcb55,
    0xffe37b, 0xffeda5, 0xfff8d0, 0x6a5a70};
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
  float chan[4][R], tex[C * R];
  double bombs[70][4], sparks[50][3];
  int stars[30][2];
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
  const double k[] = {-.95, .15, 1.05, -.35};
  for (int c = 0; c < 4; ++c)
    for (int y = 0; y < R; ++y)
      s.chan[c][y] = 48 + k[c] * (y - 13) * 1.4 + sin(y * .45 + c * 2) * 2.2 +
                     (pilot::noise(y * .2, c * 2, 3) - .5) * 4;
  for (int y = 0; y < R; ++y)
    for (int x = 0; x < C; ++x)
      s.tex[x + y * C] = pilot::fbm(x * .15, y * .3, 3, 2);
  uint32_t seed = 9;
  for (auto &v : s.bombs) {
    v[0] = (rnd(seed) - .5) * 16;
    v[1] = 9 + rnd(seed) * 9;
    v[2] = 1.4 + rnd(seed) * 1.2;
    v[3] = rnd(seed) * 5;
  }
  for (auto &v : s.sparks) {
    v[0] = rnd(seed);
    v[1] = rnd(seed) * 20;
    v[2] = rnd(seed) * 6.283185307179586;
  }
  for (auto &v : s.stars) {
    v[0] = int(rnd(seed) * C);
    v[1] = int(rnd(seed) * 12);
  }
}
bool render(void *m, uint32_t us, uint8_t *grid) {
  State &s = *static_cast<State *>(m);
  const float t = us / 1000000.0f;
  float pulse = .75f + .25f * sinf(t * 2.3f) * sinf(t * .9f);
  for (int y = 0; y < R; ++y)
    for (int x = 0; x < C; ++x) {
      float d = hypotf((x - 48) / 2.f, y - 13),
            v = cl(.2f + y / 36.f * .35f + expf(-d / 20) * .65f * pulse);
      put(s, x, y, v > .5f ? 0x2592 : 0x2591, pal(0, 8, v));
    }
  for (auto &v : s.stars)
    if (expf(-hypotf((v[0] - 48) / 2.f, v[1] - 13) / 14) < .2f)
      put(s, v[0], v[1], 0xb7, 38);
  for (int y = 0; y < 14; ++y) {
    float up = 13 - y, cx = 48 + up * .7f + sinf(t * .3f + y * .2f) * 2,
          w = 3 + up * 1.6f;
    for (int x = std::max(0, int(floorf(cx - w * 1.5f)));
         x < fminf(C, cx + w * 1.5f); ++x) {
      float e = fabsf(x - cx) / w,
            n = fbm(x * .09f - t * .1f, y * .22f + t * .5f, 4, 6),
            dns = n * 1.4f - e * .6f;
      if (dns > .15f) {
        float lit = cl(expf(-up / 4) * pulse + (1 - e) * .15f);
        shade(s, x, y, .3f + dns * 1.4f,
              pal(8, 10, cl(.3f + dns * .4f + lit * .6f)));
      }
    }
  }
  for (int y = 13; y < R; ++y) {
    float yy = std::min(y, 33) - 13, h = 4.5f + yy * 1.25f + yy * yy / 324 * 15;
    for (int x = 0; x < C; ++x) {
      if (!(fabsf(x - 48) < h + (noise(x * .3f, y, 1) - .5f) * 2) && y < 31)
        continue;
      float lava = 0;
      for (int c = 0; c < 4; ++c) {
        if (y < 14 + c)
          continue;
        float w = .7f + (y - 13) * .05f, dd = fabsf(x - s.chan[c][y]);
        if (dd < w)
          lava = fmaxf(lava, 1 - dd / (w + .5f));
        else if (dd < w + 3)
          lava = fmaxf(lava, -(1 - (dd - w) / 3));
      }
      if (y == 13 && abs(x - 48) < 5)
        lava = 1;
      if (y >= 31)
        for (int c = 0; c < 4; ++c) {
          float pd = hypotf((x - s.chan[c][31]) / 5, y - 32.5f);
          if (pd < 1)
            lava = fmaxf(lava, 1 - pd * .6f);
        }
      if (lava > 0) {
        float flow = fbm(x * .4f, y * .6f - t * 2.2f, 3, 4),
              v = cl(.25f + lava * .3f + flow * .6f * pulse);
        put(s, x, y, flow > .55f ? 0x2588 : 0x2593, pal(28, 10, v));
      } else {
        float glow = lava < 0 ? -lava * .5f : 0,
              crest = expf(-(y - 13) / 3.f) * .4f * pulse,
              rim = fabsf(x - 48) > h - 2 ? .12f : 0,
              v = cl(s.tex[x + y * C] * .6f + .12f + glow + crest + rim +
                     (y - 13) / 60.f);
        shade(s, x, y, .55f + v, pal(18, 10, v));
      }
    }
  }
  const double et = us / 1000000.0;
  for (auto &v : s.sparks) {
    double a = fmod(et * .25 + v[0], 1), up = a * 18,
           x = 48 + up * .7 + sin(et * 2 + v[2]) * (1 + up * .5), y = 13 - up;
    put(s, x, y, a < .5 ? 0x2022 : 0xb7, pal(28, 10, cl(.9 - a)));
  }
  for (auto &v : s.bombs) {
    double a = fmod(et + v[3], v[2]), x = 48 + v[0] * a,
           y = 12 - v[1] * a + 9 * a * a;
    if (y > 14 + (fabs(x - 48) > 5 ? (fabs(x - 48) - 4) * .7 : 0))
      continue;
    float value = cl(1 - a / v[2]);
    put(s, x, y,
        value > .6f   ? 0x25cf
        : value > .3f ? 0x2022
                      : 0xb7,
        pal(28, 10, .35f + value * .65f));
  }
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_volcano_eruption = {
    "volcano-eruption", sizeof(State), reset, render};
