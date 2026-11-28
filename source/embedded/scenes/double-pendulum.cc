/* Native port of library/pieces/double-pendulum.js and library/lib/kit.js.
 * Live double-precision RK4, with the original Float32 trail ring. All mutable
 * storage is bounded and caller-owned; no precomputed trajectories or frames.
 *
 * MIT License
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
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
#include <cstdio>
#include <cstring>

namespace {
constexpr int cols = 72, rows = 34, trail_size = 900;
constexpr double dt = 1.0 / 240, grav = 9.81, pi = 3.141592653589793;
constexpr double px = cols / 2.0, py = rows / 2.0 - 1, unit = 7.6;
constexpr iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
constexpr uint32_t grid_colors[] = {0x12141e, 0x1c2030, 0x2a3046};
constexpr uint32_t bob_colors[] = {0xff9a3a, 0xffd27a, 0xff5a6a, 0xffb0b8};
constexpr uint32_t trail_stops[] = {
    0xffffff, 0xa8f0ff, 0x5ac8ff, 0x4a8aff, 0x8a6aff, 0xb04ad8, 0x7a3aa0
};
struct Point { double x, y; };
struct Dynamics { double v[4]; };
// A tip lies within two rod lengths of the pivot. Thus the largest possible
// separation between endpoints is at most (4 * unit * 2) * sqrt(2) < 87 cells.
constexpr int max_segment_points = 87;
struct Segment {
    uint16_t cells[max_segment_points];
    uint8_t count;
};
struct State {
    iscreen_scene_cell_t cells[cols * rows], background[cols * rows];
    float hx[trail_size], hy[trail_size];
    Segment segments[trail_size];
    Dynamics dynamics;
    uint32_t trail_colors[14];
    float ink_full, ink_dark, ink_medium, ink_light, ink_rod;
    int n;
};

int round_js(double value) { return int(std::floor(value + 0.5)); }

void put_ink(State &s, double x, double y, float ink, uint32_t color)
{
    // kit.Grid.set floors even negative coordinates, rather than truncating.
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    if (ix >= 0 && ix < cols && iy >= 0 && iy < rows)
        s.cells[ix + iy * cols] = {color, ink};
}

void put(State &s, int x, int y, uint32_t glyph, uint32_t color)
{
    put_ink(s, x, y, iscreen_scene_ink(glyph), glyph == ' ' ? ISCREEN_SCENE_EMPTY : color);
}

void restart(State &s)
{
    s.dynamics = {{2.35, 2.75, 0, 0}};
    s.n = 0;
    // JS reset() does not clear the history arrays on a period rewind.
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    std::memset(s.hx, 0, sizeof(s.hx));
    std::memset(s.hy, 0, sizeof(s.hy));
    // In particular hx[0]/hy[0] initially represent the pivot, not the tip.
    for (int i = 0; i < 14; ++i) {
        const double t = (double(i) / 13) * 6;
        const int j = int(std::fmin(5.0, std::floor(t)));
        const double f = t - j;
        uint32_t color = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (trail_stops[j] >> shift) & 255;
            const int b = (trail_stops[j + 1] >> shift) & 255;
            color |= uint32_t(round_js(a + (b - a) * f)) << shift;
        }
        s.trail_colors[i] = color;
    }
    s.ink_full = iscreen_scene_ink(0x2588);
    s.ink_dark = iscreen_scene_ink(0x2593);
    s.ink_medium = iscreen_scene_ink(0x2592);
    s.ink_light = iscreen_scene_ink(0x2591);
    s.ink_rod = iscreen_scene_ink(0x2022);
    const float grid_coverage[] = {
        iscreen_scene_ink(0xb7), iscreen_scene_ink(0x2502),
        iscreen_scene_ink(0x2500), iscreen_scene_ink(0x253c),
    };
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        const bool gx = (x - 36) % 6 == 0, gy = (y - 16) % 3 == 0;
        s.background[x + y * cols] = {grid_colors[gx && gy ? 2 : gx || gy ? 1 : 0], grid_coverage[gx + 2 * gy]};
    }
    restart(s);
}

// Retain the standard ARM ABI. GCC 10.3's interprocedural register
// promotion of the returned Dynamics clobbered a live pointer on BK7258.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa))
#endif
void deriv(const Dynamics &s, Dynamics &out)
{
    const double a1 = s.v[0], a2 = s.v[1], w1 = s.v[2], w2 = s.v[3];
    const double d = a1 - a2, den = 3 - std::cos(2 * d);
    const double sd = std::sin(d), cd = std::cos(d);
    // Retain JS operation grouping: chaotic motion magnifies numeric changes.
    const double dw1 = (-grav * 3 * std::sin(a1) - grav * std::sin(a1 - 2 * a2)
                        - 2 * sd * (w2 * w2 + w1 * w1 * cd)) / den;
    const double dw2 = (2 * sd * (w1 * w1 * 2 + grav * 2 * std::cos(a1)
                        + w2 * w2 * cd)) / den;
    out = {{w1, w2, dw1, dw2}};
}

Point screen(double x, double y) { return {px + x * unit * 2, py + y * unit}; }

void step(State &s)
{
    Dynamics &v = s.dynamics;
    Dynamics k1, k2, k3, k4, next;
    deriv(v, k1);
    for (int i = 0; i < 4; ++i) next.v[i] = v.v[i] + (k1.v[i] * dt) / 2;
    deriv(next, k2);
    for (int i = 0; i < 4; ++i) next.v[i] = v.v[i] + (k2.v[i] * dt) / 2;
    deriv(next, k3);
    for (int i = 0; i < 4; ++i) next.v[i] = v.v[i] + k3.v[i] * dt;
    deriv(next, k4);
    for (int i = 0; i < 4; ++i)
        v.v[i] += (dt / 6) * (k1.v[i] + 2 * k2.v[i] + 2 * k3.v[i] + k4.v[i]);
    ++s.n;
    const int at = s.n % trail_size, before = (s.n - 1) % trail_size;
    s.hx[at] = float(std::sin(v.v[0]) + std::sin(v.v[1]));
    s.hy[at] = float(std::cos(v.v[0]) + std::cos(v.v[1]));
    const Point a = screen(s.hx[before], s.hy[before]), b = screen(s.hx[at], s.hy[at]);
    const double dx = b.x - a.x, dy = b.y - a.y;
    const int steps = dx * dx + 4 * dy * dy <= 1 ? 1 : int(std::ceil(std::hypot(dx, 2 * dy)));
    Segment &segment = s.segments[at];
    segment.count = 0;
    for (int j = 0; j < steps; ++j) {
        // Each axis stays within two rod lengths of the pivot, inside the grid.
        const int cell = int(a.x + dx * j / steps) + int(a.y + dy * j / steps) * cols;
        if (!segment.count || segment.cells[segment.count - 1] != cell)
            segment.cells[segment.count++] = uint16_t(cell);
    }
}

void rod(State &s, Point a, Point b)
{
    const int steps = int(std::ceil(std::hypot(b.x - a.x, (b.y - a.y) * 2) * 1.5));
    for (int j = 0; j <= steps; ++j)
        put_ink(s, a.x + ((b.x - a.x) * j) / steps,
                   a.y + ((b.y - a.y) * j) / steps, s.ink_rod, 0xc8d0e0);
}

void bob(State &s, Point p, int color)
{
    const int x = round_js(p.x) - 2, y = round_js(p.y - 0.5);
    for (int j = 0; j < 2; ++j) {
        put(s, x, y + j, j ? 0x2580 : 0x2584, bob_colors[color]);
        put(s, x + 1, y + j, 0x2588, bob_colors[color]);
        put(s, x + 2, y + j, 0x2588, bob_colors[color]);
        put(s, x + 3, y + j, j ? 0x2580 : 0x2584, bob_colors[color]);
    }
    put(s, x + 1, y, 0x2588, bob_colors[color + 1]);
}

int text(State &s, int x, const char *label)
{
    for (; *label; ++label) put(s, x++, 0, (unsigned char)*label, 0x8b949e);
    return x;
}

int angle_label(State &s, int x, double angle)
{
    const double degrees = std::fmod(std::fmod((angle * 180) / pi, 360.0) + 540, 360.0) - 180;
    // JS toFixed(0) rounds ties away from zero and keeps a minus on values
    // between -0.5 and 0. snprintf("%.0f") would use ties-to-even instead.
    char digits[12], padded[16];
    std::snprintf(digits, sizeof(digits), "%s%d", degrees < 0 ? "-" : "",
                  int(std::floor(std::fabs(degrees) + 0.5)));
    std::snprintf(padded, sizeof(padded), "%4s", digits);
    x = text(s, x, padded);
    put(s, x++, 0, 0xb0, 0x8b949e);
    return x;
}

bool render(void *memory, uint32_t time_us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double local = std::fmod(double(time_us) / 1000000.0, 24.0);
    const int want = int(std::floor(local / dt));
    if (want < s.n) restart(s);
    while (s.n < want) step(s);

    std::memcpy(s.cells, s.background, sizeof s.cells);
    const int len = s.n < trail_size - 1 ? s.n : trail_size - 1;
    for (int k = len; k >= 1; --k) {
        const Segment &segment = s.segments[(s.n - k + 1) % trail_size];
        const float ink = k < 108 ? s.ink_full : k < 270 ? s.ink_dark
                                              : k < 540 ? s.ink_medium : s.ink_light;
        const uint32_t color = s.trail_colors[k * 14 / trail_size];
        for (int j = 0; j < segment.count; ++j) s.cells[segment.cells[j]] = {color, ink};
    }
    const double x1 = std::sin(s.dynamics.v[0]), y1 = std::cos(s.dynamics.v[0]);
    const Point a = screen(x1, y1);
    const Point b = screen(x1 + std::sin(s.dynamics.v[1]), y1 + std::cos(s.dynamics.v[1]));
    rod(s, {px, py}, a);
    rod(s, a, b);
    bob(s, a, 0);
    bob(s, b, 2);
    put(s, 35, 16, 0x2590, 0xffffff);
    put(s, 36, 16, 0x2588, 0xffffff);
    put(s, 37, 16, 0x258c, 0xffffff);
    int x = text(s, 1, " a1 ");
    x = angle_label(s, x, s.dynamics.v[0]);
    x = text(s, x, "  a2 ");
    x = angle_label(s, x, s.dynamics.v[1]);
    text(s, x, " ");
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
} // namespace

extern "C" const iscreen_scene_program_t iscreen_scene_double_pendulum = {
    "double-pendulum", sizeof(State), reset, render
};
