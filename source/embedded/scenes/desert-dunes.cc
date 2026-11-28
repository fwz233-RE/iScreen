/* Native port of library/pieces/desert-dunes.js.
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
    0x2f6fb6, 0x4482c1, 0x5a95cc, 0x71a7d5, 0x8eb9d9, 0xabcadd, 0xc4d5d6,
    0xdadac4, 0xf0deb2, 0xf8e2b3, 0xfbe5bb, 0xffe9c2, 0xfff0b8, 0xfff8dc,
    0xffffff, 0xd98d4a, 0xe39e54, 0xedae5f, 0xf4bd6d, 0xfbcc7f, 0xffd992,
    0xffe4ab, 0xfff0c4, 0x5a2a1c, 0x6d3421, 0x803f26, 0x924a2c, 0xa35733,
    0xb4643a, 0xa8683a, 0xd29a5a, 0xecc48a};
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
  float ridge[4][C + 2];
  int8_t owner[C * R];
  int crest[4][C];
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
}
bool render(void *m, uint32_t us, uint8_t *grid) {
  State &s = *static_cast<State *>(m);
  const float t = us / 1000000.0f;
  const float base[] = {15, 20, 26, 33}, amp[] = {3, 5, 7, 9},
              wl[] = {26, 34, 44, 60}, drift[] = {.4f, .7f, 1.1f, 1.6f};
  for (int i = 0; i < 4; ++i) {
    for (int x = 0; x < C + 2; ++x) {
      float u = (x - 1 + t * drift[i]) / wl[i] + i * .37f, f = u - floorf(u);
      float dune = f < .72f ? f / .72f : (1 - f) / .28f;
      s.ridge[i][x] =
          base[i] - amp[i] * (.8f * dune + .2f * noise(u * 3, i, 7)) + 2;
    }
    int c = -99;
    for (int x = 0; x < C; ++x) {
      auto &r = s.ridge[i];
      if (r[x + 1] < r[x] && r[x + 1] <= r[x + 2])
        c = x;
      s.crest[i][x] = c;
    }
  }
  for (int x = 0; x < C; ++x)
    for (int y = 0; y < R; ++y) {
      int i = -1;
      for (int k = 3; k >= 0; --k)
        if (y >= s.ridge[k][x + 1]) {
          i = k;
          break;
        }
      s.owner[x + y * C] = i;
      if (i < 0) {
        float d = hypotf((x - C * .2f) / 2, y - 5),
              shimmer = y > 9 ? sinf(x * .5f + t * 6 + y) * .06f : 0;
        float v = cl(.1f + y / 16.f * .75f + expf(-d / 8) * .5f + shimmer +
                     (fbm(x * .05f - t * .05f, y * .3f, 2, 4) - .5f) * .15f);
        if (d < 3.4f)
          put(s, x, y, 0x2588, pal(12, 3, 1 - d / 3.4f));
        else if (d < 6)
          put(s, x, y, 0x2593, pal(0, 12, fmaxf(v, .95f)));
        else
          shade(s, x, y, .45f + v * .55f, pal(0, 12, v));
      }
    }
  for (int x = 0; x < C; ++x)
    for (int y = 0; y < R; ++y) {
      int i = s.owner[x + y * C];
      if (i < 0)
        continue;
      auto &r = s.ridge[i];
      float slope = r[x + 2] - r[x], depth = y - r[x + 1], far = (3 - i) * .12f;
      int dc = x - s.crest[i][x];
      if (dc >= 0 && dc < wl[i] * .6f && depth < .5f + dc * .9f &&
          slope > -.2f) {
        float v = cl(.25f + far + depth * .05f +
                     (noise(x * .3f, y * .6f, 3) - .5f) * .3f);
        shade(s, x, y, .55f + v * .45f, pal(23, 6, v));
      } else {
        float rip =
            sinf(x * .55f + y * 2.2f - depth * .8f + t * .4f * drift[i]);
        float v = cl(.45f + far - slope * .6f + rip * .12f - depth * .05f +
                     (noise(x * .2f, y * .5f, 9) - .5f) * .2f);
        put(s, x, y, rip > .6f ? 0x2593 : 0x2588, pal(15, 8, v));
      }
    }
  for (int i = 0; i < 4; ++i)
    for (int x = 1; x < C; ++x) {
      auto &r = s.ridge[i];
      if (!(r[x + 1] < r[x] && r[x + 1] <= r[x + 2]))
        continue;
      int len = 8 + i * 4;
      for (int k = 0; k < len; ++k) {
        float gust = fbm(k * .25f - t * 3, i * 5 + x * .1f, 2, 13),
              fade = 1 - float(k) / len;
        if (gust * fade > .22f)
          put(s, x + k, r[x + 1] - 1 - k * .12f + sinf(k * .6f - t * 5) * .6f,
              gust * fade > .36f ? 0x2588 : 0x2593, pal(29, 3, fade));
      }
    }
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_desert_dunes = {
    "desert-dunes", sizeof(State), reset, render};
