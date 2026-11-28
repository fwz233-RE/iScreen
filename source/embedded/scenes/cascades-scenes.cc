/* Native ports of rainforest-falls-mist and terraced-lakes-falls.
 * Immutable paintings only are baked; water, mist, plants and wildlife move live.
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

namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;

namespace rainforest {
#include "rainforest-falls-mist.inc"
struct State {
    MaskedPainting painting;
    // The rainforest canvas truncates coordinates, unlike scene.js Canvas.
    float mist_shape[32][110];
    float fall_x[W][2];
    float ring_cos[120], ring_sin[120];
};
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.painting.reset_background_mask(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout, base_layer_deflate, sizeof base_layer_deflate);
    for (int y = 64; y < 96; ++y) for (int x = 40; x < 150; ++x) {
        const double dx = (x - 94) / 54.0, dy = (y - 82) / 16.0;
        s.mist_shape[y - 64][x - 40] = float((1 - dx * dx - dy * dy) * .9);
    }
    for (int x = 0; x < W; ++x) {
        s.fall_x[x][0] = float(x * .6);
        s.fall_x[x][1] = float(x * .3);
    }
    for (int j = 0; j < 120; ++j) {
        const double angle = PI * (j / 119.0);
        s.ring_cos[j] = float(cos(angle));
        s.ring_sin[j] = float(sin(angle) * .25);
    }
}
void put(MaskedPainting &f, double x, double y, Color c) { f.put(int(x), int(y), c); }

// Reuse the lattice interpolation down each row instead of hashing four
// corners per pixel per octave. All inner interpolation runs on the M33 FPU.
struct MistRow {
    float lattice[3][35];
    int first[3];
    void prepare(double t, int y)
    {
        double start = 40.0 / 14 - t * .25, end = 149.0 / 14 - t * .25;
        double yy = y / 6.0 + t * .15;
        for (int octave = 0; octave < 3; ++octave) {
            const int iy = int(floor(yy));
            float v = float(yy - iy); v *= v * (3 - 2 * v);
            first[octave] = int(floor(start));
            const int last = int(floor(end)) + 1, seed = 3 + octave * 17;
            for (int x = first[octave]; x <= last; ++x) {
                const float a = float(noise_hash(x, iy, seed)) * (1.0f / 4294967296.0f);
                const float b = float(noise_hash(x, iy + 1, seed)) * (1.0f / 4294967296.0f);
                lattice[octave][x - first[octave]] = a + (b - a) * v;
            }
            start *= 2; end *= 2; yy *= 2;
        }
    }
};
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    MaskedPainting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    const Color white = color(0xbcdcd8), pale = color(0xa8d0cc);
    const Color wash = color(0x88b8b4), dark = color(0x6a9c98);
    for (int y = 20; y <= 84; ++y) {
        const int left = int(floor(84 - (y - 20) * .1));
        const int right = int(floor(104 + (y - 20) * .1));
        const float ny = float(y * .16 - t * (2.6 + (y - 20) / 64.0 * 1.5));
        const float ny2 = float(y * .07 - t * 1.8);
        for (int x = left; x <= right; ++x) {
            const float n = noise_fast(s.fall_x[x][0], ny, 5) * .65f +
                            noise_fast(s.fall_x[x][1], ny2, 6) * .35f;
            const bool edge = x == left || x == right;
            f.put(x, y, edge && n < .5f ? dark : n > .62f ? white : n > .45f ? pale : n > .3f ? wash : dark);
        }
        if (y == 20) for (int x = left - 1; x <= right + 1; ++x) f.put(x, y, white);
    }
    for (int k = 0; k < 4; ++k) {
        const float radius = float(fmod(t * 5 + k * 11, 44) + 12);
        const float alpha = .8f * (1 - radius * (1.0f / 56));
        for (int j = 0; j < 120; ++j) {
            const int x = int(94 + s.ring_cos[j] * radius);
            const int y = int(85 + s.ring_sin[j] * radius);
            const int cell = y * W + x;
            if (f.layer[cell] == 3 && alpha > 0) f.add_cell(cell, dark, alpha);
        }
    }
    int columns[110][3];
    float weights[110][3];
    for (int x = 40; x < 150; ++x) {
        double xx = x / 14.0 - t * .25;
        for (int octave = 0; octave < 3; ++octave) {
            const int ix = int(floor(xx));
            const float u = float(xx - ix);
            columns[x - 40][octave] = ix;
            weights[x - 40][octave] = u * u * (3 - 2 * u);
            xx *= 2;
        }
    }
    MistRow row;
    for (int y = 64; y < 96; ++y) {
        row.prepare(t, y);
        for (int x = 40; x < 150; ++x) {
            const float shape = s.mist_shape[y - 64][x - 40];
            if (shape <= 0) continue;
            float value = 0;
            for (int octave = 0; octave < 3; ++octave) {
                const int column = columns[x - 40][octave] - row.first[octave];
                const float *v = &row.lattice[octave][column];
                value += (4 >> octave) * (v[0] + (v[1] - v[0]) * weights[x - 40][octave]);
            }
            const float alpha = float(clamp((value * (1.0f / 7) - .3f) * 2.6f)) * shape;
            if (alpha > .03f) f.add_cell(y * W + x, pale, alpha);
        }
    }
    const double bx = fmod(t * 9, W + 60) - 30;
    const double birds[][3] = {{0, 9, 0}, {9, 13, 1.7}, {-10, 15, .8}};
    const Color bird = color(0x1e2a20);
    for (int i = 0; i < 3; ++i) {
        const int x = roundjs(bx + birds[i][0]);
        const int y = roundjs(birds[i][1] + sin(t * 1.4 + birds[i][2]) * 1.5);
        const bool up = sin(t * 10 + birds[i][2]) > 0;
        const Color c = color(i == 1 ? 0xf0c040 : 0xd84a2a);
        f.put(x, y, c); f.put(x + 1, y, c);
        f.put(x - 1, y - (up ? 1 : -1), bird); f.put(x + 2, y - (up ? 1 : -1), bird);
        f.put(x - 2, y - (up ? 2 : 0), bird); f.put(x + 3, y - (up ? 2 : 0), bird);
    }
    const double ferns[][4] = {{2, -1.35, 44, 0}, {6, -.95, 52, 1}, {12, -.6, 50, 2}, {20, -.3, 40, 3},
        {190, -1.8, 44, 4}, {186, -2.2, 52, 5}, {180, -2.55, 48, 6}, {172, -2.85, 38, 7}};
    for (const auto &fern : ferns) {
        const float phase = float(t * 1.1 + fern[3] * 1.3);
        const float angle_base = float(fern[1]) + sinf(phase) * .12f;
        const float bend = fern[1] < -PI / 2 ? -1.3f : 1.3f;
        float x = float(fern[0]), y = 112;
        const int len = int(fern[2]);
        const float inv_length = 1.0f / len;
        for (int j = 0; j < len; ++j) {
            const float u = j * inv_length;
            const float angle = angle_base + u * u * bend + sinf(phase + j * .08f) * .2f * u;
            const float dx = cosf(angle), dy = sinf(angle);
            x += dx; y += dy;
            put(f, x, y, bird);
            if (j % 3) continue;
            const int leaf = roundjs((1 - double(j) / len) * 5 + 1);
            for (int k = 1; k <= leaf; ++k) {
                const Color c = k > leaf - 2 ? color(0x2a3a2a) : bird;
                put(f, x - dy * k + dx * k * .6f, y + dx * k + dy * k * .6f, c);
                put(f, x + dy * k + dx * k * .6f, y - dx * k + dy * k * .6f, c);
            }
        }
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true, grid);
    return true;
}
}

namespace terraced {
#include "terraced-lakes-falls.inc"
struct State {
    Painting painting;
    uint8_t layer[N];
    float phase_sin[W], phase_cos[W];
    double leaf_x[40], leaf_y[40], leaf_speed[40];
};
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.painting.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    for (int x = 0; x < W; ++x) {
        const double raw = sin(x * 91.7) * 4375.5;
        const double phase = (raw - floor(raw)) * 16.5;
        s.phase_sin[x] = float(sin(phase)); s.phase_cos[x] = float(cos(phase));
    }
    for (int i = 0; i < 40; ++i) {
        const double a = sin(i * 12.9898 + 3) * 43758.5453;
        const double b = sin(i * 78.233 + 3) * 12543.123;
        s.leaf_y[i] = (a - floor(a)) * H;
        s.leaf_x[i] = (b - floor(b)) * W;
        s.leaf_speed[i] = 4 * (.6 + (b - floor(b)) * .8);
    }
}
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    const int falls[][3] = {{6,3,0},{18,6,2},{33,2,5},{42,8,0},{60,4,4},{72,2,1},{82,10,0},
        {100,3,6},{110,6,1},{126,2,3},{136,9,0},{154,4,5},{166,6,2},{182,3,0}};
    const Color white = color(0xffffff), blue = color(0xa9d8dc), foam = color(0xeef8f8);
    constexpr float step_sin = .522687229f, step_cos = .852524522f;
    for (const auto &fall : falls) {
        const int y0 = 41 + fall[2];
        const double phase = (y0 - t * 20) * .55;
        const float ts = float(sin(phase)), tc = float(cos(phase));
        float sine[10], cosine[10];
        for (int k = 0; k < fall[1]; ++k) {
            const int x = fall[0] + k;
            sine[k] = ts * s.phase_cos[x] + tc * s.phase_sin[x];
            cosine[k] = tc * s.phase_cos[x] - ts * s.phase_sin[x];
        }
        for (int y = y0; y < 61; ++y) for (int k = 0; k < fall[1]; ++k) {
            const int cell = y * W + fall[0] + k;
            if (s.layer[cell] == 5) f.add_cell(cell, sine[k] > .1f ? white : blue, .85f);
            const float next = sine[k] * step_cos + cosine[k] * step_sin;
            cosine[k] = cosine[k] * step_cos - sine[k] * step_sin; sine[k] = next;
        }
    }
    for (const auto &fall : falls) for (int k = -1; k < fall[1] + 2; ++k) {
        f.add(fall[0] + k, 61 + roundjs(sin(t * 6 + k) * .6), white, .8, s.layer, 3, true);
        f.add(fall[0] + k, 62, foam, .5, s.layer, 3, true);
    }
    const int boardwalk[][2] = {{0,92},{62,84},{120,96},{192,88}};
    const uint32_t bodies[] = {0xe86a4a,0x3a6aa8,0xf2c84a,0xffffff};
    for (int i = 0; i < 4; ++i) {
        const double p = fmod(t / 40 + i * .09, 1), segment = p * 3;
        const int j = int(floor(segment));
        const double x = lerp(boardwalk[j][0], boardwalk[j + 1][0], segment - j);
        const double y = lerp(boardwalk[j][1], boardwalk[j + 1][1], segment - j) - 1;
        const Color body = color(bodies[i]), legs = color(0x2a1c18);
        const int step = int(floor(t * 3 + i)) % 2;
        f.put(x, y - 3, color(0xe8c8a0)); f.put(x, y - 2, body); f.put(x, y - 1, body);
        f.put(x - step, y, legs); f.put(x + 1 - step, y, legs);
    }
    for (int i = 0; i < 2; ++i) {
        const double x = fmod(t * 1.6 + i * 70, W + 20) - 10;
        const int y = 102 + i * 3;
        const Color duck = color(0x3a6a4a);
        f.rect(x, y - 1, x + 3, y + 1, duck);
        f.put(x + 3, y - 2, duck); f.put(x + 4, y - 2, color(0xf2c84a));
        for (int k = 1; k < 7; ++k) f.add(x - k, y + 1 + k % 2, foam, .5 * (1 - k / 7.0), s.layer, 3, true);
    }
    const Color leaf = color(0xf0a068);
    for (int i = 0; i < 40; ++i) {
        const double y = fmod(s.leaf_y[i] + t * s.leaf_speed[i], H + 4) - 2;
        const double x = fmod(fmod(s.leaf_x[i] + sin(t * .8 + i) * 3, W) + W, W);
        f.add(x, y, leaf, 1);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_rainforest_falls_mist = {
    "rainforest-falls-mist", sizeof(rainforest::State), rainforest::reset, rainforest::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_terraced_lakes_falls = {
    "terraced-lakes-falls", sizeof(terraced::State), terraced::reset, terraced::render
};
