/* Native port of ASCII Magic's fern-fractal.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int cols = 90, rows = 38, ground = rows - 3;
constexpr uint32_t palette[] = {
    0x030c09, 0x05130e, 0x081a13, 0x0b2118, 0x0f291d, 0x133122, 0x183928, 0x1e422f, 0x254c36, 0x2c563e,
    0x1e6a22, 0x267926, 0x2d8729, 0x39952d, 0x45a331, 0x55b035, 0x67be3b, 0x7bcb43, 0x92d750, 0xa9e25f, 0xc0ed77, 0xd8f890,
    0x2a4a16, 0x4a6a1e, 0x7a8a2a, 0x0c0a06, 0x1e160c, 0x2f2312, 0x3f3119, 0x4e4020,
};
enum Glyph { light, medium, dark, vertical, horizontal, rising, falling, comma, seed, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, '|', '-', '/', '\\', ',', '\''};
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    iscreen_scene_cell_t floor_cells[(rows - ground - 1) * cols];
    float ink[glyph_count];
    int8_t ground_ink[cols];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    for (int x = 0; x < cols; ++x) {
        s.ground_ink[x] = pilot::noise(x * 0.8, 9, 3) > 0.45 ?
            (pilot::noise(x, 2, 0) > 0.5 ? comma : seed) : -1;
        for (int y = ground + 1; y < rows; ++y) {
            const double n = pilot::noise(x * 0.6, y, 2);
            s.floor_cells[(y - ground - 1) * cols + x] = {palette[25 + std::min(4, int(n * 5))],
                                                           s.ink[n > 0.6 ? dark : medium]};
        }
    }
}

void put(State &s, double x, double y, Glyph ink, int color)
{
    const int column = pilot::roundjs(x * 2), row = pilot::roundjs(ground - y);
    if (column >= 0 && column < cols && row >= 0 && row < rows)
        s.cells[row * cols + column] = {palette[color], s.ink[ink]};
}

Glyph direction(double c, double s)
{
    if (fabs(c) < 0.38) return vertical;
    if (fabs(s) < 0.33) return horizontal;
    return c * s > 0 ? rising : falling;
}

void draw_leaflet(State &s, double x, double y, double angle, double length,
                  double curl, int side, double growth, double tip_boost)
{
    const int steps = std::max(3, int(length * 1.6));
    const float step = float(length / steps);
    const float breadth = float(std::min(1.4, length * 0.22));
    const float fraction = 1.0f / steps;
    const float turn = float(side * curl * 4 / steps);
    const float base_luma = float(0.35 + tip_boost * 0.35 + (1 - growth) * 0.3);
    float px = float(x), py = float(y), heading = float(angle);
    const auto paint = [&](float wx, float wy, Glyph glyph, int shade) {
        const float column = wx * 2 + .5f, row = ground - wy + .5f;
        if (column >= 0 && column < cols && row >= 0 && row < rows)
            s.cells[int(row) * cols + int(column)] = {palette[shade], s.ink[glyph]};
    };
    for (int i = 0; i < steps; ++i) {
        const float u = i * fraction;
        heading += turn * (u * u * u);
        const float c = cosf(heading), sy = sinf(heading);
        px += c * step;
        py += sy * step;
        const float width = (1 - u) * breadth;
        const float tip = i * 5 > steps * 4 && curl > 1 ? .3f : 0;
        const int shade = 10 + std::min(11, int((base_luma + (1 - u) * .15f + tip) * 12));
        const Glyph glyph = fabsf(c) < .38f ? vertical : fabsf(sy) < .33f ? horizontal : c * sy > 0 ? rising : falling;
        paint(px, py, glyph, shade);
        if (width <= .25f) continue;
        for (int q = 1; q <= int(ceilf(width * 2)); ++q) {
            const float distance = q * .5f;
            if (distance > width + .2f) break;
            const Glyph ink = distance < width * .6f ? dark : medium;
            const float cross = distance * .6f, along = distance * .25f;
            paint(px - sy * cross + c * along, py + c * cross + sy * along, ink, shade);
            paint(px + sy * cross + c * along, py - c * cross + sy * along, ink, shade);
        }
    }
}

void draw_frond(State &s, double t, double x, double angle, double mature_length, int lag, int side)
{
    const double phase = fmod(t + 7 + lag, 15);
    const double unfurled = 1 - phase / 9;
    const double growth = phase < 9 ? 1 - unfurled * unfurled : phase < 13 ? 1 : 1 - (phase - 13) / 2;
    const double length = mature_length * (0.2 + 0.8 * growth);
    const double curl = 9 * pow(1 - growth, 1.3) + 0.5;
    angle += sin(t * 0.9 + lag) * 0.05;
    const int steps = std::max(3, int(length * 1.9));
    const double step = length / steps;
    double y = 0;
    int alternation = 1;
    for (int i = 0; i < steps; ++i) {
        const double u = double(i) / steps;
        angle += side * curl * (u * u * u) * 4 * step / length;
        const double c = cos(angle), sy = sin(angle);
        x += c * step;
        y += sy * step;
        put(s, x, y, direction(c, sy), u > 0.7 ? 24 : 23);
        if (u <= 0.06 || u >= 0.97 || i % 2 != 0) continue;
        alternation = -alternation;
        const double leaflet = length * 0.46 * std::min(1.0, 0.45 + u * 2.2) * pow(1 - u, 0.9);
        if (leaflet > 0.6)
            draw_leaflet(s, x, y, angle + alternation * 1.3, leaflet, curl * 0.9, -side, growth, u);
    }
}

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const float drift = float(t * 0.04);
    for (int y = 0; y <= ground; ++y) {
        const float gradient = 0.25f + (1.0f - float(y) / rows) * 0.3f;
        const bool shafts = pilot::fbm(y * 0.2, t * 0.1, 2, 6) > 0.6;
        for (int x = 0; x < cols; ++x) {
            auto &cell = s.cells[y * cols + x];
            if (shafts && (x + y * 3) % 5 == 0) {
                cell = {palette[7], s.ink[rising]};
            } else {
                const float n = pilot::fbm3_fast(x * 0.05f + drift, y * 0.1f, 4);
                const float value = gradient + (n - 0.4f) * 0.9f;
                const int shade = std::max(0, std::min(9, int(value * 10)));
                cell = {palette[shade], s.ink[value > 0.6f ? dark : value > 0.4f ? medium : light]};
            }
        }
    }
    draw_frond(s, t, 23, 1.6, 31, 0, 1);
    draw_frond(s, t, 9, 1.85, 21, 5, 1);
    draw_frond(s, t, 36, 1.3, 22, 10, -1);
    memcpy(s.cells + (ground + 1) * cols, s.floor_cells, sizeof s.floor_cells);
    for (int x = 0; x < cols; ++x) if (s.ground_ink[x] >= 0)
        s.cells[ground * cols + x] = {palette[22], s.ink[s.ground_ink[x]]};
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_fern_fractal = {
    "fern-fractal", sizeof(State), reset, render,
};
