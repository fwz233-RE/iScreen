/* Native port of ASCII Magic's jelly-bounce.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "iscreen_scene.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int cols = 80, rows = 30, vertices = 28, floor_y = rows * 2 - 7;
constexpr double dt = 1.0 / 240, period = 9, pi = 3.14159265358979323846, radius = 10;
constexpr double area0 = pi * radius * radius;
constexpr double hops[][3] = {{3.2, -48, 14}, {5.4, -58, -18}, {7.4, -42, 6}};
constexpr uint32_t palette[] = {
    0x0a4a2a, 0x106c35, 0x188e40, 0x26ae4b, 0x44ca5d, 0x78e278, 0xaef49e, 0xe0ffd0,
    0x06301a, 0x0a4022, 0xffffff, 0x0a0a10, 0x1a1430, 0x261c42, 0x342656,
    0x2a2034, 0x3a2c44, 0x4a3a56, 0x5e4c6a, 0x0e0a16, 0x16101e,
};
enum Glyph { light, medium, dark, full, dot, disc, bullet, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, 0x2588, 0xb7, 0x25cf, 0x2022};
struct State {
    iscreen_scene_cell_t background[cols * rows], cells[cols * rows];
    float x[vertices], y[vertices], vx[vertices], vy[vertices];
    float ink[glyph_count];
    int cycle, steps, hop;
    double spring_length;
};

double signed_area2(const State &s)
{
    double sum = 0;
    for (int i = 0; i < vertices; ++i) {
        const int j = (i + 1) % vertices;
        sum += double(s.x[i]) * s.y[j] - double(s.x[j]) * s.y[i];
    }
    return sum;
}

void reset_body(State &s)
{
    for (int i = 0; i < vertices; ++i) {
        const double angle = double(i) / vertices * (2 * pi);
        s.x[i] = float(cols * 0.3 + std::cos(angle) * radius);
        s.y[i] = float(12 + std::sin(angle) * radius);
        s.vx[i] = 14;
        s.vy[i] = 0;
    }
    if (signed_area2(s) < 0) {
        std::reverse(s.x, s.x + vertices);
        std::reverse(s.y, s.y + vertices);
    }
    s.steps = s.hop = 0;
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.cycle = -1;
    s.steps = s.hop = 0;
    s.spring_length = 2 * radius * std::sin(pi / vertices);
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        auto &cell = s.background[y * cols + x];
        if (y * 2 >= floor_y + 1) {
            const int depth = y * 2 - floor_y;
            const int tile = (int(std::floor((x - cols * 0.5) / (2 + depth * 0.8) + 100)) + y) & 1;
            cell = {palette[15 + std::min(3, (depth >> 2) + tile)], s.ink[tile ? dark : medium]};
        } else {
            const bool brick = y % 2 == 0 || (x + (y & 2 ? 3 : 0)) % 6 == 0;
            const int shade = brick ? 1 + ((x * 7 + y) % 5 == 0) : 0;
            cell = {palette[12 + shade], s.ink[brick ? light : dot]};
        }
    }
}

void step(State &s)
{
    if (s.hop < 3 && s.steps * dt >= hops[s.hop][0]) {
        const auto &impulse = hops[s.hop++];
        for (int i = 0; i < vertices; ++i) {
            s.vy[i] = float(s.vy[i] + impulse[1]);
            s.vx[i] = float(s.vx[i] + impulse[2]);
        }
    }
    const double pressure = 3200 * (area0 / (std::abs(signed_area2(s)) * 0.5) - 1);
    float fx[vertices] = {}, fy[vertices] = {};
    for (int i = 0; i < vertices; ++i) {
        const int j = (i + 1) % vertices;
        const double dx = double(s.x[j]) - s.x[i], dy = double(s.y[j]) - s.y[i];
        const double len = std::sqrt(dx * dx + dy * dy);
        const double length = len > 0 ? len : 1e-6;
        const double along = ((double(s.vx[j]) - s.vx[i]) * dx + (double(s.vy[j]) - s.vy[i]) * dy) / length;
        const double force = 1500 * (length - s.spring_length) + 8 * along;
        const double tx = force * dx / length, ty = force * dy / length;
        const double px = pressure * dy * 0.5, py = -pressure * dx * 0.5;
        // JavaScript stores each force update separately into Float32Array.
        fx[i] = float(fx[i] + tx); fy[i] = float(fy[i] + ty);
        fx[j] = float(fx[j] - tx); fy[j] = float(fy[j] - ty);
        fx[i] = float(fx[i] + px); fy[i] = float(fy[i] + py);
        fx[j] = float(fx[j] + px); fy[j] = float(fy[j] + py);
    }
    for (int i = 0; i < vertices; ++i) {
        s.vx[i] = float(double(s.vx[i]) + fx[i] * dt);
        s.vy[i] = float(double(s.vy[i]) + (double(fy[i]) + 70) * dt);
        s.vx[i] = float(s.vx[i] * 0.9995); s.vy[i] = float(s.vy[i] * 0.9995);
        s.x[i] = float(double(s.x[i]) + s.vx[i] * dt);
        s.y[i] = float(double(s.y[i]) + s.vy[i] * dt);
        if (s.y[i] > floor_y) {
            s.y[i] = floor_y;
            s.vy[i] = float(s.vy[i] * -0.2); s.vx[i] = float(s.vx[i] * 0.9);
        }
        if (s.x[i] < 1) { s.x[i] = 1; s.vx[i] = std::abs(s.vx[i]) * 0.5f; }
        if (s.x[i] > cols - 1) { s.x[i] = cols - 1; s.vx[i] = -std::abs(s.vx[i]) * 0.5f; }
    }
    ++s.steps;
}

int roundjs(double x) { return int(std::floor(x + 0.5)); }
void put(State &s, int x, int y, Glyph glyph, int shade)
{
    if (x >= 0 && x < cols && y >= 0 && y < rows) s.cells[y * cols + x] = {palette[shade], s.ink[glyph]};
}

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const int cycle = int(t / period), desired = int((t - cycle * period) / dt);
    if (cycle != s.cycle || desired < s.steps) {
        s.cycle = cycle;
        reset_body(s);
    }
    while (s.steps < desired) step(s);
    std::memcpy(s.cells, s.background, sizeof s.cells);
    double cx = 0, cy = 0;
    float x_min = s.x[0], x_max = s.x[0], y_min = s.y[0], y_max = s.y[0];
    for (int i = 0; i < vertices; ++i) {
        cx += s.x[i]; cy += s.y[i];
        x_min = std::min(x_min, s.x[i]); x_max = std::max(x_max, s.x[i]);
        y_min = std::min(y_min, s.y[i]); y_max = std::max(y_max, s.y[i]);
    }
    cx /= vertices; cy /= vertices;
    const double width = double(x_max) - x_min, height = double(y_max) - y_min;
    const double shadow = width * 0.55 * std::max(0.3, std::min(1.0, 1 - (floor_y - double(y_max)) / 40));
    for (int x = int(std::floor(cx - shadow)); x <= cx + shadow; ++x)
        put(s, x, floor_y / 2 + 1, dark, std::abs(x - cx) < shadow * 0.6 ? 19 : 20);
    for (int y = std::max(0, int(std::floor(y_min * 0.5))); y < rows && y <= std::floor(y_max * 0.5); ++y) {
        const double wy = y * 2 + 1;
        double intersections[vertices];
        int count = 0;
        for (int i = 0; i < vertices; ++i) {
            const int j = (i + 1) % vertices;
            if ((s.y[i] <= wy) != (s.y[j] <= wy))
                intersections[count++] = s.x[i] + ((wy - s.y[i]) / (double(s.y[j]) - s.y[i])) * (double(s.x[j]) - s.x[i]);
        }
        std::sort(intersections, intersections + count);
        const double v = (wy - cy) / (height * 0.5 + 0.1);
        for (int i = 0; i + 1 < count; i += 2) {
            const int left = roundjs(intersections[i]), right = roundjs(intersections[i + 1]);
            for (int x = left; x < right; ++x) {
                if (x == left || x == right - 1) { put(s, x, y, full, 9); continue; }
                const double u = (x + 0.5 - cx) / (width * 0.5 + 0.1);
                const double px = u + 0.42, py = v + 0.5;
                if (px * px + py * py < 0.18 * 0.18) { put(s, x, y, full, 7); continue; }
                const double shade = std::max(0.0, std::min(1.0, 0.7 - u * 0.35 - v * 0.45 - (u * u + v * v) * 0.25));
                put(s, x, y, shade > 0.55 ? dark : medium, std::min(6, int(shade * 7)));
            }
        }
    }
    const int ey = roundjs((cy - height * 0.12) * 0.5), ex = roundjs(cx);
    const int spread = std::max(2, roundjs(width * 0.16));
    const int look = s.vx[0] > 3 ? 1 : s.vx[0] < -3 ? -1 : 0;
    for (int sign = -1; sign <= 1; sign += 2) {
        put(s, ex + sign * spread, ey, disc, 10);
        put(s, ex + sign * spread + look, ey, bullet, 11);
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_jelly_bounce = {
    "jelly-bounce", sizeof(State), reset, render,
};
