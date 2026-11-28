/*
 * Native port of Studio library/pieces/train-at-dusk.js.
 * Original timing, noise seeds and draw order; bounded caller-owned state.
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
#include <cstring>
#include <initializer_list>
namespace {
using namespace pilot;
struct Palette {
  uint32_t p[62];
  int n;
  int add(std::initializer_list<uint32_t> a) {
    int o = n;
    for (auto c : a)
      p[n++] = c;
    return o;
  }
  int grad(std::initializer_list<uint32_t> stops, int count) {
    const int o = n;
    const uint32_t *a = stops.begin();
    for (int i = 0; i < count; ++i) {
      const double t = double(i) / (count - 1) * (stops.size() - 1);
      const int j = std::min(int(stops.size()) - 2, int(t));
      uint32_t c = 0;
      for (int sh = 0; sh <= 16; sh += 8) {
        const int lo = (a[j] >> sh) & 255, hi = (a[j + 1] >> sh) & 255;
        c |= uint32_t(roundjs(lo + (hi - lo) * (t - j))) << sh;
      }
      p[n++] = c;
    }
    return o;
  }
};
template <int W, int H = 36> struct Grid {
  iscreen_scene_cell_t cells[W * H];
  float unicode[0x2600 - 0x2000];
  float inks[256];
  void reset() {
    for (int c = 0; c < 256; ++c)
      inks[c] = iscreen_scene_ink(c);
    for (int c = 0x2000; c < 0x2600; ++c)
      unicode[c - 0x2000] = iscreen_scene_ink(c);
  }
  void clear() {
    for (auto &c : cells)
      c = {ISCREEN_SCENE_EMPTY, 0};

  }
  void put(int x, int y, uint32_t ch, int co, const Palette &p) {
    if (x >= 0 && x < W && y >= 0 && y < H) {
      const int i = x + y * W;
      cells[i] = {ch == ' ' ? ISCREEN_SCENE_EMPTY : p.p[co],
                  ch < 256 ? inks[ch] : unicode[ch - 0x2000]};

    }
  }
  void point(double x, double y, uint32_t ch, int co, const Palette &p) {
    put(int(std::floor(x)), int(std::floor(y)), ch, co, p);
  }
  void text(int x, int y, const char *str, int co, const Palette &p) {
    for (int i = 0; str[i]; ++i)
      put(x + i, y, uint8_t(str[i]), co, p);
  }
  void hline(int x0, int x1, int y, uint32_t ch, int co, const Palette &p) {
    for (int x = x0; x <= x1; ++x)
      put(x, y, ch, co, p);
  }
  void box(int x, int y, int w, int h, int co, const Palette &p) {
    hline(x + 1, x + w - 2, y, 0x2500, co, p);
    hline(x + 1, x + w - 2, y + h - 1, 0x2500, co, p);
    for (int j = 1; j < h - 1; ++j) {
      put(x, y + j, 0x2502, co, p);
      put(x + w - 1, y + j, 0x2502, co, p);
    }
    put(x, y, 0x250c, co, p);
    put(x + w - 1, y, 0x2510, co, p);
    put(x, y + h - 1, 0x2514, co, p);
    put(x + w - 1, y + h - 1, 0x2518, co, p);
  }
  void finish(uint8_t *out) {
    const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, out);
  }
};

struct State {
  Grid<104> g;
  Palette p;
  int hills[3][104];
  iscreen_scene_cell_t background[104 * 36];
  bool covered[104 * 36];
  int sky_end[104];
  float sky_glow[104], water_glow[104], mist[36];
};
void reset(void *ptr) {
  State &s = *static_cast<State *>(ptr);
  s.p.n = 0;
  s.g.reset();
  s.p.grad({0x141a40, 0x2e2e6a, 0x6a3a7a, 0xc45a6a, 0xf2945a, 0xffcf7a}, 16);
  s.p.add({0x3a2e5a, 0x2a2448, 0x1c1a36, 0x121226});
  s.p.grad({0x1a1424, 0x2e2236, 0x4a3646, 0x6a4e5a}, 5);
  s.p.add({0x0c0c16, 0x1a1a2a, 0xffd27a, 0xfff2c0, 0xff5a3a, 0xfffbe8});
  s.p.add({0x6a5a8a, 0x9a86aa});
  s.p.grad({0x0e1030, 0x2a2a5a, 0xc47a6a, 0xffc07a}, 5);
  for (int i = 0; i < 3; ++i)
    for (int x = 0; x < 104; ++x)
      s.hills[i][x] =
          13 + i * 4 +
          roundjs(fbm(x * (.03 + i * .015), i * 5, 3, 2 + i) * (7 - i) - 3);
  auto &g = s.g;
  const Palette &p = s.p;
  const auto put = [&](int x, int y, uint32_t ch, int c) { g.put(x,y,ch,c,p); };
  g.clear();
  for (int i = 0; i < 3; ++i)
    for (int x = 0; x < 104; ++x)
      for (int y = s.hills[i][x]; y < 36; ++y)
        put(x, y, y == s.hills[i][x] ? 0x2584 : 0x2588, 16 + i);
  for (int y = 19; y < 36; ++y)
    for (int x = 0; x < 104; ++x) {
      const int lx = (x + 4) % 13;
      const bool pier = lx < 3;
      const double u = (lx - 8) / 5.,
                   top = 22 + (1 - sqrt(fmax(0, 1 - u * u))) * 4;
      if (!pier && y > top)
        continue;
      const bool brick = (y + (x / 2) % 2) % 2 == 0,
                 edge = !pier && y < top + 1 && y >= top - .5;
      const int v = y <= 20           ? 3
                    : edge            ? 3
                    : pier && lx == 0 ? 3
                    : brick           ? 1
                                      : 2;
      put(x, y,
          y == 19 ? 0x2580
          : edge  ? 0x2584
          : brick ? 0x2593
                  : 0x2588,
          20 + v);
    }
  for (int x = 0; x < 104; ++x)
    put(x, 18, x % 3 == 0 ? 0x2565 : 0x2500, 22);

  std::memcpy(s.background, g.cells, sizeof s.background);
  for (int x = 0; x < 104; ++x) {
    s.sky_end[x] = std::min(18, std::min(s.hills[0][x], std::min(s.hills[1][x], s.hills[2][x])));
    s.sky_glow[x] = float(exp(-pow((x - 80) / 30., 2)) * .1);
    s.water_glow[x] = float(exp(-pow((x - 80) / 25., 2)));
  }
  for (int y = 0; y < 36; ++y) {
    s.mist[y] = float(exp(-pow((y - 27) / 3., 2)));
    for (int x = 0; x < 104; ++x) {
      const int lx = (x + 4) % 13;
      const double u = (lx - 8) / 5.;
      const double top = 22 + (1 - sqrt(fmax(0, 1 - u*u))) * 4;
      s.covered[y*104+x] = y >= 19 && (lx < 3 || y <= top);
    }
  }

}
bool render(void *ptr, uint32_t us, uint8_t *out) {
  if (!ptr || !out)
    return false;
  State &s = *static_cast<State *>(ptr);
  auto &g = s.g;
  const Palette &p = s.p;
  const double t = us / 1e6;
  const float tf = float(t);
  std::memcpy(g.cells, s.background, sizeof s.background);
  const auto put = [&](int x, int y, uint32_t ch, int c) {
    g.put(x, y, ch, c, p);
  };
  for (int y = 0; y < 36; ++y)
    for (int x = 0; x < 104; ++x) {
      if (y >= s.sky_end[x]) continue;
      const float c = fbm3_fast(x * .025f + tf * .03f, y * .3f, 7),
                   v = std::max(0.0f, std::min(1.0f, y / 20.f + (c - .5f) * .3f + s.sky_glow[x]));
      put(x, y,
          c > .62f   ? 0x2593
          : v > .75f ? 0x2588
                     : 0x2592,
          std::min(int(v * 16.f), 15));
    }
  put(18, 3, sin(t * 1.3) > -.5 ? '*' : 0xb7, 30);
  for (int y = 29; y < 36; ++y)
    for (int x = 0; x < 104; ++x) {
      if (s.covered[y*104+x]) continue;
      const float nx = x * .08f - tf * .3f, ny = y * .6f;
      const float w = (2.f * noise_fast(nx,ny,9) + noise_fast(nx*2.f,ny*2.f,26)) / 3.f,
                   v = std::max(0.f, std::min(1.f, .25f + (w-.5f)*.6f + s.water_glow[x]*.4f*(w>.5f?1.f:.3f)));
      put(x, y,
          w > .6f    ? 0x2248
          : v > .45f ? 0x2593
                     : 0x2592,
          33 + std::min(int(v * 5.f), 4));
    }
  for (int y = 24; y < 31; ++y)
    for (int x = 0; x < 104; ++x) {
      if (s.covered[y*104+x]) continue;
      const float m = fbm3_fast(x*.06f+tf*.15f,y*.4f,21) * s.mist[y];
      if (m > .42f)
        put(x, y, m > .55f ? 0x2592 : 0x2591, 31 + (m > .55f));
    }
  const int tx = roundjs(fmod(t * 9 + 75, 210) - 96), ty = 15;
  for (int c = 0; c < 6; ++c) {
    const int x0 = tx + c * 14;
    for (int x = x0; x < x0 + 13; ++x) {
      put(x, ty, 0x2584, 26);
      const int lx = x - x0;
      const bool win = lx >= 2 && lx <= 10 && lx % 3 != 1,
                 flick = sin(t * .5 + c * 1.7 + lx) > -.9;
      put(x, ty + 1, 0x2588, win && flick ? 27 + ((c + lx) % 5 == 0) : 26);
      put(x, ty + 2, lx % 4 == 1 ? 'o' : 0x2580, 25);
    }
    put(x0 + 13, ty + 1, 0x2550, 25);
  }
  const int lx = tx + 84;
  const auto text = [&](int x, int y, std::initializer_list<uint32_t> chars,
                        int c) {
    for (auto ch : chars)
      put(x++, y, ch, c);
  };
  text(lx, ty - 1, {' ', ' ', ' ', ' ', 0x2584, 0x2584}, 25);
  text(lx, ty,
       {0x2584, 0x2584, 0x2584, 0x2584, 0x2588, 0x2588, 0x2584, 0x2584, 0x2584},
       26);
  text(lx, ty + 1,
       {0x2588, 0x2588, 0x2588, 0x2588, 0x2588, 0x2588, 0x2588, 0x2588, 0x2588,
        0x2599},
       26);
  put(lx + 6, ty + 1, 0x25aa, 27);
  text(lx, ty + 2,
       {0x2580, 'o', 0x2580, 0x2580, 'o', 0x2580, 0x2580, 'o', 0x2580, 0x2580},
       25);
  put(lx + 10, ty + 1, 0x25cf, 30);
  for (int i = 0; i < 8; ++i)
    put(lx + 11 + i, ty + 1, i < 3 ? 0x2550 : 0x2500, 25 + (i < 4 ? 3 : 2));
  put(lx + 1, ty - 1, sin(t * 6) > 0 ? 0x2022 : 0xb7, 29);
  for (int x = std::max(0, tx); x < std::min(104, lx); ++x)
    if ((x - tx) % 3 != 1)
      put(x, 18, 0x2500, 27);
  g.finish(out);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_train_at_dusk = {
    "train-at-dusk", sizeof(State), reset, render};
