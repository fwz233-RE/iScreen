/* Native port of library/pieces/lit-sphere.js.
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
#include <algorithm>
#include <cmath>

namespace {
constexpr int COLS = 60, ROWS = 30, CELLS = COLS * ROWS;
constexpr double CX = COLS / 2.0, CY = 13.5, RADIUS = 12.2;
constexpr double TAU = 6.28318530717958647692;
constexpr uint32_t PALETTE[] = {
    0x2a0608, 0x530f11, 0x7c171b, 0xa52627, 0xcd3833, 0xeb534a, 0xf58275, 0xffb0a0,
    0x2a2200, 0x534100, 0x7c6000, 0xa8830e, 0xd4a922, 0xf4c942, 0xf9dc79, 0xfff0b0,
    0x061428, 0x0c274b, 0x123a6e, 0x1c5497, 0x2772c3, 0x4091e4, 0x74b3f2, 0xa8d4ff,
    0x26262a, 0x4a4a4f, 0x6e6e74, 0x95959a, 0xbdbdc2, 0xdedee1, 0xeeeef0, 0xffffff,
    0x141418, 0x1e1e24,
};
constexpr iscreen_scene_tone_t TONE = {COLS, ROWS, false, 0, 0, 0, -1, 0, 0};

struct Surface {
    float longitude; // object-space longitude measured in sixth-turns
    uint16_t cell;
    uint8_t color, body_shade, edge_shade;
    bool polar;
};

struct State {
    iscreen_scene_cell_t cells[CELLS];
    Surface surface[CELLS];
    float body_ink[9], edge_ink[4];
    size_t surface_count;
};

void reset(void *ptr)
{
    State &s = *static_cast<State *>(ptr);
    std::fill_n(s.cells, CELLS, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
    constexpr char body[] = ".:-=+*#%@";
    constexpr uint32_t edges[] = {0x2591, 0x2592, 0x2593, 0x2588};
    for (int i = 0; i < 9; ++i) s.body_ink[i] = iscreen_scene_ink(body[i]);
    for (int i = 0; i < 4; ++i) s.edge_ink[i] = iscreen_scene_ink(edges[i]);
    constexpr double SHADOW_Y = CY + RADIUS + 1.6;
    const double light_length = std::sqrt(0.72 * 0.72 + 0.55 * 0.55 + 0.42 * 0.42);
    const double lx = -0.72 / light_length, ly = 0.55 / light_length, lz = -0.42 / light_length;
    const double ct = std::cos(0.42), st = std::sin(0.42);
    const double polar = std::sin(1.15);
    s.surface_count = 0;
    for (int y = 0; y < ROWS; ++y) {
        for (int x = 0; x < COLS; ++x) {
            const int cell = x + y * COLS;
            if (y >= int(std::floor(SHADOW_Y - 2))) {
                const double distance = std::hypot((x + 0.5 - CX - 3) / (RADIUS * 2 * 0.85), (y + 0.5 - SHADOW_Y) / 2.2);
                if (distance < 1) s.cells[cell] = {PALETTE[distance < 0.6 ? 33 : 32], s.edge_ink[distance < 0.6]};
            }
            const double nx = (x + 0.5 - CX) / (RADIUS * 2), ny = -(y + 0.5 - CY) / RADIUS;
            const double r2 = nx * nx + ny * ny;
            if (r2 >= 1) continue;
            const double nz = -std::sqrt(1 - r2);
            const double d = nx * lx + ny * ly + nz * lz;
            const double rz = 2 * d * nz - lz;
            const double spec = d > 0 && rz < 0 ? std::pow(-rz, 30) : 0;
            const double light = std::min(1.0, 0.24 + std::max(0.0, d) * (1 - 0.24) * 0.78 + spec * 0.9 * 0.6);
            const double px = nx * ct + ny * st, py = -nx * st + ny * ct;
            s.surface[s.surface_count++] = {
                float(std::atan2(nz, px) / TAU * 6), uint16_t(cell), uint8_t(std::min(7, int((0.08 + light * 0.92) * 8))),
                uint8_t(std::min(8, int((0.1 + light * 0.9) * 9))), uint8_t(std::min(3, int(light * 4))), std::abs(py) > polar,
            };
        }
    }
}

bool render(void *ptr, uint32_t time_us, uint8_t *grid)
{
    State &s = *static_cast<State *>(ptr);
    const float spin = float(time_us / 1000000.0 * 0.9 / TAU * 6);
    for (size_t i = 0; i < s.surface_count; ++i) {
        const Surface &p = s.surface[i];
        float position = p.longitude + spin;
        // The visible hemisphere starts at [-3, 0] sixth-turns. Over seven
        // seconds, a single wrap in either direction is sufficient.
        if (position < 0) position += 6;
        if (position >= 6) position -= 6;
        const int sector = int(position);
        const bool edge = !p.polar && std::abs(position - sector - 0.5f) > 0.47f;
        const int family = p.polar || edge ? 24 : sector % 3 * 8;
        s.cells[p.cell] = {PALETTE[family + p.color], edge ? s.edge_ink[p.edge_shade] : s.body_ink[p.body_shade]};
    }
    iscreen_scene_halftone(s.cells, &TONE, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_lit_sphere = {
    "lit-sphere", sizeof(State), reset, render
};
