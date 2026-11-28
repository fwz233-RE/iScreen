/* Native Studio campfire-under-stars and savanna-sunset; kit.js RNG and
 * drawing. MIT License Copyright (c) 2026 ASCII Magic (ascii-magic.com)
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
#include <stdlib.h>
namespace {
using pilot::clamp;
using pilot::roundjs;
float fb(float x, float y, int oct, int seed) {
  float sum = 0, amp = .5f, norm = 0;
  for (int i = 0; i < oct; ++i) {
    sum += amp * pilot::noise_fast(x, y, seed + i * 17);
    norm += amp;
    amp *= .5f;
    x *= 2;
    y *= 2;
  }
  return sum / norm;
}
struct Random {
  uint32_t a;
  double next() {
    a += 0x6d2b79f5u;
    uint32_t t = (a ^ (a >> 15)) * (a | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return double(t ^ (t >> 14)) / 4294967296.0;
  }
};
template <int W> struct Grid {
  iscreen_scene_cell_t cells[W * 36];
  void clear() {
    for (auto &c : cells)
      c = {0xe4e4e7, 0};
  }
  void set(double xx, double yy, uint32_t glyph, uint32_t rgb) {
    int x = int(floor(xx)), y = int(floor(yy));
    if (x >= 0 && x < W && y >= 0 && y < 36)
      cells[y * W + x] = {rgb, iscreen_scene_ink(glyph)};
  }
  // UTF-8 is decoded to the original BMP glyphs, including transparent spaces.
  void text(double x, double y, const char *str, uint32_t rgb,
            bool transparent = false) {
    int col = 0, row = 0;
    const unsigned char *s = reinterpret_cast<const unsigned char *>(str);
    while (*s) {
      uint32_t c = *s++;
      if (c >= 0xe0) {
        c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63);
        s += 2;
      } else if (c >= 0xc0) {
        c = ((c & 31) << 6) | (s[0] & 63);
        ++s;
      }
      if (c == '\n') {
        ++row;
        col = 0;
        continue;
      }
      if (!transparent || c != ' ')
        set(x + col, y + row, c, rgb);
      ++col;
    }
  }
  void line(int x, int y, int xx, int yy, uint32_t glyph, uint32_t rgb) {
    const int dx = abs(xx - x), dy = -abs(yy - y), sx = x < xx ? 1 : -1,
              sy = y < yy ? 1 : -1;
    int e = dx + dy;
    for (int n = 0; n < 4000; ++n) {
      set(x, y, glyph, rgb);
      if (x == xx && y == yy)
        break;
      int e2 = 2 * e;
      if (e2 >= dy) {
        e += dy;
        x += sx;
      }
      if (e2 <= dx) {
        e += dx;
        y += sy;
      }
    }
  }
  void finish(uint8_t *out) {
    static const iscreen_scene_tone_t tone = {W, 36, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, out);
  }
};
namespace fire {
#include "campfire-under-stars.inc"
struct State {
  Grid<100> g;
  double stars[140][4], sparks[36][4];
  int trees[100];
  float ground[1200], dark[2400];
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  Random r = {17};
  for (auto &a : s.stars) {
    a[0] = floor(r.next() * 100);
    a[1] = floor(r.next() * 24);
    a[2] = r.next();
    a[3] = r.next() * 6.28;
  }
  for (int x = 0; x < 100; ++x) {
    const double pine = fabs(fmod(x * .37, 1) - .5) * 2;
    s.trees[x] =
        23 - roundjs((1 - pine) * (3 + pilot::fbm(x * .1, 0, 2, 5) * 6));
  }
  for (auto &a : s.sparks) {
    a[0] = r.next() * 6.28;
    a[1] = 1 + r.next() * 2;
    a[2] = r.next() * 3;
    a[3] = r.next();
  }
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 100; ++x)
      s.dark[y * 100 + x] = fb(x * .15f, y * .4f, 3, 9);
  for (int y = 24; y < 36; ++y)
    for (int x = 0; x < 100; ++x)
      s.ground[(y - 24) * 100 + x] = fb(x * .2f, y * .6f, 2, 4);
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  auto &g = s.g;
  g.clear();
  const double t = us / 1000000.0,
               flick = .85 + .15 * sin(t * 13) * sin(t * 7.3);
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 100; ++x) {
      const float bd = (y - (x * .32f - 4)) / 6,
                  n = fb(float(x * .08 + t * .01), y * .2f, 4, 3),
                  dust = expf(-bd * bd) * (.4f + n);
      const bool dark = s.dark[y * 100 + x] > .62f && fabsf(bd) < .6f;
      if (dust > .4f && !dark)
        g.set(x, y,
              dust > 1     ? 0x2593
              : dust > .7f ? 0x2592
                           : 0x2591,
              colors[6 + int(clamp(floor((dust - .3f) * 5), 0, 5))]);
      else
        g.set(x, y, 0x2591,
              colors[n > .6f ? int(clamp(floor(y / 24.0 * 4 + n), 0, 5)) : 0]);
    }
  for (const auto &a : s.stars) {
    const double v = a[2] * .6 + (.5 + .5 * sin(t * 2.2 + a[3])) * .4;
    if (v > .35)
      g.set(a[0], a[1],
            v > .85  ? '*'
            : v > .6 ? 0x2022
                     : 0xb7,
            colors[12 +
                   (v > .85  ? 2
                    : v > .6 ? 1
                             : 0) +
                   (a[2] > .97 ? 1 : 0)]);
  }
  for (int x = 0; x < 100; ++x)
    for (int y = s.trees[x]; y < 25; ++y)
      g.set(x, y, 0x2588, colors[16 + (y > 22 ? 1 : 0)]);
  for (int y = 24; y < 36; ++y)
    for (int x = 0; x < 100; ++x) {
      const float dx = (x - 58) / 2.2f, dy = (y - 30) * 1.1f,
                  d = sqrtf(dx * dx + dy * dy);
      const double v =
          clamp(expf(-d / 14) * flick * 1.15 +
                (s.ground[(y - 24) * 100 + x] - .5) * .25 + (y - 24) * .01);
      g.set(x, y,
            v > .6   ? 0x2593
            : v > .3 ? 0x2592
                     : 0x2591,
            colors[31 + int(clamp(floor(v * 8), 0, 7))]);
    }
  for (int y = 19; y <= 32; ++y) {
    const double hw = (y - 19) * 1.5;
    for (int x = roundjs(24 - hw); x <= roundjs(24 + hw); ++x) {
      const double side = (x - 24) / fmax(1, hw),
                   v = clamp(.25 + side * .4 * flick + (y - 19) * .02);
      const bool door = abs(x - 24) < (y - 19) * .45 && y > 25;
      g.set(x, y,
            door         ? 0x2592
            : side > .9  ? '\\'
            : side < -.9 ? '/'
                         : 0x2588,
            colors[door ? 39 : 39 + int(clamp(floor(v * 5), 0, 4))]);
    }
  }
  g.set(24, 18, 0x2502, colors[40]);
  g.line(42, 33, 25, 19, 0xb7, colors[41]);
  g.text(52, 31, "▄██▀▀▄▄  ▄▄▀▀██▄", colors[29]);
  g.text(51, 32, "●▀▀●▀▀●▀▀●▀▀●▀▀●", colors[34]);
  for (int y = 16; y <= 31; ++y)
    for (int x = 49; x <= 67; ++x) {
      const float h = (31 - y) / 15.0f,
                  width = (1 - h) * 8 * (.7f + .3f * h) + .5f;
      const float n = pilot::noise_fast(x * .5f, float(y * .45 + t * 6), 3) *
                          .6f +
                      pilot::noise_fast(x * 1.1f, float(y * .9 + t * 9), 8) *
                          .4f,
                  e = 1 - fabsf(float(x - 58 - sin(t * 3 + y * .4) * h * 1.5)) /
                              width,
                  v = e * 1.2f - h * .6f + (n - .5f) * .9f;
      if (v > .05f)
        g.set(x, y,
              v > .7f   ? 0x2588
              : v > .4f ? 0x2593
              : v > .2f ? 0x2592
                        : 0x2591,
              colors[18 + int(clamp(floor(v * 10 * flick), 0, 9))]);
    }
  for (const auto &a : s.sparks) {
    const double life = fmod(t * .35 * a[1] + a[2], 1),
                 x = 58 + sin(a[0] + t * 1.5) * (1 + life * 6) +
                     (a[3] - .5) * life * 14,
                 y = 24 - life * 24;
    if (sin(t * 20 + a[0] * 7) > -.3)
      g.set(x, y,
            life < .3   ? '*'
            : life < .7 ? 0x2022
                        : 0xb7,
            colors[18 + int(clamp(9 - floor(life * 8), 3, 9))]);
  }
  g.finish(out);
  return true;
}
} // namespace fire
namespace savanna {
#include "savanna-sunset.inc"
const char *const giraffe[] = {
    "          ▄█▄\n          ██▀\n         ██\n        ██\n  ▄▄▄▄▄██\n "
    "████████\n ▐█▀▀▀▀█▌\n █ ▌   █▐\n ▌ ▐   ▌ ▌",
    "          ▄█▄\n          ██▀\n         ██\n        ██\n  ▄▄▄▄▄██\n "
    "████████\n ▐█▀▀▀▀█▌\n ▐▌ █ ▐▌█\n  ▌ ▌ ▌ ▌"};
const char *const elephant[] = {
    "  ▄▄████▄▄\n ██████████▄\n▐██████████▀█\n▐█████████ ▐▌\n █▌█▌  █▌█ ▐\n ▌ "
    "▐   ▌ ▐",
    "  ▄▄████▄▄\n ██████████▄\n▐██████████▀█\n▐█████████ ▐▌\n ▐█ █▌ ▐█ █▐\n  ▌ "
    "▐   ▌ ▐"};
struct State {
  Grid<104> g;
  int ground[104];
  double birds[7][3];
  float grass[104];
  iscreen_scene_cell_t terrain[104 * 36], trees[104 * 36];
  double sky_base[104 * 27];
  uint16_t sky_index[104 * 27];
  uint16_t sky_count, haze_count, haze[61 * 10];
};
inline void cell(Grid<104> &g, int i, uint32_t ch, uint32_t rgb) {
  g.cells[i] = {rgb, iscreen_scene_ink(ch)};
}

void tree(State &s, int tx, double scale) {
  auto &g = s.g;
  const int by = s.ground[tx], th = roundjs(9 * scale), top = by - th,
            bw = roundjs(6 * scale), cw = roundjs(14 * scale), cy = top - 1;
  for (int y = top; y < by; ++y)
    g.set(tx, y, 0x2588, colors[21]);
  g.line(tx, top + 3, tx - bw, top, 0x2580, colors[21]);
  g.line(tx, top + 2, tx + bw, top - 1, 0x2580, colors[21]);
  g.line(tx, top + 1, tx + 2, top - 1, 0x2588, colors[21]);
  for (int y = cy - int(fmax(1, roundjs(2 * scale))); y <= cy; ++y)
    for (int x = tx - cw; x <= tx + cw; ++x) {
      const double e = abs(x - tx) / double(cw) + (cy - y) * .35 / scale,
                   n = pilot::fbm(x * .4, y * .8, 2, tx);
      if (e < .85 + n * .35)
        g.set(x, y, e > .9 ? 0x2584 : 0x2588, colors[21]);
    }
}
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  Random r = {8};
  for (int x = 0; x < 104; ++x) {
    s.ground[x] = 26 + roundjs(pilot::fbm(x * .05, 1, 2, 3) * 2 - 1);
    s.grass[x] = float(pilot::fbm(x * .6, 3, 2, 4));
  }
  for (int i = 0; i < 7; ++i) {
    s.birds[i][0] = i * 3 - i % 2 * 1.5;
    s.birds[i][1] = abs(i - 3);
    s.birds[i][2] = r.next() * 6;
  }
  for (auto &c : s.g.cells)
    c = {ISCREEN_SCENE_EMPTY, 0};
  for (int x = 0; x < 104; ++x)
    for (int y = s.ground[x]; y < 36; ++y) {
      const double d = (y - s.ground[x]) / double(36 - s.ground[x]),
                   n = pilot::fbm(x * .1, y * .4, 2, 6),
                   glow = exp(-pow((x - 54) / 40.0, 2)) * (1 - d),
                   v = clamp(glow * .8 + (n - .5) * .4 +
                             (sin(x * .3 + y * 2.1) > .7 ? .15 : 0));
      s.g.set(x, y,
              v > .5    ? 0x2593
              : v > .25 ? 0x2592
                        : 0x2588,
              colors[21 + int(clamp(floor(v * 4), 0, 3))]);
    }
  memcpy(s.terrain, s.g.cells, sizeof s.terrain);
  for (auto &c : s.g.cells)
    c = {ISCREEN_SCENE_EMPTY, 0};
  tree(s, 18, 1);
  tree(s, 80, 1.3);
  tree(s, 94, .7);
  tree(s, 40, .6);
  memcpy(s.trees, s.g.cells, sizeof s.trees);
  // Store the complete static background and only evaluate visible animation.
  s.sky_count = s.haze_count = 0;
  for (int y = 0; y <= 26; ++y)
    for (int x = 0; x < 104; ++x) {
      const int i = y * 104 + x;
      if (s.terrain[i].rgb != ISCREEN_SCENE_EMPTY ||
          s.trees[i].rgb != ISCREEN_SCENE_EMPTY) continue;
      const double d = hypot((x - 54) / 30.0, (y - 22) / 15.0);
      if (y >= 7 && x >= 24 && x <= 84 && d <= 1) {
        const double v = clamp(1 - d * .8 + (y - 22) * .01);
        s.terrain[i] = {colors[16 + int(clamp(floor(v * 5), 0, 4))],
                       iscreen_scene_ink(d > .94 ? 0x2593 : 0x2588)};
        if (y > 16) s.haze[s.haze_count++] = uint16_t(i);
      } else {
        const float dx = (x - 54) / 2.0f, dy = y - 22,
                    glow = expf(-sqrtf(dx * dx + dy * dy) / 16);
        s.sky_base[s.sky_count] = .1 + y / 26.0 * .55 + glow * .45;
        s.sky_index[s.sky_count++] = uint16_t(i);
      }
    }
  for (auto &c : s.terrain)
    if (c.rgb == ISCREEN_SCENE_EMPTY) c = {0xe4e4e7, 0};
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  State &s = *static_cast<State *>(p);
  auto &g = s.g;
  memcpy(g.cells, s.terrain, sizeof s.terrain);
  const double t = us / 1000000.0;
  for (unsigned k = 0; k < s.sky_count; ++k) {
    const int i = s.sky_index[k], x = i % 104, y = i / 104;
    const float c = fb(float(x * .02 + t * .03), y * .35f, 3, 2);
    const double v = clamp(s.sky_base[k] + (c - .5) * .25);
    cell(g, i, c > .6f ? 0x2593 : v > .7 ? 0x2588 : 0x2592,
         colors[int(clamp(floor(v * 16), 0, 15))]);
  }
  for (unsigned k = 0; k < s.haze_count; ++k) {
    const int i = s.haze[k], x = i % 104, y = i / 104;
    const double band = sin(y * 1.3 - t * .6 +
                           fb(float(x * .05 + t * .1), y * .2f, 2, 9) * 2);
    if (band > .82) cell(g, i, 0x2592, colors[12]);
  }
  const double bx = fmod(t * 3, 134) - 15, by = 7 + sin(t * .3) * 2;
  for (const auto &a : s.birds)
    g.set(bx + a[0], by + a[1], sin(t * 6 + a[2]) > 0 ? 'v' : '-', colors[25]);
  for (int x = 0; x < 104; ++x) {
    const bool sway = sin(t * 2 + x * .3) > .5;
    if (s.grass[x] > .45f)
      g.set(x, s.ground[x] - 1, sway ? '/' : '|', colors[21]);
    if (s.grass[x] > .62f)
      g.set(x + (sway ? 1 : 0), s.ground[x] - 2, '\'', colors[21]);
  }
  for (int i = 0; i < 104 * 36; ++i)
    if (s.trees[i].rgb != ISCREEN_SCENE_EMPTY)
      g.cells[i] = s.trees[i];
  const int step = int(floor(t * 3)) % 2, gx = roundjs(fmod(t * 2.2, 144) - 20),
            ex = roundjs(fmod(t * 1.6 + 60, 144) - 20);
  g.text(gx, 17, giraffe[step], colors[21], true);
  g.text(gx - 14, 18, giraffe[1 - step], colors[21], true);
  g.text(ex, 21, elephant[step], colors[21], true);
  g.text(ex - 15, 21, elephant[1 - step], colors[21], true);
  g.finish(out);
  return true;
}
} // namespace savanna
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_campfire_under_stars = {
    "campfire-under-stars", sizeof(fire::State), fire::reset, fire::render};
extern "C" const iscreen_scene_program_t iscreen_scene_savanna_sunset = {
    "savanna-sunset", sizeof(savanna::State), savanna::reset, savanna::render};
