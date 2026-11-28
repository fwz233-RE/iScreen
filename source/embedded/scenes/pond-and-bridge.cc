/* Native Motion Lab ports of library/pieces/ripple-pond.js and rope-bridge.js.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 *
 * MIT License
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "iscreen_scene.h"
#include <cmath>
#include <cstring>

namespace {
namespace pond_bridge {
constexpr int W = 96, H = 34, N = W * H;
constexpr double PI = 3.14159265358979323846;
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
double clamp(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
void put(iscreen_scene_cell_t *cells, double xx, double yy, uint32_t ch, uint32_t rgb)
{
    const int x = int(std::floor(xx)), y = int(std::floor(yy));
    if (x >= 0 && x < W && y >= 0 && y < H)
        cells[x + y * W] = {ch == ' ' ? ISCREEN_SCENE_EMPTY : rgb, iscreen_scene_ink(ch)};
}
void line(iscreen_scene_cell_t *cells, double ax, double ay, double bx, double by,
          uint32_t ch, uint32_t rgb)
{
    int x = int(std::floor(ax + .5)), y = int(std::floor(ay + .5));
    const int x1 = int(std::floor(bx + .5)), y1 = int(std::floor(by + .5));
    const int dx = std::abs(x1 - x), dy = -std::abs(y1 - y);
    const int sx = x < x1 ? 1 : -1, sy = y < y1 ? 1 : -1;
    int error = dx + dy;
    for (int n = 0; n < 4000; ++n) {
        put(cells, x, y, ch, rgb);
        if (x == x1 && y == y1) break;
        const int twice = 2 * error;
        if (twice >= dy) { error += dy; x += sx; }
        if (twice <= dx) { error += dx; y += sy; }
    }
}
void gradient(uint32_t *out, int n, const uint32_t *stops, int count)
{
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / (n - 1) * (count - 1);
        const int j = int(std::fmin(count - 2, std::floor(t)));
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            out[i] |= uint32_t(std::floor(a + (b - a) * (t - j) + .5)) << shift;
        }
    }
}
uint32_t noise_hash(int x, int y, int seed)
{
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
double noise(double x, double y, int seed)
{
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    double u = x - ix, v = y - iy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    const double a = noise_hash(ix, iy, seed) / 4294967296.0;
    const double b = noise_hash(ix + 1, iy, seed) / 4294967296.0;
    const double c = noise_hash(ix, iy + 1, seed) / 4294967296.0;
    const double d = noise_hash(ix + 1, iy + 1, seed) / 4294967296.0;
    const double top = a + (b - a) * u, bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}
double fbm(double x, double y, int oct, int seed)
{
    double value = 0, amp = .5, norm = 0;
    for (int i = 0; i < oct; ++i) {
        value += amp * noise(x, y, seed + i * 17); norm += amp;
        amp *= .5; x *= 2; y *= 2;
    }
    return value / norm;
}

namespace pond {
// A padded lattice shares h0/hx/hy: each distinct point is evaluated once.
// The two rolling rows avoid a second full-size height field.
struct State {
    iscreen_scene_cell_t cells[N];
    float base[N], height[2][W + 1];
    uint32_t palette[24];
};
struct Drop { double x, y, time, amplitude; };
struct Wave { float x, y, front, amplitude, inner2, outer2; };
double hash(int i, uint32_t seed)
{
    uint32_t h = ((uint32_t(i) ^ 0x9e3779b9u) * 0x85ebca6bu) ^ seed;
    h = (h ^ (h >> 13)) * 0xc2b2ae35u;
    return (h ^ (h >> 16)) / 4294967296.0;
}
// GCC 10 can miscompile returning this four-double aggregate on Cortex-M33.
// Write through a reference and keep the compiler from rewriting the signature.
#if defined(__GNUC__) && !defined(__clang__) && defined(__arm__)
__attribute__((noipa))
#endif
void drop(int i, Drop &out)
{
    out = {8 + hash(i, 1) * (W - 16), (3 + hash(i, 2) * (H - 6)) * 2,
           i * .6 + hash(i, 3) * .4, .6 + hash(i, 4) * .6};
}
float height(float x, float y, const Wave *waves, int count)
{
    float sum = 0;
    for (int i = 0; i < count; ++i) {
        const Wave &w = waves[i];
        const float dx = x - w.x, dy = y - w.y, r2 = dx * dx + dy * dy;
        // Reject outside the finite annulus before sqrt/exp/sin.
        if (r2 > w.outer2 || r2 < w.inner2) continue;
        const float r = std::sqrt(r2), u = r - w.front;
        if (u > 2 || u < -14) continue;
        const float q = (u + 4) * .2f;
        sum += std::exp(-q * q) * w.amplitude * std::sin(u * 1.3f) /
               std::sqrt(1 + r * .12f);
    }
    return sum;
}
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    const uint32_t water[] = {0x021018,0x04202e,0x0a3446,0x12505e,0x1e6e78,0x3a9298,0x7ac4c4,0xd8f6f2};
    const uint32_t pad[] = {0x0a2a0e,0x1e5a1e,0x3a8a2e,0x7ab84a};
    gradient(s.palette, 16, water, 8); gradient(s.palette + 16, 4, pad, 4);
    s.palette[20] = 0xff9ac8; s.palette[21] = 0xffe0ee;
    s.palette[22] = 0xbfefff; s.palette[23] = 0xffffff;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        s.base[x + y * W] = float(fbm(x * .05, y * .12, 3, 5));
}
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const int last = int(std::floor(t / .6));
    Wave waves[11]; int count = 0;
    for (int i = last - 9; i <= last + 1; ++i) {
        Drop d;
        drop(i, d);
        const double age = t - d.time;
        if (age < 0 || age >= 4.5) continue;
        const float front = float(9 * age), inner = std::fmax(0.0f, front - 14), outer = front + 2;
        waves[count++] = {float(d.x), float(d.y), front, float(std::exp(-age * .7) * d.amplitude),
                          inner * inner, outer * outer};
    }
    for (int x = 0; x <= W; ++x) s.height[0][x] = height(x + .5f, 1, waves, count);
    for (int y = 0; y < H; ++y) {
        float *current = s.height[y & 1], *next = s.height[(y + 1) & 1];
        for (int x = 0; x <= W; ++x) next[x] = height(x + .5f, (y + 1.5f) * 2, waves, count);
        for (int x = 0; x < W; ++x) {
            const float slope = (current[x] - current[x + 1]) * .8f + (current[x] - next[x]) * 1.1f;
            const double v = clamp(.38 + (s.base[x + y * W] - .5) * .35 + double(y) / H * .12 + slope * .9);
            const int spec = slope > .45f ? 1 : 0;
            const uint32_t shade[] = {0x2591,0x2592,0x2593};
            put(s.cells, x, y, spec ? 0x2593 : shade[int(std::fmin(2, std::floor(v * 3.2)))],
                s.palette[int(std::fmin(15, std::floor(v * 16) + spec * 2))]);
        }
    }
    const int pads[][3] = {{14,7,7},{80,25,8},{70,6,5},{22,27,6}};
    for (const auto &p : pads) {
        const double bob = height(float(p[0]), float(p[1] * 2), waves, count) * .5;
        for (int y = int(std::floor(p[1] - p[2] / 2.0)); y <= p[1] + p[2] / 2.0; ++y)
            for (int x = p[0] - p[2]; x <= p[0] + p[2]; ++x) {
                const double nx = (x + .5 - p[0]) / p[2], ny = (y + .5 - p[1] - bob) / (p[2] / 2.0);
                const double q = nx * nx + ny * ny;
                if (q > 1) continue;
                const double notch = std::atan2(ny, nx);
                if (notch > .2 && notch < .75 && q > .05) continue;
                const double v = clamp(.4 + (1 - q) * .5 - ny * .25);
                put(s.cells, x, y, q > .8 ? 0x2593 : 0x2588, s.palette[16 + int(std::fmin(3, std::floor(v * 4)))]);
            }
    }
    put(s.cells, 78, 24, 0x25b2, s.palette[20]); put(s.cells, 79, 24, 0x25cf, s.palette[21]);
    put(s.cells, 80, 24, 0x25b2, s.palette[20]);
    for (int i = last - 1; i <= last + 2; ++i) {
        Drop d;
        drop(i, d);
        const double pre = d.time - t;
        if (pre > 0 && pre < .35) {
            const double y = d.y / 2 - pre * 30;
            put(s.cells, d.x, y, 0x2502, s.palette[22]); put(s.cells, d.x, y + 1, 0x2022, s.palette[23]);
        } else if (pre <= 0 && pre > -.18) {
            put(s.cells, d.x, d.y / 2, '*', s.palette[23]);
            put(s.cells, d.x - 1, d.y / 2 - 1, '\'', s.palette[22]);
            put(s.cells, d.x + 1, d.y / 2 - 1, '\'', s.palette[22]);
        }
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

namespace bridge {
constexpr int NN = 33;
constexpr double DT = 1.0 / 60, REST = 62 * 1.035 / 32;
struct State {
    iscreen_scene_cell_t cells[N], background[N];
    float x[NN], y[NN], ox[NN], oy[NN];
    double rail_sag[NN];
    uint32_t palette[29];
    int n, cycle;
};
void reset_rope(State &s)
{
    for (int i = 0; i < NN; ++i) {
        s.x[i] = s.ox[i] = float(17 + 62.0 * i / 32);
        s.y[i] = s.oy[i] = float(26 + std::sin(PI * i / 32) * 7);
    }
    s.n = 0;
}
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.cycle = -1; reset_rope(s);
    for (int i = 0; i < NN; ++i) s.rail_sag[i] = std::sin(PI * i / 32) * 1.2;
    const uint32_t sky[] = {0x1a2a5a,0x3a4a8a,0x7a6aa0,0xd08a8a,0xf0b07a};
    const uint32_t rock[] = {0x1a1010,0x2e1c16,0x4a2c20,0x6a3e2a,0x8a5638};
    gradient(s.palette, 8, sky, 5); gradient(s.palette + 10, 5, rock, 5);
    s.palette[8] = 0x4a3a6a; s.palette[9] = 0x5a4a7a;
    const uint32_t tail[] = {0x1a4a6a,0x2a6a8a,0x8ac8e0,0x5a3a1e,0x8a5a2e,0xb07a40,
        0xc8a878,0xe8d0a0,0xe04a3a,0x2a2a3a,0xf0c8a0,0x3a5a8a,0x3a5a2a,0x5a7a34};
    std::memcpy(s.palette + 15, tail, sizeof tail);
    double ridge[W];
    for (int x = 0; x < W; ++x) ridge[x] = 15 + fbm(x * .05, 2, 3, 9) * 6;
    for (int y = 0; y < H; ++y) {
        const int wy = y * 2 + 1;
        const double left = 18 + std::fmax(0, (y - 13) * .12) + fbm(y * .3, 1, 2, 3) * 3;
        const double right = 78 - std::fmax(0, (y - 13) * .12) - fbm(y * .3, 5, 2, 4) * 3;
        for (int x = 0; x < W; ++x) {
            uint32_t ch; int color;
            if (wy >= 26 && (x < left || x > right)) {
                const double n = fbm(x * .2, y * .4, 2, 6);
                ch = wy < 28 ? 0x2580 : n > .55 ? 0x2593 : n > .4 ? 0x2592 : 0x2588;
                color = wy < 28 ? 27 + (x & 1) : 10 + int(std::fmin(4, std::floor(n * 4 + (y - 13) / 30.0 * 2)));
            } else if (y >= H - 3) {
                ch = (x + y) % 3 ? 0x2248 : '~'; color = 15 + (y == H - 3 ? 2 : (x + y) & 1);
            } else if (wy > 34) {
                const double n = fbm(x * .15, y * .3, 2, 12);
                ch = n > .55 ? 0x2592 : 0x2593; color = 10 + (n > .6 ? 1 : 0);
            } else if (wy > ridge[x] + 14) {
                ch = wy > 28 ? 0x2593 : 0x2588; color = wy > 26 ? 8 : 9;
            } else {
                ch = (x * 3 + y) % 4 ? 0x2591 : 0x2592;
                color = int(std::fmin(7, std::floor(double(y) / (H * .6) * 8)));
            }
            put(s.background, x, y, ch, s.palette[color]);
        }
    }
}
void step(State &s)
{
    const double tt = s.n * DT, position = clamp((tt - 1) / 11.5) * 32;
    const int j = int(std::floor(position)); const double f = position - j;
    const double load = tt > 1 && tt < 12.5 ? 55 + 30 * std::abs(std::sin(tt * 7.5)) : 0;
    // JS arithmetic is double between Float32Array writes. Retain it here.
    for (int i = 1; i < NN - 1; ++i) {
        double ay = 40;
        if (i == j) ay += load * (1 - f); else if (i == j + 1) ay += load * f;
        const double vx = (double(s.x[i]) - s.ox[i]) * .993, vy = (double(s.y[i]) - s.oy[i]) * .993;
        s.ox[i] = s.x[i]; s.oy[i] = s.y[i];
        s.x[i] = float(s.x[i] + vx); s.y[i] = float(s.y[i] + vy + ay * DT * DT);
    }
    for (int it = 0; it < 24; ++it) for (int i = 0; i < NN - 1; ++i) {
        // Single-precision M33 hot loop, same in-place order and pinned ends.
        const float dx = s.x[i + 1] - s.x[i], dy = s.y[i + 1] - s.y[i];
        float d = std::sqrt(dx * dx + dy * dy);
        if (!d) d = 1e-6f;
        const float k = (d - float(REST)) / d * .5f;
        if (i > 0) { s.x[i] += dx * k; s.y[i] += dy * k; }
        if (i + 1 < NN - 1) { s.x[i + 1] -= dx * k; s.y[i + 1] -= dy * k; }
    }
    ++s.n;
}
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const int cycle = int(std::floor(t / 14)); const double tt = t - cycle * 14;
    const int want = int(std::floor(tt / DT));
    if (cycle != s.cycle || want < s.n) { s.cycle = cycle; reset_rope(s); }
    while (s.n < want) step(s);
    std::memcpy(s.cells, s.background, sizeof s.cells);
    double rail[NN];
    for (int i = 0; i < NN; ++i) rail[i] = (s.y[i] - 7.0 + s.rail_sag[i]) / 2;
    for (int i = 0; i < NN - 1; ++i) {
        line(s.cells, s.x[i], rail[i], s.x[i + 1], rail[i + 1], 0x2500, s.palette[21]);
        if (i % 2 == 0) line(s.cells, s.x[i], s.y[i] / 2.0 - .5, s.x[i], rail[i] + .5, 0x2502, s.palette[21]);
    }
    for (int side = 0; side < 2; ++side) for (int k = 0; k < 4; ++k)
        put(s.cells, side ? 79 : 17, 13 - k, 0x2588, s.palette[18]);
    for (int i = 0; i < NN - 1; ++i) {
        const double sx = (double(s.x[i]) + s.x[i + 1]) / 2, sy = (double(s.y[i]) + s.y[i + 1]) / 2;
        const uint32_t ch = std::fmod(sy, 2) < 1 ? 0x2580 : 0x2584;
        put(s.cells, s.x[i], s.y[i] / 2.0, ch, s.palette[i % 3 == 0 ? 20 : 19]);
        put(s.cells, sx, sy / 2, ch, s.palette[19]);
    }
    const double position = clamp((tt - 1) / 11.5) * 32;
    const int j = int(std::fmin(31, std::floor(position))); const double f = position - j;
    const double hx = s.x[j] + (double(s.x[j + 1]) - s.x[j]) * f;
    const double hy = (s.y[j] + (double(s.y[j + 1]) - s.y[j]) * f) / 2;
    const int fx = int(std::floor(hx + .5)), fy = int(std::floor(hy));
    const bool walking = tt > 1 && tt < 12.5; const int ph = int(std::floor(tt * 7.5 / PI)) & 1;
    if (tt < 13.2) {
        put(s.cells, fx, fy - 3, 0x25cf, s.palette[25]);
        put(s.cells, fx, fy - 2, 0x2588, s.palette[23]); put(s.cells, fx - 1, fy - 2, 0x2590, s.palette[24]);
        put(s.cells, fx + 1, fy - 2, walking ? (ph ? '\\' : '/') : 0x2502, s.palette[25]);
        const uint32_t legs[] = {walking && ph ? uint32_t('/') : uint32_t(' '), walking ? (ph ? uint32_t(' ') : 0x2502u) : 0x2551u,
                                 walking && ph ? uint32_t('\\') : uint32_t(' ')};
        for (int k = 0; k < 3; ++k) put(s.cells, fx - 1 + k, fy - 1, legs[k], s.palette[26]);
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_ripple_pond = {
    "ripple-pond", sizeof(pond_bridge::pond::State), pond_bridge::pond::reset, pond_bridge::pond::render};
extern "C" const iscreen_scene_program_t iscreen_scene_rope_bridge = {
    "rope-bridge", sizeof(pond_bridge::bridge::State), pond_bridge::bridge::reset, pond_bridge::bridge::render};
