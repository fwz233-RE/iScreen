/* Native port of ASCII Magic's tesseract.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "iscreen_scene.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int cols = 60, rows = 30;
constexpr uint32_t palette[] = {
    0x38e1ff, 0x4ec5ff, 0x64a8ff, 0x7a8cff, 0x937cff, 0xab6cff,
    0xc45cff, 0xd85bf2, 0xeb5be5, 0xff5ad8, 0xffffff, 0x2f5a7a, 0x6a3a7a,
};
struct Point {
    double x, y, depth, fourth_axis;
};
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    float depth[cols * rows];
    float horizontal, vertical, descending, rising, vertex;
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.horizontal = iscreen_scene_ink(0x2500);
    s.vertical = iscreen_scene_ink(0x2502);
    s.descending = iscreen_scene_ink(0x2572);
    s.rising = iscreen_scene_ink(0x2571);
    s.vertex = iscreen_scene_ink(0x25cf);
}

int fourth_axis_color(double w)
{
    return std::max(0, std::min(9, int(std::floor((w + 1.75) / 3.5 * 9 + 0.5))));
}

void put(State &s, double x, double y, double z, float ink, int color)
{
    if (x < 0 || x >= cols || y < 0 || y >= rows) return;
    const int index = int(y) * cols + int(x);
    if (z <= s.depth[index]) return;
    s.depth[index] = float(z);
    s.cells[index] = {palette[color], ink};
}

void draw_edge(State &s, const Point &a, const Point &b)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double dz = b.depth - a.depth, dw = b.fourth_axis - a.fourth_axis;
    const double direction = std::atan2(dy * 2, dx);
    const float ink = std::abs(std::sin(direction)) < 0.38 ? s.horizontal :
                      std::abs(std::cos(direction)) < 0.38 ? s.vertical :
                      (dx > 0) == (dy > 0) ? s.descending : s.rising;
    const int steps = std::max(1, int(std::ceil(std::max(std::abs(dx), std::abs(dy)) * 1.5)));
    for (int i = 0; i <= steps; ++i) {
        const double along = double(i) / steps;
        const double z = a.depth + dz * along, w = a.fourth_axis + dw * along;
        const int color = z < 0.985 ? (w < 0 ? 11 : 12) : fourth_axis_color(w);
        put(s, a.x + dx * along, a.y + dy * along, z, ink, color);
    }
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    std::fill_n(s.cells, cols * rows, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
    std::fill_n(s.depth, cols * rows, -INFINITY);
    const double t = us / 1000000.0;
    const double a = t * 0.55, b = t * 0.31, yaw = t * 0.22 + 0.5;
    const double sin_a = std::sin(a), cos_a = std::cos(a);
    const double sin_b = std::sin(b), cos_b = std::cos(b);
    const double sin_yaw = std::sin(yaw), cos_yaw = std::cos(yaw);
    const double sin_pitch = std::sin(0.38), cos_pitch = std::cos(0.38);
    Point vertices[16];
    for (int i = 0; i < 16; ++i) {
        const int x = i & 1 ? 1 : -1, y = i & 2 ? 1 : -1;
        const int z = i & 4 ? 1 : -1, w = i & 8 ? 1 : -1;
        const double x1 = x * cos_a - w * sin_a, w1 = x * sin_a + w * cos_a;
        const double z1 = z * cos_b - w1 * sin_b, w2 = z * sin_b + w1 * cos_b;
        const double k4 = 2.6 / (3.2 - w2);
        const double vx = (x1 * k4) * cos_yaw + (z1 * k4) * sin_yaw;
        const double rz = -(x1 * k4) * sin_yaw + (z1 * k4) * cos_yaw;
        const double vy = (y * k4) * cos_pitch - rz * sin_pitch;
        const double vz = (y * k4) * sin_pitch + rz * cos_pitch;
        const double k = 6 / (vz + 6);
        vertices[i] = {cols * 0.5 + vx * k * 13.5, rows * 0.5 - vy * k * 13.5 * 0.5, k, w2};
    }
    for (int i = 0; i < 16; ++i) for (int bit = 0; bit < 4; ++bit) {
        const int j = i ^ (1 << bit);
        if (j > i) draw_edge(s, vertices[i], vertices[j]);
    }
    for (const Point &v : vertices) {
        put(s, v.x, v.y, v.depth + 0.05, s.vertex,
            v.fourth_axis > 0 ? 10 : fourth_axis_color(v.fourth_axis));
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_tesseract = {
    "tesseract", sizeof(State), reset, render,
};
