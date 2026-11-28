/* Native port of library/pieces/moonlit-sea.js.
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
#include "pilot-scene-native.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int COLS = 96, ROWS = 36, HORIZON = 20;
constexpr double MOON_X = COLS * 0.66, MOON_Y = ROWS * 0.25, MOON_RADIUS = 6.5;
constexpr uint32_t PALETTE[] = {
    0x0e1838, 0x15234a, 0x1d2e5c, 0x24396e, 0x314981, 0x3d5a95, 0x4a6aa8, 0x5f7eb7, 0x7592c7, 0x8aa6d6,
    0x071226, 0x0b1c3a, 0x0e264f, 0x123063, 0x1b3e75, 0x234c88, 0x2c5a9a, 0x416dab, 0x5680bb, 0x6b93cc,
    0xf7e7a8, 0xfaedbb, 0xfcf2cd, 0xfff8e0, 0xdfe8ff,
};
constexpr iscreen_scene_tone_t TONE = {COLS, ROWS, false, 0, 0, 0, -1, 0, 0};

struct Star {
    uint16_t cell;
    float phase;
};

struct State {
    iscreen_scene_cell_t cells[COLS * ROWS];
    Star stars[55];
    float lighting[COLS * ROWS]; // sky glow above the horizon, reflection beam below it
    uint8_t moon[COLS * HORIZON];
    float shade[4], star_ink[2];
};

// mulberry32, matching kit.js and preserving its order of draws.
double random_next(uint32_t &seed)
{
    seed += 0x6d2b79f5u;
    uint32_t t = (seed ^ (seed >> 15)) * (seed | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return double(t ^ (t >> 14)) / 4294967296.0;
}

void reset(void *ptr)
{
    State &s = *static_cast<State *>(ptr);
    constexpr uint32_t shades[] = {0x2591, 0x2592, 0x2593, 0x2588};
    for (int i = 0; i < 4; ++i) s.shade[i] = iscreen_scene_ink(shades[i]);
    s.star_ink[0] = iscreen_scene_ink(0xb7);
    s.star_ink[1] = iscreen_scene_ink('*');
    uint32_t seed = 7;
    for (Star &star : s.stars) {
        const int x = int(random_next(seed) * COLS);
        const int y = int(random_next(seed) * (HORIZON - 6));
        star = {uint16_t(x + y * COLS), float(random_next(seed) * 6.28)};
    }
    for (int y = 0; y < ROWS; ++y) {
        for (int x = 0; x < COLS; ++x) {
            const int cell = x + y * COLS;
            const double dx = x - MOON_X, dy = y - MOON_Y;
            if (y >= HORIZON) {
                const double depth = double(y - HORIZON) / (ROWS - HORIZON);
                const double beam = dx / (4 + depth * 12);
                s.lighting[cell] = float(std::exp(-beam * beam));
                continue;
            }
            const double glow = std::exp(-std::hypot(dx / 2, dy) / 9);
            s.lighting[cell] = float(0.25 + double(y) / HORIZON * 0.35 + glow * 0.5);
            const double radius = std::hypot(dx / MOON_RADIUS, dy / (MOON_RADIUS * 0.5));
            s.moon[cell] = 0;
            if (radius < 1) {
                const bool crater = pilot::fbm(x * 0.4, y * 0.8, 2, 0) > 0.62;
                const int palette = 20 + std::min(3, int(std::floor((1 - radius) * 4 - (crater ? 1 : 0))));
                s.moon[cell] = uint8_t((palette << 1) | crater);
            }
        }
    }
}

void paint_shade(State &s, int cell, float value, int palette_offset)
{
    const float v = std::max(0.0f, std::min(1.0f, value));
    s.cells[cell] = {PALETTE[palette_offset + std::min(9, int(v * 10))], s.shade[std::min(3, int(v * 4))]};
}

bool render(void *ptr, uint32_t time_us, uint8_t *grid)
{
    State &s = *static_cast<State *>(ptr);
    const float t = time_us / 1000000.0f;
    const float cloud_offset = t * 0.04f;
    for (int y = 0; y < HORIZON; ++y) {
        for (int x = 0; x < COLS; ++x) {
            const int cell = x + y * COLS;
            const float nx = x * 0.035f + cloud_offset, ny = y * 0.16f;
            const float cloud = (8 * pilot::noise_fast(nx, ny, 0) + 4 * pilot::noise_fast(nx * 2, ny * 2, 17) +
                                 2 * pilot::noise_fast(nx * 4, ny * 4, 34) + pilot::noise_fast(nx * 8, ny * 8, 51)) / 15;
            paint_shade(s, cell, s.lighting[cell] + (cloud - 0.5f) * 0.6f, 0);
        }
    }
    for (const Star &star : s.stars) {
        const float twinkle = std::sin(t * 1.6f + star.phase);
        if (twinkle > 0) s.cells[star.cell] = {PALETTE[24], s.star_ink[twinkle > 0.75f]};
    }
    for (int cell = 0; cell < COLS * HORIZON; ++cell) {
        const unsigned moon = s.moon[cell];
        if (moon) s.cells[cell] = {PALETTE[moon >> 1], s.shade[3 - (moon & 1)]};
    }

    constexpr float STEP_COS = 0.825335615f, STEP_SIN = 0.564642473f; // cos(0.6), sin(0.6)
    for (int y = HORIZON; y < ROWS; ++y) {
        const float depth = float(y - HORIZON) / (ROWS - HORIZON);
        const float phase = t * 2.6f + y * 1.3f;
        float sine = std::sin(phase), cosine = std::cos(phase);
        for (int x = 0; x < COLS; ++x) {
            const int cell = x + y * COLS;
            const float wave = pilot::fbm3_fast(x * 0.07f - t * 0.3f, y * 0.6f + t * 0.1f, 0);
            const float glint = s.lighting[cell] * (0.55f + 0.45f * sine) * (wave > 0.45f ? 1.0f : 0.4f);
            const float next_sine = sine * STEP_COS + cosine * STEP_SIN;
            cosine = cosine * STEP_COS - sine * STEP_SIN;
            sine = next_sine;
            if (glint > 0.5f) {
                const bool strong = glint > 0.78f;
                s.cells[cell] = {PALETTE[strong ? 23 : 21], s.shade[strong ? 3 : 2]};
            } else {
                paint_shade(s, cell, 0.55f - depth * 0.35f + (wave - 0.5f) * 0.9f, 10);
            }
        }
    }
    iscreen_scene_halftone(s.cells, &TONE, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_moonlit_sea = {
    "moonlit-sea", sizeof(State), reset, render
};
