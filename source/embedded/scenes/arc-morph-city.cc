/* Native ports of ASCII Magic projectile-arc, sphere-cube-morph,
 * puzzle-cube-turns and wireframe-city. Source order and complete time domains
 * are retained; workspace is caller-owned and bounded, with no frame assets.
 * Projectile noise and puzzle raster loops use float on Cortex-M33. Morph
 * sampling and city depth tests retain double: float changes source depth
 * winners, including coincident face samples compared against Float32 depth.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 *
 * MIT License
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
#include <cstdio>

namespace {
constexpr double pi = 3.14159265358979323846;
template <class T> struct V {
  T x, y, z;
  T &operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
};
template <class T> V<T> sub(V<T> a, V<T> b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}
template <class T> V<T> cross(V<T> a, V<T> b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
template <class T> V<T> unit(V<T> a) {
  T k = 1 / std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
  return {a.x * k, a.y * k, a.z * k};
}
template <class T> struct M {
  T v[9];
  V<T> app(V<T> a) const {
    return {v[0] * a.x + v[1] * a.y + v[2] * a.z,
            v[3] * a.x + v[4] * a.y + v[5] * a.z,
            v[6] * a.x + v[7] * a.y + v[8] * a.z};
  }
};
template <class T> M<T> mat(T x, T y, T z) {
  T a = std::cos(x), b = std::sin(x), c = std::cos(y), d = std::sin(y),
    e = std::cos(z), f = std::sin(z);
  return {{e * c, e * d * b - f * a, e * d * a + f * b, f * c,
           f * d * b + e * a, f * d * a - e * b, -d, c * b, c * a}};
}
template <class T> M<T> mul(M<T> a, M<T> b) {
  M<T> r = {};
  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 3; ++x)
      for (int k = 0; k < 3; ++k)
        r.v[y * 3 + x] += a.v[y * 3 + k] * b.v[k * 3 + x];
  return r;
}
template <class T> T lit(V<T> n, T ambient, T spec, int power) {
  const V<T> light = unit(V<T>{T(-.55), T(.62), T(-.56)});
  T d = n.x * light.x + n.y * light.y + n.z * light.z,
    rz = 2 * d * n.z - light.z;
  return std::min(T(1),
                  ambient + std::max(T(0), d) * (1 - ambient) * T(.88) +
                      (d > 0 && rz < 0 ? std::pow(-rz, T(power)) * spec : 0));
}
uint32_t block(double l) {
  return l < .2 ? 0x2591 : l < .42 ? 0x2592 : l < .68 ? 0x2593 : 0x2588;
}
void gradient(uint32_t *out, const uint32_t *stops, int count, int n) {
  for (int i = 0; i < n; ++i) {
    double t = double(i) / (n - 1) * (count - 1);
    int j = std::min(count - 2, int(t));
    double f = t - j;
    uint32_t c = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
      double a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
      c |= uint32_t(std::floor(a + (b - a) * f + .5)) << shift;
    }
    out[i] = c;
  }
}
template <int W, int H> struct Grid {
  iscreen_scene_cell_t cells[W * H];
  float depth[W * H];
  void clear() {
    for (int i = 0; i < W * H; ++i) {
      cells[i] = {ISCREEN_SCENE_EMPTY, 0};
      depth[i] = -INFINITY;
    }
  }
  void put(double x, double y, uint32_t ch, uint32_t co) {
    int ix = int(std::floor(x)), iy = int(std::floor(y));
    if (ix >= 0 && iy >= 0 && ix < W && iy < H)
      cells[ix + iy * W] = {ch == 0x20 ? ISCREEN_SCENE_EMPTY : co,
                            iscreen_scene_ink(ch)};
  }
  template <class T> void z(V<T> p, uint32_t ch, uint32_t co) {
    int x = int(std::floor(p.x)), y = int(std::floor(p.y));
    if (x < 0 || y < 0 || x >= W || y >= H)
      return;
    int i = x + y * W;
    if (p.z <= depth[i])
      return;
    depth[i] = float(p.z);
    cells[i] = {co, iscreen_scene_ink(ch)};
  }
  template <class T>
  void tri(V<T> a, V<T> b, V<T> c, uint32_t ch, uint32_t co) {
    T area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::abs(area) < 1e-6)
      return;
    int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))),
        x1 = std::min(W - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
    int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))),
        y1 = std::min(H - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
    for (int y = y0; y <= y1; ++y)
      for (int x = x0; x <= x1; ++x) {
        T px = x + T(.5), py = y + T(.5),
          u = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
        T v = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area,
          w = 1 - u - v;
        if (u < T(-.02) || v < T(-.02) || w < T(-.02))
          continue;
        z(V<T>{T(x), T(y), u * a.z + v * b.z + w * c.z}, ch, co);
      }
  }
  template <class T>
  void seg(V<T> a, V<T> b, uint32_t ch, uint32_t co, T bias) {
    int n = std::max(
        1, int(std::ceil(std::max(std::abs(b.x - a.x), std::abs(b.y - a.y)) *
                         T(1.5))));
    for (int i = 0; i <= n; ++i) {
      T f = T(i) / n;
      z(V<T>{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f,
             a.z + (b.z - a.z) * f + bias},
        ch, co);
    }
  }
  void text(double x, double y, const char *s, uint32_t co) {
    for (int i = 0; s[i]; ++i)
      put(x + i, y, uint8_t(s[i]), co);
  }
  void finish(uint8_t *out) {
    const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, out);
  }
};
namespace arc {
struct State {
  Grid<96, 32> g;
  uint32_t pal[35];
  int hills[96];
};
constexpr int angles[] = {25, 45, 60, 75};
void reset(void *p) {
  auto &s = *static_cast<State *>(p);
  const uint32_t sky[] = {0x16244a, 0x24407a, 0x3a64a8, 0x6a94cc, 0xa8c8e8},
                 dirt[] = {0x2a1a0e, 0x4a3018, 0x6a4628},
                 smoke[] = {0x5a5e6a, 0xa8acb6, 0xe6e8ee};
  gradient(s.pal, sky, 5, 10);
  const uint32_t fixed[] = {0x1e3a3a, 0x2a4e48, 0x1e5a1e, 0x3a8a2a, 0x6ab84a};
  std::copy(fixed, fixed + 5, s.pal + 10);
  gradient(s.pal + 15, dirt, 3, 3);
  const uint32_t rest[] = {0xffd23a, 0xff7a4a, 0xff5ab0, 0x7ae0ff, 0x1a1c22,
                           0x4a4e58, 0x9aa0ae, 0x5a3a1a, 0x9a6a3a};
  std::copy(rest, rest + 9, s.pal + 18);
  gradient(s.pal + 27, smoke, 3, 4);
  s.pal[31] = 0xc8d0e0;
  s.pal[32] = 0xffffff;
  for (int x = 0; x < 96; ++x)
    s.hills[x] = pilot::roundjs(25 - 3 * pilot::fbm(x * .05, 4, 3, 2));
}
V<double> pos(int k, double t) {
  double a = angles[k] * pi / 180, h = 47 * std::sin(a) * t - 15 * t * t;
  return {10 + 47 * std::cos(a) * t, 27 - h / 2, h};
}
double flight(int k) { return 94 * std::sin(angles[k] * pi / 180) / 30; }
bool render(void *p, uint32_t us, uint8_t *out) {
  auto &s = *static_cast<State *>(p);
  auto &g = s.g;
  g.clear();
  double t = us / 1e6, lt = std::fmod(t, 15.2);
  int cur = int(lt / 3.8);
  double st = lt - cur * 3.8;
  auto put = [&](double x, double y, uint32_t ch, int co) {
    g.put(x, y, ch, s.pal[co]);
  };
  for (int y = 0; y < 28; ++y)
    for (int x = 0; x < 96; ++x) {
      float v = std::max(
          0.f, std::min(1.f, .15f + (y / 28.f) * .8f +
                                 (pilot::fbm3_fast(float(x * .04 + t * .03),
                                                   y * .15f, 5) -
                                  .5f) *
                                     .3f));
      put(x, y, v > .55f ? 0x2592 : 0x2591, std::min(9, int(v * 10)));
      if (y >= s.hills[x])
        put(x, y, 0x2593, y == s.hills[x] ? 11 : 10);
    }
  for (int x = 0; x < 96; ++x) {
    put(x, 28, 0x2580, 12 + (x * 7) % 3);
    for (int y = 29; y < 32; ++y)
      put(x, y, (x + y) % 3 ? 0x2588 : 0x2593, 15 + std::min(2, y - 29));
  }
  char text[64];
  for (int m = 1; m * 10 + 10 < 95; ++m) {
    int x = 10 + m * 10;
    put(x, 29, 0x2534, 31);
    std::snprintf(text, sizeof text, "%02d", m * 10);
    g.text(x - 1, 30, text, s.pal[31]);
  }
  for (int k = 0; k <= cur; ++k) {
    double T = flight(k), end = k < cur ? T : std::min(T, st);
    for (double tt = 0; tt <= end; tt += .02) {
      auto v = pos(k, tt);
      put(v.x, v.y, v.y - std::floor(v.y) < .5 ? 0x2580 : 0x2584, 18 + k);
    }
    if (end >= T) {
      auto v = pos(k, T);
      std::snprintf(text, sizeof text, "%d", angles[k]);
      int x = pilot::roundjs(v.x) - 1;
      g.text(x, 27, text, s.pal[18 + k]);
      put(x + 2, 27, 0xb0, 18 + k);
      auto a = pos(k, T / 2);
      put(pilot::roundjs(v.x / 2 + 5), pilot::roundjs(a.y) - 1, 0x25bc, 18 + k);
    }
  }
  double T = flight(cur);
  if (st < T) {
    auto v = pos(cur, st);
    put(v.x, v.y, 0x25cf, 24);
  } else if (st < T + .7) {
    double lx = pos(cur, T).x, puff = (st - T) / .7, r = 1 + puff * 4;
    for (double i = -r; i <= r; ++i)
      put(lx + i, 27 - pilot::roundjs((1 - std::abs(i) / r) * 1.5 * (1 - puff)),
          puff < .5 ? 0x2592 : 0x2591, 27 + std::min(3, int((1 - puff) * 4)));
  }
  double a = angles[cur] * pi / 180;
  for (int i = 0; i <= 5; ++i) {
    double x = 7 + std::cos(a) * i * 1.1, y = 26 - std::sin(a) * i * 1.1 / 2;
    put(x, y, 0x2588, i > 4 ? 22 : 23);
    put(x + 1, y, 0x258c, 23);
  }
  const uint32_t wheel[] = {0x259f, 0x2588, 0x2588, 0x2599};
  for (int i = 0; i < 4; ++i)
    put(5 + i, 27, wheel[i], 25);
  put(6, 27, 0x25c6, 26);
  if (st < .5) {
    double mx = 7 + std::cos(a) * 7, my = 26 - std::sin(a) * 7 / 2,
           r = 1 + st * 6;
    for (int j = -1; j <= 1; ++j)
      for (double i = -r; i <= r; ++i)
        if (std::abs(i) / r + std::abs(j) < 1.2)
          put(mx + i, my + j, st < .12 ? 0x2588 : 0x2592, st < .12 ? 18 : 29);
  }
  std::snprintf(text, sizeof text, " angle %2d", angles[cur]);
  g.text(70, 1, text, s.pal[32]);
  put(79, 1, 0xb0, 32);
  g.text(80, 1, "  v 47 m/s ", s.pal[32]);
  g.finish(out);
  return true;
}
} // namespace arc
namespace morph {
constexpr int subdivisions = 70;
constexpr int side = subdivisions + 1;
constexpr int axes[][4] = {{0, 1, 2, 1},  {0, 1, 2, -1}, {1, 2, 0, 1},
                           {1, 2, 0, -1}, {2, 0, 1, 1},  {2, 0, 1, -1}};
constexpr int width = 64, height = 32, samples_per_face = side * side;
constexpr uint16_t no_sample = UINT16_MAX;
static_assert(6 * samples_per_face < no_sample, "Morph sample index must fit in uint16_t");
struct State {
  Grid<width, height> g;
  uint32_t pal[49];
  double exact_coord[side];
  float coord[side], sphere_scale[side][side];
  uint16_t winner[width * height];
};
void reset(void *p) {
  auto &s = *static_cast<State *>(p);
  const uint32_t hues[][3] = {
      {0x2a0608, 0xe8443c, 0xffd0c8}, {0x2a1a00, 0xf2a230, 0xfff0c8},
      {0x062010, 0x38c060, 0xd0ffd8}, {0x06142a, 0x2f86e0, 0xc8e4ff},
      {0x1a062a, 0xa050e0, 0xecd0ff}, {0x1a1a1c, 0xc8c8cc, 0xffffff}};
  for (int i = 0; i < 6; ++i)
    gradient(s.pal + i * 8, hues[i], 3, 8);
  s.pal[48] = 0x0e0e14;
  for (int i = 0; i < side; ++i) {
    s.exact_coord[i] = double(i) / subdivisions * 2 - 1;
    s.coord[i] = float(s.exact_coord[i]);
  }
  for (int i = 0; i < side; ++i) {
    for (int j = 0; j < side; ++j) {
      const float u = s.coord[i], v = s.coord[j];
      s.sphere_scale[i][j] = 1.0f / std::sqrt(u * u + v * v + 1.0f);
    }
  }
}
// GCC 10.3 at -Os on Cortex-M33 corrupts this exact fallback when its
// vector helpers return double aggregates. Keep outputs explicit throughout
// projection and finite-difference shading, preserving the source arithmetic.
void sample_point(const State &s, unsigned sample, V<double> &q) {
  const int *face = axes[sample / samples_per_face];
  const unsigned index = sample % samples_per_face;
  q = {};
  q[face[0]] = s.exact_coord[index / side];
  q[face[1]] = s.exact_coord[index % side];
  q[face[2]] = face[3];
}
void normalize(const V<double> &q, V<double> &out) {
  const double k = 1 / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
  out = {q.x * k, q.y * k, q.z * k};
}
void apply(const M<double> &rotation, const V<double> &q, V<double> &out) {
  out = {rotation.v[0] * q.x + rotation.v[1] * q.y + rotation.v[2] * q.z,
         rotation.v[3] * q.x + rotation.v[4] * q.y + rotation.v[5] * q.z,
         rotation.v[6] * q.x + rotation.v[7] * q.y + rotation.v[8] * q.z};
}
void shape(const V<double> &q, double morph, V<double> &out) {
  V<double> n;
  normalize(q, n);
  out = {n.x + (q.x - n.x) * morph, n.y + (q.y - n.y) * morph, n.z + (q.z - n.z) * morph};
}
void project(const V<double> &q, double morph, double size, const M<double> &rotation, V<double> &out) {
  V<double> p, v;
  shape(q, morph, p);
  apply(rotation, {p.x * size, p.y * size, p.z * size}, v);
  const double depth = 6 / (v.z + 6);
  out = {32 + v.x * depth * 19.5, 16 - v.y * depth * 9.75, depth};
}
bool render(void *p, uint32_t us, uint8_t *out) {
  auto &s = *static_cast<State *>(p);
  auto &g = s.g;
  g.clear();
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      if ((x + 2 * y) % 6 == 0)
        g.put(x, y, 0xb7, s.pal[48]);
  const double t = us / 1e6, phase = std::fmod(t, 6) / 6;
  const double amount = std::max(0., std::min(1., std::abs(phase * 2 - 1) * 1.6 - .3));
  const double morph = amount * amount * (3 - 2 * amount), size = 1 - .14 * morph;
  const float sphere = float(1 - morph), cube = float(morph), scale_by_size = float(size);
  const auto rotation = mat(t * .5 + .5, t * .7, .2);
  const auto exact = [&](unsigned sample, V<double> &out) {
    V<double> q;
    sample_point(s, sample, q);
    project(q, morph, size, rotation, out);
  };
  std::fill(s.winner, s.winner + width * height, no_sample);
  // Float projection has ample precision away from cell boundaries and
  // nearly equal depths. Near either, reproduce the original double math
  // and the Float32 depth-buffer rounding used by the source renderer.
  constexpr float cell_margin = .0001f, depth_margin = .000001f;
  for (int f = 0; f < 6; ++f) {
    const int a = axes[f][0], b = axes[f][1], c = axes[f][2], sign = axes[f][3];
    const M<float> local = {{float(rotation.v[a]), float(rotation.v[b]), float(rotation.v[c] * sign),
        float(rotation.v[3 + a]), float(rotation.v[3 + b]), float(rotation.v[3 + c] * sign),
        float(rotation.v[6 + a]), float(rotation.v[6 + b]), float(rotation.v[6 + c] * sign)}};
    for (int i = 0; i < side; ++i) {
      const float row_x = local.v[0] * s.coord[i] + local.v[2];
      const float row_y = local.v[3] * s.coord[i] + local.v[5];
      const float row_z = local.v[6] * s.coord[i] + local.v[8];
      for (int j = 0; j < side; ++j) {
        const unsigned sample = f * samples_per_face + i * side + j;
        const float scale = (s.sphere_scale[i][j] * sphere + cube) * scale_by_size;
        const float v = s.coord[j];
        const V<float> point = {(row_x + local.v[1] * v) * scale,
          (row_y + local.v[4] * v) * scale, (row_z + local.v[7] * v) * scale};
        const float depth = 6.0f / (point.z + 6.0f);
        const float x = 32 + point.x * depth * 19.5f, y = 16 - point.y * depth * 9.75f;
        if (x < -cell_margin || y < -cell_margin || x >= width + cell_margin || y >= height + cell_margin) continue;
        int ix = int(x), iy = int(y);
        const float fx = x - ix, fy = y - iy;
        bool evaluated = fx < cell_margin || fy < cell_margin || fx > 1 - cell_margin || fy > 1 - cell_margin;
        V<double> checked = {};
        if (evaluated) {
          exact(sample, checked);
          ix = int(std::floor(checked.x));
          iy = int(std::floor(checked.y));
        }
        if (ix < 0 || iy < 0 || ix >= width || iy >= height) continue;
        const int cell = ix + iy * width;
        if (s.winner[cell] != no_sample) {
          const float difference = depth - g.depth[cell];
          if (difference < -depth_margin) continue;
          if (difference <= depth_margin) {
            if (!evaluated) { exact(sample, checked); evaluated = true; }
            V<double> previous;
            exact(s.winner[cell], previous);
            if (checked.z <= float(previous.z)) continue;
          }
        }
        s.winner[cell] = uint16_t(sample);
        g.depth[cell] = evaluated ? float(checked.z) : depth;
      }
    }
  }
  const M<float> rf = {{float(rotation.v[0]), float(rotation.v[1]), float(rotation.v[2]),
                        float(rotation.v[3]), float(rotation.v[4]), float(rotation.v[5]),
                        float(rotation.v[6]), float(rotation.v[7]), float(rotation.v[8])}};
  const V<float> lamp = unit(V<float>{-.55f, .62f, -.56f});
  const auto deform = [cube](V<float> v) {
    const auto n = unit(v);
    return V<float>{n.x + (v.x - n.x) * cube, n.y + (v.y - n.y) * cube,
                    n.z + (v.z - n.z) * cube};
  };
  for (int cell = 0; cell < width * height; ++cell) {
    const unsigned sample = s.winner[cell];
    if (sample == no_sample) continue;
    const unsigned f = sample / samples_per_face;
    // Finite differences amplify float error: retain the exact shade near
    // every observable palette/glyph threshold, rather than changing bins.
    const unsigned index = sample % samples_per_face;
    V<float> q = {};
    q[axes[f][0]] = s.coord[index / side];
    q[axes[f][1]] = s.coord[index % side];
    q[axes[f][2]] = float(axes[f][3]);
    const auto point = deform(q);
    auto qa = q, qb = q;
    qa[axes[f][0]] += .02f;
    qb[axes[f][1]] += .02f;
    auto normal = unit(cross(sub(deform(qa), point), sub(deform(qb), point)));
    if (normal.x*point.x + normal.y*point.y + normal.z*point.z < 0)
      normal = {-normal.x, -normal.y, -normal.z};
    normal = rf.app(normal);
    if (normal.z > 0) normal = {-normal.x,-normal.y,-normal.z};
    const float diffuse = normal.x * lamp.x + normal.y * lamp.y + normal.z * lamp.z;
    const float rz = 2.0f * diffuse * normal.z - lamp.z;
    float specular = 0;
    if (diffuse > 0 && rz < 0) {
      float v = rz * rz;
      v *= v;
      v *= v;
      specular = v * v * v;
    }
    const float approximate = std::min(1.0f, .3f + std::max(0.0f, diffuse) * .7f * .88f + specular * .55f);
    const float palette_value = (.06f + approximate * .94f) * 8;
    int shade = std::min(7, int(palette_value));
    uint32_t glyph = approximate < .2f ? 0x2591 : approximate < .42f ? 0x2592 : approximate < .68f ? 0x2593 : 0x2588;
    constexpr float shade_margin = .0004f;
    const float fraction = palette_value - int(palette_value);
    const bool boundary = std::abs(approximate - .2f) < shade_margin ||
        std::abs(approximate - .42f) < shade_margin || std::abs(approximate - .68f) < shade_margin ||
        fraction < shade_margin * 8 || fraction > 1 - shade_margin * 8;
    if (boundary) {
      V<double> exact_q, exact_point;
      sample_point(s, sample, exact_q);
      shape(exact_q, morph, exact_point);
      auto exact_a = exact_q, exact_b = exact_q;
      exact_a[axes[f][0]] += .02;
      exact_b[axes[f][1]] += .02;
      V<double> pa, pb, exact_normal;
      shape(exact_a, morph, pa);
      shape(exact_b, morph, pb);
      const V<double> da = {pa.x - exact_point.x, pa.y - exact_point.y, pa.z - exact_point.z},
                      db = {pb.x - exact_point.x, pb.y - exact_point.y, pb.z - exact_point.z};
      normalize({da.y * db.z - da.z * db.y, da.z * db.x - da.x * db.z,
                 da.x * db.y - da.y * db.x}, exact_normal);
      if (exact_normal.x * exact_point.x + exact_normal.y * exact_point.y + exact_normal.z * exact_point.z < 0)
        exact_normal = {-exact_normal.x, -exact_normal.y, -exact_normal.z};
      const auto unrotated = exact_normal;
      apply(rotation, unrotated, exact_normal);
      if (exact_normal.z > 0) exact_normal = {-exact_normal.x, -exact_normal.y, -exact_normal.z};
      const double light = lit(exact_normal, .3, .55, 24);
      shade = std::min(7, int((.06 + light * .94) * 8));
      glyph = block(light);
    }
    g.cells[cell] = {s.pal[f * 8 + shade], iscreen_scene_ink(glyph)};
  }
  g.finish(out);
  return true;
}
} // namespace morph
namespace puzzle {
struct State {
  Grid<64, 32> g;
  uint32_t pal[47];
};
constexpr int moves[][3] = {{1, 1, 1}, {0, -1, 1}, {2, 1, -1}, {1, -1, -1},
                            {0, 1, 1}, {2, -1, 1}, {1, 1, -1}, {0, -1, -1}};
void reset(void *p) {
  auto &s = *static_cast<State *>(p);
  const uint32_t hues[][3] = {
      {0x3a0606, 0xe02a2a, 0xffb0a8}, {0x3a1a00, 0xff8a1a, 0xffd8a8},
      {0x0a2a0a, 0x2ab04a, 0xb8f8c0}, {0x06143a, 0x2a6ae8, 0xb8d4ff},
      {0x3a3200, 0xf2d020, 0xfff6b0}, {0x2a2a2e, 0xe8e8ec, 0xffffff}};
  for (int i = 0; i < 6; ++i)
    gradient(s.pal + i * 7, hues[i], 3, 7);
  const uint32_t body[] = {0x060608, 0x141418, 0x26262c, 0x3a3a42};
  std::copy(body, body + 4, s.pal + 42);
  s.pal[46] = 0x0c0c12;
}
M<float> axis(int a, float angle) {
  return mat(a == 0 ? angle : 0.f, a == 1 ? angle : 0.f, a == 2 ? angle : 0.f);
}
V<float> project(V<float> v) {
  float k = 9 / (v.z + 9);
  return {32 + v.x * k * 11, 16.5f - v.y * k * 5.5f, k};
}
bool render(void *p, uint32_t us, uint8_t *out) {
  auto &s = *static_cast<State *>(p);
  auto &g = s.g;
  g.clear();
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 64; ++x)
      if ((x + y * 2) % 5 == 0)
        g.put(x, y, 0xb7, s.pal[46]);
  double t = us / 1e6;
  int done = int(t / .75) % 16;
  float fr = float(std::min(1., std::fmod(t, .75) / .75 * 1.25));
  fr = fr * fr * (3 - 2 * fr);
  const int *cm = moves[done < 8 ? done : 15 - done];
  int cd = cm[2] * (done < 8 ? 1 : -1);
  auto part = axis(cm[0], float(cd * pi / 2) * fr),
       view = mul(mat(-.52f, 0.f, 0.f), mat(0.f, float(t * .35 + .6), 0.f));
  for (int x = -1; x <= 1; ++x)
    for (int y = -1; y <= 1; ++y)
      for (int z = -1; z <= 1; ++z) {
        V<float> h = {float(x), float(y), float(z)};
        M<float> r = {{1, 0, 0, 0, 1, 0, 0, 0, 1}};
        for (int step = 0; step < done; ++step) {
          const int *mv = moves[step < 8 ? step : 15 - step];
          auto loc = r.app(h);
          if (pilot::roundjs(loc[mv[0]]) == mv[1]) {
            auto q = axis(mv[0], float(mv[2] * (step < 8 ? 1 : -1) * pi / 2));
            for (float &v : q.v)
              v = float(pilot::roundjs(v));
            r = mul(q, r);
          }
        }
        auto loc = r.app(h);
        auto m =
            mul(view, pilot::roundjs(loc[cm[0]]) == cm[1] ? mul(part, r) : r);
        for (int di = 0; di < 6; ++di) {
          V<float> d = {};
          d[di / 2] = di % 2 ? -1.f : 1.f;
          auto n = m.app(d);
          if (n.z > .02f)
            continue;
          float l = lit(n, .25f, .5f, 20);
          auto quad = [&](float offset, float half, uint32_t ch, uint32_t co) {
            V<float> v[4];
            const int corners[][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            int u = d.y ? 0 : d.x ? 1 : 0, w = d.y || d.x ? 2 : 1;
            for (int k = 0; k < 4; ++k) {
              auto q = h;
              q[di / 2] += d[di / 2] * offset;
              q[u] += corners[k][0] * half;
              q[w] += corners[k][1] * half;
              v[k] = project(m.app(q));
            }
            g.tri(v[0], v[1], v[2], ch, co);
            g.tri(v[0], v[2], v[3], ch, co);
          };
          quad(.5f, .5f, 0x2588, s.pal[42 + std::min(3, int(l * 4))]);
          if (h[di / 2] == d[di / 2])
            quad(.505f, .4f, block(.15f + l),
                 s.pal[di * 7 + std::min(6, int((.1f + l * .9f) * 7))]);
        }
      }
  g.finish(out);
  return true;
}
} // namespace puzzle
namespace city {
struct Tower {
  double x, z, w, d, h;
  int hue;
};
struct State {
  Grid<100, 34> g;
  uint32_t pal[29];
  Tower towers[144];
};
double random(uint32_t &a) {
  a += 0x6d2b79f5U;
  uint32_t t = a;
  t = (t ^ (t >> 15)) * (t | 1);
  t ^= t + (t ^ (t >> 7)) * (t | 61);
  return double(t ^ (t >> 14)) / 4294967296.;
}
void reset(void *p) {
  auto &s = *static_cast<State *>(p);
  const uint32_t a[] = {0x0a2a3a, 0x0e5a6e, 0x18a0b8, 0x4ee6f0, 0xc8ffff},
                 b[] = {0x2a0a30, 0x5a1468, 0xa02ab8, 0xe85ae8, 0xffc8ff},
                 sky[] = {0x02030a, 0x060a1c, 0x0e1430, 0x1c1640, 0x341848};
  gradient(s.pal, a, 5, 10);
  gradient(s.pal + 10, b, 5, 10);
  gradient(s.pal + 20, sky, 5, 6);
  s.pal[26] = 0x04060e;
  s.pal[27] = 0x070a16;
  s.pal[28] = 0x121c36;
  uint32_t seed = 12;
  int n = 0;
  for (int j = 0; j < 24; ++j)
    for (int side = -1; side <= 1; side += 2)
      for (int lane = 0; lane < 3; ++lane) {
        Tower &tw = s.towers[n++];
        tw.w = 2 + random(seed) * 2.2;
        tw.d = 2.4 + random(seed) * 2.8;
        tw.h = lane == 0 ? 3 + random(seed) * 9 : 6 + random(seed) * 16;
        tw.x = side * (5 + lane * 6.5 + random(seed) * 1.5);
        tw.z = j * 7 + random(seed) * 2;
        tw.hue = random(seed) < .3 ? 1 : 0;
      }
}
// Use explicit output storage for the Cortex-M33 soft-double arithmetic.
#if defined(__GNUC__) && !defined(__clang__) && defined(__arm__)
__attribute__((noipa))
#endif
void project(double x, double y, double inverse_z, V<double> &out) {
  out = {50 + x * inverse_z * 30, 12 - y * inverse_z * 15, inverse_z};
}
uint32_t slope(const V<double> &a, const V<double> &b) {
  const float dx = float(b.x - a.x), dy = float(b.y - a.y);
  const float horizontal = dx * dx, vertical = 4 * dy * dy;
  const float threshold = .1444f * (horizontal + vertical);
  if (vertical == 0 || vertical < threshold) return 0x2500;
  if (horizontal < threshold) return 0x2502;
  return (dx > 0) == (dy > 0) ? 0x2572 : 0x2571;
}
void segment(Grid<100, 34> &g, const V<double> &a, const V<double> &b,
             uint32_t glyph, uint32_t rgb, double bias) {
  const double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
  const int count = std::max(1, int(std::ceil(std::max(std::abs(dx), std::abs(dy)) * 1.5)));
  int first = 0, last = count;
  const float ax = float(a.x), ay = float(a.y), az = float(a.z),
              sx = float(dx), sy = float(dy), sz = float(dz),
              inverse = 1.0f / count, fbias = float(bias);
  // Clip sample indices in float with padding for the exact coordinate checks below.
  const auto clip = [&](float start, float delta, float limit) -> bool {
    constexpr float padding = .002f;
    const float end = start + delta;
    if (std::min(start, end) >= 0 && std::max(start, end) < limit) return true;
    if (std::max(start, end) < -padding || std::min(start, end) > limit + padding) return false;
    if (delta == 0) return true;
    float lo = (-padding - start) / delta, hi = (limit + padding - start) / delta;
    if (delta < 0) std::swap(lo, hi);
    if (lo > 0) first = std::max(first, int(lo * count) - 1);
    if (hi < 1) last = std::min(last, int(hi * count) + 1);
    return first <= last;
  };
  if (!clip(ax, sx, 100) || !clip(ay, sy, 34)) return;
  const float ink = iscreen_scene_ink(glyph);
  constexpr float edge = .002f;
  for (int i = first; i <= last; ++i) {
    const float f = i * inverse;
    const float px = ax + sx * f, py = ay + sy * f;
    int x = int(px), y = int(py);
    if (px < x) --x;
    if (py < y) --y;
    const float fx = px - x, fy = py - y;
    double exact_f = -1;
    if (fx < edge || fy < edge || fx > 1 - edge || fy > 1 - edge) {
      exact_f = double(i) / count;
      x = int(std::floor(a.x + dx * exact_f));
      y = int(std::floor(a.y + dy * exact_f));
    }
    if (x < 0 || x >= 100 || y < 0 || y >= 34) continue;
    const int index = y * 100 + x;
    const float z = az + sz * f + fbias;
    const auto &previous = g.cells[index];
    if (std::abs(z - g.depth[index]) < 1e-6f &&
        (previous.rgb != rgb || previous.ink != ink)) {
      if (exact_f < 0) exact_f = double(i) / count;
      const double exact_depth = a.z + dz * exact_f + bias;
      if (exact_depth <= g.depth[index]) continue;
      g.depth[index] = float(exact_depth);
    } else {
      if (z <= g.depth[index]) continue;
      g.depth[index] = z;
    }
    g.cells[index] = {rgb, ink};
  }
}
bool render(void *p, uint32_t us, uint8_t *out) {
  auto &s = *static_cast<State *>(p);
  auto &g = s.g;
  std::fill_n(g.depth, 100 * 34, -INFINITY);
  for (int y = 0; y < 34; ++y) {
    const float ink = iscreen_scene_ink(y <= 12 && y > 9 ? 0x2592 : 0x2591);
    const uint32_t rgb = s.pal[y <= 12 ? 20 + std::min(5, y / 2) : 27];
    std::fill_n(g.cells + y * 100, 100, iscreen_scene_cell_t{rgb, ink});
  }
  double t = us / 1e6, cz = t * 8, cy = 3.2 + .6 * std::sin(t * .4),
         cx = .8 * std::sin(t * .3);
  for (int k = 0; k < 40; ++k) {
    double z = std::ceil(cz / 2) * 2 + k * 2 - cz;
    if (z < .6)
      continue;
    V<double> a, b;
    const double inverse_z = 1.0 / z;
    project(-60 - cx, -cy, inverse_z, a);
    project(60 - cx, -cy, inverse_z, b);
    segment(g, a, b, 0x2500, s.pal[std::max(0, 4 - int(z / 14))], -1.);
  }
  for (int lx = -36; lx <= 36; lx += 4) {
    V<double> a, b;
    project(lx - cx, -cy, 1.0 / .8, a);
    project(lx - cx, -cy, 1.0 / 90, b);
    segment(g, a, b, lx == 0 ? 0x250a : slope(a, b), s.pal[lx == 0 ? 13 : 2], -1.);
  }
  double tilt = .04 * std::sin(t * .3);
  constexpr int faces[][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4},
                              {3, 2, 6, 7}, {1, 2, 6, 5}, {0, 3, 7, 4}},
                edges[][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                              {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  for (const auto &tw : s.towers) {
    double z = std::fmod(std::fmod(tw.z - cz, 168) + 168, 168);
    if (z < 1.2 || z > 95)
      continue;
    double x0 = tw.x - cx - tw.w / 2, x1 = x0 + tw.w, y0 = -cy, y1 = tw.h - cy,
           z1 = z + tw.d;
    V<double> v[] = {{x0, y0, z},  {x1, y0, z},  {x1, y1, z},  {x0, y1, z},
                     {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}},
              q[8];
    const double inverse_z = 1.0 / z, inverse_z1 = 1.0 / z1;
    for (int i = 0; i < 8; ++i) {
      auto a = v[i];
      v[i] = {a.x + a.y * tilt, a.y - a.x * tilt, a.z};
      project(v[i].x, v[i].y, i < 4 ? inverse_z : inverse_z1, q[i]);
    }
    const auto f32 = [](V<double> point) {
      return V<float>{float(point.x), float(point.y), float(point.z)};
    };
    for (const auto &f : faces) {
      g.tri(f32(q[f[0]]), f32(q[f[1]]), f32(q[f[2]]), 0x2591, s.pal[28]);
      g.tri(f32(q[f[0]]), f32(q[f[2]]), f32(q[f[3]]), 0x2591, s.pal[28]);
    }
    int bright = std::max(0, std::min(9, int(std::floor(10 - z / 9))));
    for (const auto &e : edges)
      segment(g, q[e[0]], q[e[1]], slope(q[e[0]], q[e[1]]),
            s.pal[tw.hue * 10 + bright], .004);
    int near = tw.x < 0 ? 1 : 0;
    for (double fy = 2.5; fy < tw.h - .5; fy += 2.5) {
      V<double> a, b;
      project(v[near].x, fy - cy, inverse_z, a);
      project(v[near + 4].x, fy - cy, inverse_z1, b);
      segment(g, a, b, 0xb7, s.pal[tw.hue * 10 + std::max(0, bright - 3)], .002);
    }
  }
  g.finish(out);
  return true;
}
} // namespace city
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_projectile_arc = {
    "projectile-arc", sizeof(arc::State), arc::reset, arc::render};
extern "C" const iscreen_scene_program_t iscreen_scene_sphere_cube_morph = {
    "sphere-cube-morph", sizeof(morph::State), morph::reset, morph::render};
extern "C" const iscreen_scene_program_t iscreen_scene_puzzle_cube_turns = {
    "puzzle-cube-turns", sizeof(puzzle::State), puzzle::reset, puzzle::render};
extern "C" const iscreen_scene_program_t iscreen_scene_wireframe_city = {
    "wireframe-city", sizeof(city::State), city::reset, city::render};
