/* Procedural native heart ports. Static voxel boundary descriptors preserve
 * source insertion order; no animation frames are stored. Original catalogue
 * durations are 2000 ms each at 30 Hz (voxel beat 1.6 s; smooth heart beat 1.3
 * s). Six voxel normal/parity lighting pairs are evaluated once per frame.
 * Voxel projection caches the shared lattice in double precision. A guarded
 * float raster pass rejects clear misses; double coverage/depth comparisons
 * preserve shared-face winners. The smooth heart's bounded 40-step/6-refinement
 * field uses M33 float arithmetic. State is caller-owned, with no heap
 * allocation here.
 * @copyright 2026 ASCII Magic.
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

#include "iscreen_scene.h"
#include <algorithm>
#include <cmath>
// voxel-heart.js SHA-256:
// 264ffb9f479444c7d202fabff421fe5feafd1c8d36332f2751fb7eadfadea06a heart-3d.js
// SHA-256: a0a9a7a543cba1bfe15c2a8bf4cb8e75a04e5c4caf62b86ff5702f017aef5361
namespace {
struct V {
  float x, y, z;
};
struct State {
  iscreen_scene_cell_t cells[64 * 32];
  float depth[64 * 32];
};
constexpr uint32_t voxel_palette[] = {
    0x1a0206, 0x30040c, 0x460611, 0x640919, 0x840e21, 0xa5152b,
    0xc71e36, 0xe12f47, 0xf3495c, 0xff6776, 0xff8f9a, 0xffb4bc,
    0xffced3, 0xffe8ea, 0x3a0a14, 0x0e0a0e, 0x170e14};
constexpr uint32_t heart_palette[] = {0x1f0306, 0x36060b, 0x4e0811, 0x680c17,
                                      0x850f20, 0xa21328, 0xbc1d34, 0xd42740,
                                      0xea3750, 0xf35a6f, 0xfb7c8e, 0xffa2ae,
                                      0xffc9d0, 0xfff0f2, 0x3a0d18, 0x5a1626};
struct Face {
  int8_t i, j, k;
  uint8_t dir;
};
constexpr Face faces[] = {
    {-5, -1, 1, 1},  {-5, -1, 1, 3},  {-5, -1, 1, 5},  {-5, -1, 2, 1},
    {-5, -1, 2, 3},  {-5, -1, 3, 1},  {-5, -1, 3, 3},  {-5, -1, 3, 4},
    {-5, 0, 0, 1},   {-5, 0, 0, 2},   {-5, 0, 0, 3},   {-5, 0, 0, 5},
    {-5, 0, 1, 1},   {-5, 0, 2, 1},   {-5, 0, 3, 1},   {-5, 0, 4, 1},
    {-5, 0, 4, 2},   {-5, 0, 4, 3},   {-5, 0, 4, 4},   {-5, 1, 1, 1},
    {-5, 1, 1, 2},   {-5, 1, 1, 5},   {-5, 1, 2, 1},   {-5, 1, 2, 2},
    {-5, 1, 3, 1},   {-5, 1, 3, 2},   {-5, 1, 3, 4},   {-4, -2, 0, 1},
    {-4, -2, 0, 3},  {-4, -2, 0, 5},  {-4, -2, 1, 1},  {-4, -2, 1, 3},
    {-4, -2, 2, 1},  {-4, -2, 2, 3},  {-4, -2, 3, 1},  {-4, -2, 3, 3},
    {-4, -2, 3, 4},  {-4, -1, -1, 1}, {-4, -1, -1, 3}, {-4, -1, -1, 5},
    {-4, -1, 0, 1},  {-4, -1, 4, 1},  {-4, -1, 4, 3},  {-4, -1, 4, 4},
    {-4, 0, -1, 1},  {-4, 0, -1, 5},  {-4, 0, 5, 1},   {-4, 0, 5, 2},
    {-4, 0, 5, 3},   {-4, 0, 5, 4},   {-4, 1, -1, 1},  {-4, 1, -1, 2},
    {-4, 1, -1, 5},  {-4, 1, 0, 1},   {-4, 1, 4, 1},   {-4, 1, 4, 2},
    {-4, 1, 4, 4},   {-4, 2, 0, 1},   {-4, 2, 0, 2},   {-4, 2, 0, 5},
    {-4, 2, 1, 1},   {-4, 2, 1, 2},   {-4, 2, 2, 1},   {-4, 2, 2, 2},
    {-4, 2, 3, 1},   {-4, 2, 3, 2},   {-4, 2, 3, 4},   {-3, -2, -1, 1},
    {-3, -2, -1, 3}, {-3, -2, -1, 5}, {-3, -2, 0, 3},  {-3, -2, 1, 3},
    {-3, -2, 2, 3},  {-3, -2, 3, 3},  {-3, -2, 4, 1},  {-3, -2, 4, 3},
    {-3, -2, 4, 4},  {-3, -1, -2, 1}, {-3, -1, -2, 3}, {-3, -1, -2, 5},
    {-3, -1, 5, 1},  {-3, -1, 5, 3},  {-3, -1, 5, 4},  {-3, 0, -2, 1},
    {-3, 0, -2, 5},  {-3, 0, 5, 4},   {-3, 1, -2, 1},  {-3, 1, -2, 2},
    {-3, 1, -2, 5},  {-3, 1, 5, 1},   {-3, 1, 5, 2},   {-3, 1, 5, 4},
    {-3, 2, -1, 1},  {-3, 2, -1, 2},  {-3, 2, -1, 5},  {-3, 2, 0, 2},
    {-3, 2, 1, 2},   {-3, 2, 2, 2},   {-3, 2, 3, 2},   {-3, 2, 4, 1},
    {-3, 2, 4, 2},   {-3, 2, 4, 4},   {-2, -3, 0, 1},  {-2, -3, 0, 3},
    {-2, -3, 0, 5},  {-2, -3, 1, 1},  {-2, -3, 1, 3},  {-2, -3, 2, 1},
    {-2, -3, 2, 3},  {-2, -3, 2, 4},  {-2, -2, -2, 1}, {-2, -2, -2, 3},
    {-2, -2, -2, 5}, {-2, -2, -1, 3}, {-2, -2, 3, 3},  {-2, -2, 4, 3},
    {-2, -2, 4, 4},  {-2, -1, -3, 1}, {-2, -1, -3, 3}, {-2, -1, -3, 5},
    {-2, -1, 5, 0},  {-2, -1, 5, 3},  {-2, -1, 5, 4},  {-2, 0, -3, 1},
    {-2, 0, -3, 5},  {-2, 0, 5, 4},   {-2, 1, -3, 1},  {-2, 1, -3, 2},
    {-2, 1, -3, 5},  {-2, 1, 5, 0},   {-2, 1, 5, 2},   {-2, 1, 5, 4},
    {-2, 2, -2, 1},  {-2, 2, -2, 2},  {-2, 2, -2, 5},  {-2, 2, -1, 2},
    {-2, 2, 3, 2},   {-2, 2, 4, 2},   {-2, 2, 4, 4},   {-2, 3, 0, 1},
    {-2, 3, 0, 2},   {-2, 3, 0, 5},   {-2, 3, 1, 1},   {-2, 3, 1, 2},
    {-2, 3, 2, 1},   {-2, 3, 2, 2},   {-2, 3, 2, 4},   {-1, -3, -1, 1},
    {-1, -3, -1, 3}, {-1, -3, -1, 5}, {-1, -3, 0, 3},  {-1, -3, 1, 3},
    {-1, -3, 2, 3},  {-1, -3, 2, 4},  {-1, -2, -3, 1}, {-1, -2, -3, 3},
    {-1, -2, -3, 5}, {-1, -2, -2, 3}, {-1, -2, 3, 3},  {-1, -2, 4, 3},
    {-1, -2, 4, 4},  {-1, -1, -4, 1}, {-1, -1, -4, 3}, {-1, -1, -4, 5},
    {-1, -1, 4, 4},  {-1, 0, -4, 1},  {-1, 0, -4, 5},  {-1, 0, 5, 0},
    {-1, 0, 5, 2},   {-1, 0, 5, 3},   {-1, 0, 5, 4},   {-1, 1, -4, 1},
    {-1, 1, -4, 2},  {-1, 1, -4, 5},  {-1, 1, 4, 4},   {-1, 2, -3, 1},
    {-1, 2, -3, 2},  {-1, 2, -3, 5},  {-1, 2, -2, 2},  {-1, 2, 3, 2},
    {-1, 2, 4, 2},   {-1, 2, 4, 4},   {-1, 3, -1, 1},  {-1, 3, -1, 2},
    {-1, 3, -1, 5},  {-1, 3, 0, 2},   {-1, 3, 1, 2},   {-1, 3, 2, 2},
    {-1, 3, 2, 4},   {0, -3, -1, 3},  {0, -3, -1, 5},  {0, -3, 0, 3},
    {0, -3, 1, 3},   {0, -3, 2, 3},   {0, -3, 2, 4},   {0, -2, -3, 3},
    {0, -2, -3, 5},  {0, -2, -2, 3},  {0, -2, 3, 3},   {0, -2, 4, 3},
    {0, -2, 4, 4},   {0, -1, -4, 3},  {0, -1, -4, 5},  {0, -1, 4, 4},
    {0, 0, -5, 0},   {0, 0, -5, 1},   {0, 0, -5, 2},   {0, 0, -5, 3},
    {0, 0, -5, 5},   {0, 0, 4, 4},    {0, 1, -4, 2},   {0, 1, -4, 5},
    {0, 1, 4, 4},    {0, 2, -3, 2},   {0, 2, -3, 5},   {0, 2, -2, 2},
    {0, 2, 3, 2},    {0, 2, 4, 2},    {0, 2, 4, 4},    {0, 3, -1, 2},
    {0, 3, -1, 5},   {0, 3, 0, 2},    {0, 3, 1, 2},    {0, 3, 2, 2},
    {0, 3, 2, 4},    {1, -3, -1, 0},  {1, -3, -1, 3},  {1, -3, -1, 5},
    {1, -3, 0, 3},   {1, -3, 1, 3},   {1, -3, 2, 3},   {1, -3, 2, 4},
    {1, -2, -3, 0},  {1, -2, -3, 3},  {1, -2, -3, 5},  {1, -2, -2, 3},
    {1, -2, 3, 3},   {1, -2, 4, 3},   {1, -2, 4, 4},   {1, -1, -4, 0},
    {1, -1, -4, 3},  {1, -1, -4, 5},  {1, -1, 4, 4},   {1, 0, -4, 0},
    {1, 0, -4, 5},   {1, 0, 5, 1},    {1, 0, 5, 2},    {1, 0, 5, 3},
    {1, 0, 5, 4},    {1, 1, -4, 0},   {1, 1, -4, 2},   {1, 1, -4, 5},
    {1, 1, 4, 4},    {1, 2, -3, 0},   {1, 2, -3, 2},   {1, 2, -3, 5},
    {1, 2, -2, 2},   {1, 2, 3, 2},    {1, 2, 4, 2},    {1, 2, 4, 4},
    {1, 3, -1, 0},   {1, 3, -1, 2},   {1, 3, -1, 5},   {1, 3, 0, 2},
    {1, 3, 1, 2},    {1, 3, 2, 2},    {1, 3, 2, 4},    {2, -3, 0, 0},
    {2, -3, 0, 3},   {2, -3, 0, 5},   {2, -3, 1, 0},   {2, -3, 1, 3},
    {2, -3, 2, 0},   {2, -3, 2, 3},   {2, -3, 2, 4},   {2, -2, -2, 0},
    {2, -2, -2, 3},  {2, -2, -2, 5},  {2, -2, -1, 3},  {2, -2, 3, 3},
    {2, -2, 4, 3},   {2, -2, 4, 4},   {2, -1, -3, 0},  {2, -1, -3, 3},
    {2, -1, -3, 5},  {2, -1, 5, 1},   {2, -1, 5, 3},   {2, -1, 5, 4},
    {2, 0, -3, 0},   {2, 0, -3, 5},   {2, 0, 5, 4},    {2, 1, -3, 0},
    {2, 1, -3, 2},   {2, 1, -3, 5},   {2, 1, 5, 1},    {2, 1, 5, 2},
    {2, 1, 5, 4},    {2, 2, -2, 0},   {2, 2, -2, 2},   {2, 2, -2, 5},
    {2, 2, -1, 2},   {2, 2, 3, 2},    {2, 2, 4, 2},    {2, 2, 4, 4},
    {2, 3, 0, 0},    {2, 3, 0, 2},    {2, 3, 0, 5},    {2, 3, 1, 0},
    {2, 3, 1, 2},    {2, 3, 2, 0},    {2, 3, 2, 2},    {2, 3, 2, 4},
    {3, -2, -1, 0},  {3, -2, -1, 3},  {3, -2, -1, 5},  {3, -2, 0, 3},
    {3, -2, 1, 3},   {3, -2, 2, 3},   {3, -2, 3, 3},   {3, -2, 4, 0},
    {3, -2, 4, 3},   {3, -2, 4, 4},   {3, -1, -2, 0},  {3, -1, -2, 3},
    {3, -1, -2, 5},  {3, -1, 5, 0},   {3, -1, 5, 3},   {3, -1, 5, 4},
    {3, 0, -2, 0},   {3, 0, -2, 5},   {3, 0, 5, 4},    {3, 1, -2, 0},
    {3, 1, -2, 2},   {3, 1, -2, 5},   {3, 1, 5, 0},    {3, 1, 5, 2},
    {3, 1, 5, 4},    {3, 2, -1, 0},   {3, 2, -1, 2},   {3, 2, -1, 5},
    {3, 2, 0, 2},    {3, 2, 1, 2},    {3, 2, 2, 2},    {3, 2, 3, 2},
    {3, 2, 4, 0},    {3, 2, 4, 2},    {3, 2, 4, 4},    {4, -2, 0, 0},
    {4, -2, 0, 3},   {4, -2, 0, 5},   {4, -2, 1, 0},   {4, -2, 1, 3},
    {4, -2, 2, 0},   {4, -2, 2, 3},   {4, -2, 3, 0},   {4, -2, 3, 3},
    {4, -2, 3, 4},   {4, -1, -1, 0},  {4, -1, -1, 3},  {4, -1, -1, 5},
    {4, -1, 0, 0},   {4, -1, 4, 0},   {4, -1, 4, 3},   {4, -1, 4, 4},
    {4, 0, -1, 0},   {4, 0, -1, 5},   {4, 0, 5, 0},    {4, 0, 5, 2},
    {4, 0, 5, 3},    {4, 0, 5, 4},    {4, 1, -1, 0},   {4, 1, -1, 2},
    {4, 1, -1, 5},   {4, 1, 0, 0},    {4, 1, 4, 0},    {4, 1, 4, 2},
    {4, 1, 4, 4},    {4, 2, 0, 0},    {4, 2, 0, 2},    {4, 2, 0, 5},
    {4, 2, 1, 0},    {4, 2, 1, 2},    {4, 2, 2, 0},    {4, 2, 2, 2},
    {4, 2, 3, 0},    {4, 2, 3, 2},    {4, 2, 3, 4},    {5, -1, 1, 0},
    {5, -1, 1, 3},   {5, -1, 1, 5},   {5, -1, 2, 0},   {5, -1, 2, 3},
    {5, -1, 3, 0},   {5, -1, 3, 3},   {5, -1, 3, 4},   {5, 0, 0, 0},
    {5, 0, 0, 2},    {5, 0, 0, 3},    {5, 0, 0, 5},    {5, 0, 1, 0},
    {5, 0, 2, 0},    {5, 0, 3, 0},    {5, 0, 4, 0},    {5, 0, 4, 2},
    {5, 0, 4, 3},    {5, 0, 4, 4},    {5, 1, 1, 0},    {5, 1, 1, 2},
    {5, 1, 1, 5},    {5, 1, 2, 0},    {5, 1, 2, 2},    {5, 1, 3, 0},
    {5, 1, 3, 2},    {5, 1, 3, 4}};
constexpr V dirs[] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                      {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  std::fill_n(s.cells, 64 * 32, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
  std::fill_n(s.depth, 64 * 32, -INFINITY);
}
void put(State &s, int rows, int x, int y, float z, iscreen_scene_cell_t cell) {
  if (x < 0 || x >= 64 || y < 0 || y >= rows)
    return;
  const int i = x + y * 64;
  if (z <= s.depth[i])
    return;
  s.depth[i] = z;
  s.cells[i] = cell;
}
struct D {
  double x, y, z;
};
void tri(State &s, D a, D b, D c, iscreen_scene_cell_t cell) {
  const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
  if (std::abs(area) < 1e-6)
    return;
  const int x0 =
                std::max(0, int(std::floor(std::min(a.x, std::min(b.x, c.x))))),
            x1 =
                std::min(63, int(std::ceil(std::max(a.x, std::max(b.x, c.x)))));
  const int y0 =
                std::max(0, int(std::floor(std::min(a.y, std::min(b.y, c.y))))),
            y1 =
                std::min(31, int(std::ceil(std::max(a.y, std::max(b.y, c.y)))));
  const double inv = 1 / area;
  // The float pass only rejects clear misses. Keep the original double
  // expressions for coverage boundaries and shared-face depth winners. The
  // guard grows with inverse area so nearly edge-on triangles fall back to
  // double instead of amplifying float cancellation into a coverage decision.
  const float ax = float(a.x), ay = float(a.y), bx = float(b.x),
              by = float(b.y), cx = float(c.x), cy = float(c.y),
              fi = float(inv), guard = 0.0001f * (1 + std::abs(fi));
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const float fx = x + .5f, fy = y + .5f,
                  f0 = ((bx - fx) * (cy - fy) - (by - fy) * (cx - fx)) * fi,
                  f1 = ((cx - fx) * (ay - fy) - (cy - fy) * (ax - fx)) * fi,
                  f2 = 1 - f0 - f1;
      if (f0 < -.02f - guard || f1 < -.02f - guard || f2 < -.02f - guard)
        continue;
      const int at = x + y * 64;
      const float fz = f0 * float(a.z) + f1 * float(b.z) + f2 * float(c.z);
      if (fz < s.depth[at] - guard * 8)
        continue;
      const double px = x + .5, py = y + .5,
                   w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) *
                        inv,
                   w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) *
                        inv,
                   w2 = 1 - w0 - w1;
      if (w0 >= -.02 && w1 >= -.02 && w2 >= -.02) {
        const double z = w0 * a.z + w1 * b.z + w2 * c.z;
        if (z > s.depth[at]) {
          s.depth[at] = float(z);
          s.cells[at] = cell;
        }
      }
    }
}
float shade(V n, bool heart) {
  const V light = heart ? V{-.7209739723f, .5507440066f, -.4205681505f}
                        : V{-.5498625515f, .6198450581f, -.5598600525f};
  const float d = n.x * light.x + n.y * light.y + n.z * light.z,
              rz = 2 * d * n.z - light.z;
  float spec = 0;
  if (d > 0 && rz < 0) {
    const float r2 = rz * rz, r4 = r2 * r2, r8 = r4 * r4, r16 = r8 * r8;
    spec = heart ? r16 * r8 * r4 : r16 * r4;
  }
  return heart ? std::min(1.0f, .22f + std::max(0.0f, d) * .78f * .78f +
                                    spec * .9f * .6f)
               : std::min(1.0f,
                          .2f + std::max(0.0f, d) * .8f * .88f + spec * .5f);
}
D rotate(D v, double c, double sn) {
  return {c * v.x - sn * v.y, v.z, -sn * v.x - c * v.y};
}
bool voxel(void *p, uint32_t us, uint8_t *grid) {
  reset(p);
  State &s = *static_cast<State *>(p);
  const double t = us / 1000000.0;
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      if ((x * 3 + y * 5) % 11 == 0)
        s.cells[x + y * 64] = {voxel_palette[14], iscreen_scene_ink(0xb7)};
  const double ph = std::fmod(t, 1.6), a = (ph - .1) / .07,
               b = (ph - .36) / .07,
               beat = 1 + .07 * std::exp(-a * a) + .045 * std::exp(-b * b);
  const double c = std::cos(t * .7), sn = std::sin(t * .7),
               sc = 30.0 / 7 * .98 * beat;
  iscreen_scene_cell_t paint[6][2];
  bool visible[6];
  for (int d = 0; d < 6; ++d) {
    const D n = rotate({dirs[d].x, dirs[d].y, dirs[d].z}, c, sn);
    visible[d] = n.z <= .01;
    for (int par = 0; par < 2; ++par) {
      const double l =
          shade({float(n.x), float(n.y), float(n.z)}, false) * (par ? .8 : 1);
      const uint32_t ch = l < .2    ? 0x2591
                          : l < .42 ? 0x2592
                          : l < .68 ? 0x2593
                                    : 0x2588;
      paint[d][par] = {voxel_palette[std::min(13, int((.05 + l * .95) * 14))],
                       iscreen_scene_ink(ch)};
    }
  }
  // Rotation and perspective depend only on the half-integer x/y lattice.
  // Reuse those exact double results across faces and z levels.
  struct Projection {
    double x, k;
  };
  Projection projection[12][8];
  for (int x = 0; x < 12; ++x)
    for (int y = 0; y < 8; ++y) {
      const D v = rotate({x - 5.5, y - 3.5, 0}, c, sn);
      const double k = 34 / (v.z + 34);
      projection[x][y] = {32 + v.x * k * sc, k};
    }
  for (const Face &f : faces) {
    if (!visible[f.dir])
      continue;
    const D d = {dirs[f.dir].x, dirs[f.dir].y, dirs[f.dir].z},
            center = {f.i + d.x * .5, f.j + d.y * .5, f.k + d.z * .5};
    const D u = d.x ? D{0, 1, 0} : D{1, 0, 0},
            w = d.z ? D{0, 1, 0} : D{0, 0, 1};
    D q[4];
    const int signs[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 4; ++i) {
      const double a = signs[i][0] * .5, b = signs[i][1] * .5;
      const double vx = center.x + u.x * a + w.x * b,
                   vy = center.y + u.y * a + w.y * b,
                   vz = center.z + u.z * a + w.z * b;
      const Projection &v = projection[int(vx + 5.5)][int(vy + 3.5)];
      q[i] = {v.x, 17 - vz * v.k * sc * .5, v.k};
    }
    const iscreen_scene_cell_t cell = paint[f.dir][(f.i + f.j + f.k) & 1];
    tri(s, q[0], q[1], q[2], cell);
    tri(s, q[0], q[2], q[3], cell);
  }
  const iscreen_scene_tone_t tone = {64, 32, false, 0, 0, 0, -1, 0, 0};
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
struct Field {
  float c, sn, inv;
  float operator()(float X, float Y, float Z) const {
    const float x = (X * c - Z * sn) * inv, y = (X * sn + Z * c) * inv,
                z = Y * inv + .08f;
    const float xx = x * x, yy = y * y, zz = z * z,
                a = xx + 2.25f * yy + zz - 1;
    return a * a * a - xx * zz * z - .1125f * yy * zz * z;
  }
};
uint32_t random_word(uint32_t &a) {
  a += 0x6d2b79f5u;
  uint32_t t = (a ^ (a >> 15)) * (a | 1u);
  t ^= t + ((t ^ (t >> 7)) * (t | 61u));
  return t ^ (t >> 14);
}
bool heart(void *p, uint32_t us, uint8_t *grid) {
  reset(p);
  State &s = *static_cast<State *>(p);
  const float t = us / 1000000.0f;
  uint32_t seed = 5;
  for (int i = 0; i < 14; ++i) {
    const double x0 = random_word(seed) / 4294967296.0 * 64,
                 ph = random_word(seed) / 4294967296.0 * 10,
                 sp = .6 + random_word(seed) / 4294967296.0 * .8;
    const double td = us / 1000000.0;
    const int x = int(std::floor(x0 + std::sin(td + ph) * 2)),
              y = int(std::floor(30 - std::fmod(td * sp * 2 + ph * 3, 34.0)));
    if (x >= 0 && x < 64 && y >= 0 && y < 30)
      s.cells[x + y * 64] = {heart_palette[sp > 1 ? 15 : 14],
                             iscreen_scene_ink(0x2665)};
  }
  const float b = std::fmod(t, 1.3f), a = b / .1f, d = (b - .28f) / .09f,
              pulse = std::exp(-a * a) + .55f * std::exp(-d * d),
              th = std::sin(t * .55f) * .75f;
  const Field f = {std::cos(th), std::sin(th), 1 / (1 + .08f * pulse)};
  constexpr char ramp[] = ".:-=+*#%@";
  for (int y = 0; y < 30; ++y) {
    const float Y = (14.0f - y) / 11.5f;
    if (Y < -1.25f || Y > 1.35f)
      continue;
    for (int x = 0; x < 64; ++x) {
      const float X = (x + .5f - 32) / 23;
      if (std::abs(X) > 1.35f)
        continue;
      float z = -1.3f;
      bool hit = false;
      for (int k = 0; k < 40; ++k) {
        const float next = z + .065f;
        if (f(X, Y, next) < 0) {
          float lo = z, hi = next;
          for (int m = 0; m < 6; ++m) {
            const float mid = (lo + hi) * .5f;
            if (f(X, Y, mid) < 0)
              hi = mid;
            else
              lo = mid;
          }
          z = hi;
          hit = true;
          break;
        }
        z = next;
      }
      if (!hit)
        continue;
      const float v = f(X, Y, z);
      V n = {f(X + .01f, Y, z) - v, f(X, Y + .01f, z) - v,
             f(X, Y, z + .01f) - v};
      const float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
      if (len > 0) {
        n.x /= len;
        n.y /= len;
        n.z /= len;
      }
      const float l = shade(n, true);
      put(s, 30, x, y, -z,
          {heart_palette[std::min(13, int((.1f + l * .9f) * 14))],
           iscreen_scene_ink(ramp[std::min(8, int((.12f + l * .88f) * 9))])});
    }
  }
  const iscreen_scene_tone_t tone = {64, 30, false, 0, 0, 0, -1, 0, 0};
  iscreen_scene_halftone(s.cells, &tone, grid);
  return true;
}
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_voxel_heart = {
    "voxel-heart", sizeof(State), reset, voxel};
extern "C" const iscreen_scene_program_t iscreen_scene_heart_3d = {
    "heart-3d", sizeof(State), reset, heart};
