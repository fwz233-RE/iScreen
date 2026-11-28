/* Native ports of Studio camel-caravan-dusk, desert-camp-milky-way and
 * elephants-at-waterhole. Immutable paintings only are baked; motion is native.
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
namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
struct Paint : Painting {
  uint8_t layer[N];
};
struct State {
  Paint f;
};
void ellipse(Paint &f, double cx, double cy, double rx, double ry, uint32_t c) {
  for (int y = int(fmax(0, floor(cy - ry - 1))); y < fmin(H, ceil(cy + ry + 1));
       ++y)
    for (int x = int(fmax(0, floor(cx - rx - 1)));
         x < fmin(W, ceil(cx + rx + 1)); ++x) {
      const float dx = float((x + .5 - cx) / rx),
                  dy = float((y + .5 - cy) / ry);
      if (dx * dx + dy * dy <= 1)
        f.put(x, y, color(c));
    }
}
void thickline(Paint &f, double x, double y, double xx, double yy, uint32_t c,
               int w = 1) {
  const int n = int(fmax(1, ceil(hypot(xx - x, yy - y) * 2)));
  const double r = (w - 1) / 2.0;
  for (int i = 0; i <= n; ++i)
    for (int dy = -int(floor(r)); dy <= ceil(r); ++dy)
      for (int dx = -int(floor(r)); dx <= ceil(r); ++dx)
        f.put(lerp(x, xx, double(i) / n) + dx, lerp(y, yy, double(i) / n) + dy,
              color(c));
}
void glow(Paint &f, double cx, double cy, double r, double spread, uint32_t c,
          double a, const uint8_t *mask = nullptr, int only = 255) {
  const double R = r + spread;
  for (int y = int(floor(cy - R)); y <= cy + R; ++y)
    for (int x = int(floor(cx - R)); x <= cx + R; ++x) {
      const float dx = float(x + .5 - cx), dy = float(y + .5 - cy),
                  d = sqrtf(dx * dx + dy * dy);
      if (d <= r)
        f.add(x, y, color(c), 1, mask, only, true);
      else if (d < R)
        f.add(x, y, color(c),
              float(a) * powf(1 - (d - float(r)) / float(spread), 1.6f), mask,
              only, true);
    }
}
namespace camp {
#include "desert-camp-milky-way.inc"
void reset(void *p) {
  Paint &f = static_cast<State *>(p)->f;
  f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, f.layer);
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  Paint &f = static_cast<State *>(p)->f;
  if (!f.valid_background)
    return false;
  const double t = us / 1000000.0;
  f.begin();
  const double k = fmod(t, 13) / 1.1;
  if (k <= 1)
    for (int i = 0; i < 12; ++i)
      f.add(W * .75 - k * 60 + i * 1.6, 10 + k * 18 - i * .5, color(0xffffff),
            (1 - i / 12.0) * (1 - k * .6), f.layer, 1, true);
  glow(f, 96, 89, 2, 12, 0xffa04a, .35, f.layer, 2);
  for (int k = 0; k < 7; ++k) {
    const double h = 3 + fabs(sin(t * 9 + k * 1.7)) * 4;
    for (int j = 0; j < h; ++j)
      f.put(93 + k + roundjs(sin(t * 7 + j + k) * .6), 90 - j,
            color(j < h * .4    ? 0xfff4c8
                  : j < h * .75 ? 0xffd27a
                                : 0xf86a3a));
  }
  f.rect(92, 90, 100, 91, color(0x2a2638));
  for (int k = 0; k < 6; ++k) {
    const double s = fmod(t * .7 + k / 6.0, 1);
    f.add(96 + sin(k * 3 + t) * 3 + s * 4, 84 - s * 26, color(0xffd27a), 1 - s);
  }
  for (int i = 0; i < 6; ++i) {
    const double p = fmod(fmod(t * .35 + i / 6.0 + 2 * .13, 1) + 1, 1),
                 px = 97 + p * 12 + sin(p * 9 + i + 2) * 1.2, py = 82 - p * 36,
                 r = 2 * (.6 + p * 1.6);
    for (int y = int(floor(py - r)); y <= py + r; ++y)
      for (int x = int(floor(px - r)); x <= px + r; ++x) {
        const float dx = float(x - px), dy = float(y - py),
                    d = sqrtf(dx * dx + dy * dy) / float(r);
        if (d < 1)
          f.add(x, y, color(0xc8c0d0), (1 - d) * .3 * (1 - p));
      }
  }
  const double q = fmod(t, 24) / 24, u = q < .5 ? q * 2 : 2 - q * 2,
               x = lerp(64, 132, u), y = 92 - sin(u * PI) * 2;
  f.put(x, y - 3, color(0xc8c0d0));
  f.put(x, y - 2, color(0xe8c8a0));
  f.put(x, y - 1, color(0xe8c8a0));
  const int step = int(floor(t * 3)) % 2;
  f.put(x - step, y, color(0x2a2638));
  f.put(x + 1 - step, y, color(0x2a2638));
  glow(f, x + 2, y - 2, 0, 4, 0xffd27a, .5);
  f.put(x + 2, y - 2, color(0xfff4c8));
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb,
           false, out);
  return true;
}
} // namespace camp
namespace elephants {
#include "elephants-at-waterhole.inc"
void reset(void *p) {
  Paint &f = static_cast<State *>(p)->f;
  f.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
  f.reset_layer(base_layer_deflate, sizeof base_layer_deflate, f.layer);
}
void animal(Paint &f, double x, double y, double s, int step, double swing,
            bool spray, double t) {
  const uint32_t c = 0xa8a09c, d = 0x7a706c;
  ellipse(f, x, y - 9 * s, 9 * s, 6 * s, c);
  ellipse(f, x - 2 * s, y - 12 * s, 6 * s, 3 * s, 0xb8b0aa);
  ellipse(f, x + 9 * s, y - 11 * s, 4 * s, 4.5 * s, c);
  ellipse(f, x + 7 * s, y - 10 * s, 3 * s, 4.5 * s, d);
  const double tx = x + 12 * s + swing * s, ty = y - 2 * s;
  thickline(f, x + 12 * s, y - 9 * s, tx, ty, c, int(fmax(1, roundjs(2 * s))));
  f.put(x + 10 * s, y - 12 * s, color(0x2a2420));
  const int lx[] = {-6, -3, 3, 6}, ph[] = {0, 1, 1, 0};
  for (int i = 0; i < 4; ++i)
    f.rect(x + lx[i] * s - s, y - 5 * s, x + lx[i] * s + s,
           y - ((step + ph[i]) % 2 ? 1 : 0), color(lx[i] % 2 ? d : c));
  thickline(f, x - 9 * s, y - 9 * s, x - 11 * s, y - 4 * s, d);
  if (spray)
    for (int k = 0; k < 18; ++k) {
      const double a = -1.2 - k / 18.0 * 1.8, r = fmod(t * 6 + k * 1.7, 14);
      f.add(tx + cos(a) * r, ty - 2 + sin(a) * r * 1.2 + r * r * .03,
            color(0xeef6ff), .8 * (1 - r / 14));
    }
}
void puff(Paint &f, double t, double u, double v, double size, double speed) {
  const double span = W + size * 8,
               cx = fmod(fmod(u * W + t * speed, span) + span, span) - size * 4,
               cy = v * H;
  for (int k = 0; k < 5; ++k) {
    const double bx = cx + (k - 2) * size * .9,
                 by = cy - ((k == 1 || k == 2) ? size * .45 : 0),
                 r = size * ((k == 0 || k == 4) ? .7 : 1);
    for (int y = int(floor(by - r)); y <= by + r * .6; ++y)
      for (int x = int(floor(bx - r * 1.4)); x <= bx + r * 1.4; ++x) {
        const float dx = float((x - bx) / 1.4), dy = float(y - by),
                    d = sqrtf(dx * dx + dy * dy) / float(r);
        if (d < 1)
          f.add(x, y, color(y > by + r * .15 ? 0xe8d8d0 : 0xffffff),
                fminf(1, (1 - d) * 3) * .95f, f.layer, 1, true);
      }
  }
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  Paint &f = static_cast<State *>(p)->f;
  if (!f.valid_background)
    return false;
  f.begin();
  const double t = us / 1000000.0;
  puff(f, t, .3, .12, 5, .5);
  puff(f, t, .8, .2, 4, .4);
  const double sizes[] = {.8, .75, .45, .8};
  const int ys[] = {76, 75, 77, 76};
  for (int i = 0; i < 4; ++i)
    animal(f, roundjs(fmod(t * 4 + i * 26 + 40, W + 80) - 40), ys[i], sizes[i],
           int(floor(t * 2 + i)), sin(t * 1.6 + i) * 2, false, t);
  const double sp = fmod(t, 8) / 8;
  animal(f, 60, 92, 1.2, 0, sp < .5 ? 1 : 3, sp > .55 && sp < .95, t);
  animal(f, 136, 96, 1.1, 0, sin(t * .8) * 2 + 2, false, t);
  for (int k = 0; k < 20; ++k) {
    const double r = fmod(t * 4, 12) + 2, a = k / 20.0 * PI * 2;
    f.add(152 + cos(a) * r * 1.8, 92 + sin(a) * r * .4, color(0xffffff),
          .5 * (1 - r / 14), f.layer, 5, true);
  }
  const double bt = fmod(fmod(t / 17, 1) + 1, 1), fx = lerp(W + 12, -30, bt),
               fy = 22 + sin(bt * 6) * 4;
  for (int i = 0; i < 6; ++i) {
    const int x = roundjs(fx + i % 4 * 5 + (i > 3 ? 2 : 0)),
              y = roundjs(fy + i / 2 * 2 + i % 2 + sin(t * 2 + i * .7)),
              wing = y - (sin(t * 9 + i * .7) > 0);
    f.add(x, y, color(0x2a2420), 1, f.layer, 1, true);
    f.add(x - 1, wing, color(0x2a2420), 1, f.layer, 1, true);
    f.add(x + 1, wing, color(0x2a2420), 1, f.layer, 1, true);
  }
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb,
           false, out);
  return true;
}
} // namespace elephants
namespace caravan {
#include "camel-caravan-dusk.inc"
const char *const camel[] = {".###",
                             "#####",
                             "######",
                             "##..##..........###",
                             "....##........#######",
                             ".....##......#########",
                             "......##...############",
                             ".......###############.##",
                             "........###############..#",
                             "........###############",
                             ".........#############",
                             "..........###########"};
double crest(double x) {
  return 77 - 4 * sin(x / 38 + .4) - 1.5 * sin(x / 15 + 1);
}
double pos(double t, int i) {
  return fmod(fmod(-t * 2.6 + i * 252.0 / 6, 252) + 252, 252) - 30;
}
void add(Paint &f, double x, double y, double a = 1) {
  f.add(x, y, color(0x140c1c), a, f.layer, 2);
}
void reset(void *p) {
  Paint &f = static_cast<State *>(p)->f;
  f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, f.layer);
}
bool render(void *p, uint32_t us, uint8_t *out) {
  if (!p || !out)
    return false;
  Paint &f = static_cast<State *>(p)->f;
  if (!f.valid_background)
    return false;
  f.begin();
  const double t = us / 1000000.0;
  for (int y = 50; y <= 72; ++y) {
    const int dy = y - 61;
    for (int x = 113; x <= 135; ++x) {
      const int dx = x - 124, distance_squared = dx * dx + dy * dy;
      if (distance_squared < 11 * 11 && f.layer[y * W + x] == 0) {
        const Color sun = color(distance_squared < 9 * 9 ? 0xfff6d8 : 0xffe6a8);
        f.add_cell(y * W + x, sun, 1.0f);
      }
    }
  }
  const double streaks[][4] = {{.2, .3, 16, .5},
                               {.7, .22, 26, .35},
                               {.45, .18, 40, .6},
                               {.9, .25, 48, .45}};
  for (const auto &s : streaks) {
    const double L = s[1] * W,
                 cx = fmod(fmod(s[0] * W - t * s[3] * 1.6, W + L) + W + L,
                           W + L) -
                      L / 2;
    for (int x = int(fmax(0, floor(cx - L / 2))); x < fmin(W, cx + L / 2);
         ++x) {
      const double along = 1 - fabs((x - cx) / (L / 2)),
                   wob = sin(x * .09 + s[2]) * 1.2;
      f.add(x, roundjs(s[2] + wob), color(s[2] > 36 ? 0xffc8a0 : 0xd88890),
            clamp(along * 2) * .7, f.layer, 0);
      if (along > .4)
        f.add(x, roundjs(s[2] + wob + 1), color(0xd88890), (along - .4) * .8,
              f.layer, 0);
    }
  }
  for (int i = 0; i < 6; ++i)
    for (int j = 0; j < 14; ++j) {
      const double a = fmod(t * .45 + j / 14.0 + i * .13, 1),
                   x0 = pos(t - a * 2.2, i);
      if (x0 < -50 || x0 > W + 10)
        continue;
      const double px = x0 + 12 + j % 2 * 9 + a * 22,
                   py = crest(px) + 4 - a * 3 + j % 3 - 1, rx = 2 + a * 4,
                   ry = 1 + a * 1.5;
      for (int y = int(floor(py - ry)); y <= py + ry; ++y)
        for (int x = int(floor(px - rx)); x <= px + rx; ++x) {
          const float dx = float((x - px) / rx), dy = float((y - py) / ry),
                      d = sqrtf(dx * dx + dy * dy);
          if (d < 1)
            f.add(x, y, color(0xffc8a0), (1 - a) * .7 * (1 - d * d), f.layer,
                  2);
        }
    }
  for (int i = 0; i < 6; ++i) {
    double x0 = pos(t, i);
    if (x0 < -30 || x0 > W + 12)
      continue;
    x0 = roundjs(x0);
    const double ph = t * 3.1 + i * 1.7,
                 top = roundjs(crest(x0 + 15)) - 20 -
                       roundjs(fmax(0, sin(ph * 2)) * .8);
    for (int r = 0; r < 12; ++r)
      for (int c = 0; camel[r][c]; ++c)
        if (camel[r][c] == '#')
          add(f, x0 + c, top + r);
    const double legs[][2] = {{10, 0}, {12, PI}, {19, PI * .5}, {21, PI * 1.5}};
    for (const auto &l : legs) {
      const double sw = sin(ph + l[1]) * 3,
                   lift = fmax(0, cos(ph + l[1])) * 1.5, hx = x0 + l[0],
                   hy = top + 11, fx = hx + sw, fy = roundjs(crest(fx)) - lift,
                   kx = hx + sw * .4 + .6, ky = (hy + fy) / 2;
      for (double s = 0; s <= 1; s += .15) {
        add(f, lerp(hx, kx, s), lerp(hy, ky, s));
        add(f, lerp(hx, kx, s) + 1, lerp(hy, ky, s));
        add(f, lerp(kx, fx, s), lerp(ky, fy, s));
      }
    }
    if (i == 0 || i == 3) {
      const double wx = roundjs(pos(t, i) - 10),
                   wt = roundjs(crest(wx + 1)) - 14;
      add(f, wx, wt);
      add(f, wx + 1, wt);
      add(f, wx, wt + 1);
      add(f, wx + 1, wt + 1);
      add(f, wx - 1, wt + 1);
      add(f, wx + 2, wt);
      for (int y = int(wt + 2); y < wt + 9; ++y) {
        add(f, wx, y);
        add(f, wx + 1, y);
        add(f, wx + 2, y, y > wt + 3 ? 1 : 0);
      }
      const double sw = sin(t * 4.4 + i) * 2;
      for (int j = 0; j < 6; ++j) {
        add(f, wx + sw * j / 6, wt + 9 + j);
        add(f, wx + 1 - sw * j / 6, wt + 9 + j);
      }
      for (double k = 0; k <= 1; k += .08)
        add(f, lerp(wx + 2, x0 + 1, k),
            lerp(wt + 4, top + 2, k) + sin(k * PI) * 2, .8);
    }
  }
  f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true,
           out);
  return true;
}
} // namespace caravan
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_camel_caravan_dusk = {
    "camel-caravan-dusk", sizeof(State), caravan::reset, caravan::render};
extern "C" const iscreen_scene_program_t iscreen_scene_desert_camp_milky_way = {
    "desert-camp-milky-way", sizeof(State), camp::reset, camp::render};
extern "C" const iscreen_scene_program_t iscreen_scene_elephants_at_waterhole =
    {"elephants-at-waterhole", sizeof(State), elephants::reset,
     elephants::render};
