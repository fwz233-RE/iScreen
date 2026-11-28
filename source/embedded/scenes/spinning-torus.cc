/* Native port of library/pieces/spinning-torus.js.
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
#include <limits>

namespace {
constexpr int COLS = 48, ROWS = 24;
constexpr int RING_SAMPLES = 79, TUBE_SAMPLES = 210;
constexpr float DISTANCE = 6.0f, MAJOR_RADIUS = 2.1f;
constexpr float SCALE = COLS * DISTANCE * 0.36f / (1.0f + MAJOR_RADIUS);
constexpr char RAMP[] = " .,-~:;=!*#$@";
constexpr int RAMP_LENGTH = sizeof RAMP - 1;
constexpr uint32_t INK = 0xe4e4e7;
constexpr iscreen_scene_tone_t TONE = {COLS, ROWS, false, 0, 0, 0, -1, 0, 0};

struct Angle {
    float cos, sin;
};

struct Direction {
    float x, y, z;
};

struct State {
    iscreen_scene_cell_t cells[COLS * ROWS];
    float depth[COLS * ROWS];
    Angle ring[RING_SAMPLES], tube[TUBE_SAMPLES];
    float coverage[RAMP_LENGTH];
};

void reset(void *ptr)
{
    State &s = *static_cast<State *>(ptr);
    double angle = 0;
    for (Angle &sample : s.ring) {
        sample = {float(std::cos(angle)), float(std::sin(angle))};
        angle += 0.08;
    }
    angle = 0;
    for (Angle &sample : s.tube) {
        sample = {float(std::cos(angle)), float(std::sin(angle))};
        angle += 0.03;
    }
    for (int i = 0; i < RAMP_LENGTH; ++i) s.coverage[i] = iscreen_scene_ink(RAMP[i]);
}

bool render(void *ptr, uint32_t time_us, uint8_t *grid)
{
    State &s = *static_cast<State *>(ptr);
    std::fill_n(s.cells, COLS * ROWS, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
    std::fill_n(s.depth, COLS * ROWS, -std::numeric_limits<float>::infinity());

    const double t = time_us / 1000000.0;
    const float ca = float(std::cos(t * 0.9)), sa = float(std::sin(t * 0.9));
    const float cb = float(std::cos(t * 0.45)), sb = float(std::sin(t * 0.45));
    const Direction axis = {-ca * sb, ca * cb, sa};
    // Rotate each tube direction once, then reuse it for all ring angles.
    Direction directions[TUBE_SAMPLES];
    for (int i = 0; i < TUBE_SAMPLES; ++i) {
        const Angle &sample = s.tube[i];
        directions[i] = {cb * sample.cos + sa * sb * sample.sin,
                         sb * sample.cos - sa * cb * sample.sin,
                         ca * sample.sin};
    }

    for (const Angle &sample : s.ring) {
        const float radius = MAJOR_RADIUS + sample.cos;
        const Direction offset = {sample.sin * axis.x, sample.sin * axis.y, sample.sin * axis.z};
        for (const Direction &d : directions) {
            const float inverse_depth = 1.0f / (DISTANCE + radius * d.z + offset.z);
            const float x = COLS * 0.5f + SCALE * inverse_depth * (radius * d.x + offset.x);
            const float y = ROWS * 0.5f - SCALE * 0.5f * inverse_depth * (radius * d.y + offset.y);
            if (x < 0 || x >= COLS || y < 0 || y >= ROWS) continue;
            const int cell = int(x) + int(y) * COLS;
            if (inverse_depth <= s.depth[cell]) continue;
            s.depth[cell] = inverse_depth;
            const float ny = sample.cos * d.y + offset.y;
            const float nz = sample.cos * d.z + offset.z;
            const float light = std::max(0.0f, ny * 0.7071f - nz * 0.7071f);
            const int shade = std::min(RAMP_LENGTH - 1, int((0.08f + light * 0.92f) * RAMP_LENGTH));
            s.cells[cell] = {INK, s.coverage[shade]};
        }
    }

    iscreen_scene_halftone(s.cells, &TONE, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_spinning_torus = {
    "spinning-torus", sizeof(State), reset, render
};
