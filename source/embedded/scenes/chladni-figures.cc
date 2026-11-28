/* Native port of ASCII Magic's chladni-figures.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>
#include <cstdio>

namespace {
constexpr int cols = 84, rows = 36, grains = 2600, modes = 8;
constexpr int plate_x = 2, plate_y = 2, plate_w = 64, plate_h = 32, panel_x = 69;
constexpr double pi = 3.14159265358979323846;
constexpr int mode[modes][2] = {{1, 2}, {1, 3}, {2, 3}, {1, 4}, {2, 5}, {3, 4}, {1, 5}, {3, 5}};
constexpr uint32_t palette[] = {
    0x06070c, 0x0c0e18, 0x121624, 0x141a26, 0x1c2434, 0x263044, 0x303c54, 0x4a5468, 0x8a96ac,
    0x6a5a3a, 0x8d7a4f, 0xaf9964, 0xcab37d, 0xdfca96, 0xeeddae, 0xf8ebc9, 0xfff8e4, 0x5a6478, 0xc8d0e0, 0x7ee787,
};
#include "chladni-figures.inc"
struct Grain { int16_t x, y; };
struct Point { float x, y; };
struct State {
    Grain target[modes][grains];
    Point origin[grains], shake_x[grains], shake_y[grains];
    iscreen_scene_cell_t cells[rows * cols];
    float vibration[plate_h][plate_w];
    float light, medium, dark, full;
    uint8_t density[plate_h][plate_w];
    char label[9], frequency[9];
    int active;
    bool ready;
};

float random(uint32_t &seed)
{
    seed += UINT32_C(0x6d2b79f5);
    uint32_t bits = (seed ^ (seed >> 15)) * (seed | 1U);
    bits ^= bits + (bits ^ (bits >> 7)) * (bits | 61U);
    return float(double(bits ^ (bits >> 14)) * (2.0 / 4294967296.0) - 1);
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.active = -1;
    s.light = iscreen_scene_ink(0x2591);
    s.medium = iscreen_scene_ink(0x2592);
    s.dark = iscreen_scene_ink(0x2593);
    s.full = iscreen_scene_ink(0x2588);
    // Four signed 14-bit coordinates occupy seven bytes. Decode pairs directly
    // without unaligned loads, solver iterations, trig tables or a bit reservoir.
    // Bake integration: round each existing int16 coordinate / 4, mask to 14
    // bits, and pack LSB-first in the existing mode/grain/x/y order. Keep scale
    // 32000; 12/13-bit candidates exceed the 3% full-replay error budget.
    static_assert(grains % 2 == 0, "Packed targets require grain pairs");
    static_assert(sizeof chladni_targets_packed == modes * grains * 7 / 2,
                  "Packed target dimensions changed");
    const auto coordinate = [](unsigned value) {
        const int signed_value = int(value ^ 8192U) - 8192;
        return int16_t(signed_value * 4);
    };
    const uint8_t *next = chladni_targets_packed;
    for (auto &targets : s.target) for (int i = 0; i < grains; i += 2, next += 7) {
        targets[i].x = coordinate(next[0] | (unsigned(next[1] & 63) << 8));
        targets[i].y = coordinate((next[1] >> 6) | (unsigned(next[2]) << 2) |
                                  (unsigned(next[3] & 15) << 10));
        targets[i + 1].x = coordinate((next[3] >> 4) | (unsigned(next[4]) << 4) |
                                      (unsigned(next[5] & 3) << 12));
        targets[i + 1].y = coordinate((next[5] >> 2) | (unsigned(next[6]) << 6));
    }
    s.ready = true;
    const auto prepare_jitter = [](Point (&table)[grains], double step) {
        const float step_cos = float(cos(step)), step_sin = float(sin(step));
        float cosine = 1, sine = 0;
        for (int i = 0; i < grains; ++i) {
            if (i % 64 == 0) {
                cosine = float(cos(i * step));
                sine = float(sin(i * step));
            }
            table[i] = {cosine, sine};
            const float next_cosine = cosine * step_cos - sine * step_sin;
            sine = sine * step_cos + cosine * step_sin;
            cosine = next_cosine;
        }
    };
    prepare_jitter(s.shake_x, 1.7);
    prepare_jitter(s.shake_y, 2.3);
}

void select_mode(State &s, int index)
{
    s.active = index;
    const int n = mode[index][0], m = mode[index][1];
    // Mulberry32 advances its state once per draw. Each source grain consumes
    // two origin draws and two draws for the baked destination's jitter.
    uint32_t seed = 7U + uint32_t(index * grains * 4) * UINT32_C(0x6d2b79f5);
    for (Point &point : s.origin) {
        point.x = random(seed);
        point.y = random(seed);
        seed += UINT32_C(0xda56f3ea);
    }
    double along_n[plate_w], along_m[plate_w];
    for (int x = 0; x < plate_w; ++x) {
        const double u = ((x + 0.5) / plate_w) * 2 - 1;
        along_n[x] = cos(n * pi * u);
        along_m[x] = cos(m * pi * u);
    }
    for (int y = 0; y < plate_h; ++y) {
        const double v = ((y + 0.5) / plate_h) * 2 - 1;
        const double cross_n = cos(n * pi * v), cross_m = cos(m * pi * v);
        for (int x = 0; x < plate_w; ++x)
            s.vibration[y][x] = float(fabs(along_n[x] * cross_m - along_m[x] * cross_n) * 0.5);
    }
    std::snprintf(s.label, sizeof s.label, "%d,%d", n, m);
    const int hz = pilot::roundjs(110.0 * (n * n + m * m) / 8);
    std::snprintf(s.frequency, sizeof s.frequency, "%d Hz", hz);
}

void put(State &s, int x, int y, uint32_t glyph, int color)
{
    s.cells[y * cols + x] = {palette[color], iscreen_scene_ink(glyph)};
}

void text(State &s, int x, int y, const char *value, int color, int padded = 0)
{
    const int length = int(strlen(value));
    for (int i = 0; i < std::max(length, padded); ++i) {
        if (i < length) put(s, x + i, y, uint8_t(value[i]), color);
        else s.cells[y * cols + x + i] = {ISCREEN_SCENE_EMPTY, 0};
    }
}

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    if (!s.ready) return false;
    const double t = us / 1000000.0;
    const int index = int(t / 6) % modes;
    if (index != s.active) select_mode(s, index);
    const double phase = fmod(t, 6) / 6;
    const bool scattered = phase < 0.15, shaking = phase < 0.75;
    const int current = (index + modes - (scattered ? 1 : 0)) % modes;
    const float travel = float(scattered ? phase / 0.15 : pilot::clamp((phase - 0.15) / 0.55));
    const float rest = 1 - travel;
    const float ease = 1 - rest * rest * rest;
    const float jitter = float(scattered ? 0.06 : 0.03 * (1 - pilot::clamp((phase - 0.15) / 0.55)));
    const float target_mix = (scattered ? 1 - ease : ease) / nodal_target_scale;
    const float origin_mix = scattered ? ease : 1 - ease;
    const float shake_sx = float(sin(t * 31)) * jitter, shake_cx = float(cos(t * 31)) * jitter;
    const float shake_sy = float(sin(t * 27)) * jitter, shake_cy = float(cos(t * 27)) * jitter;
    memset(s.density, 0, sizeof s.density);
    for (int i = 0; i < grains; ++i) {
        const Grain sample = s.target[current][i];
        const Point start = s.origin[i];
        const Point dx = s.shake_x[i], dy = s.shake_y[i];
        const float x = 1 + start.x * origin_mix + sample.x * target_mix + dx.x * shake_sx + dx.y * shake_cx;
        const float y = 1 + start.y * origin_mix + sample.y * target_mix + dy.x * shake_cy - dy.y * shake_sy;
        if (x < 0 || y < 0 || x >= 2 || y >= 2) continue;
        uint8_t &count = s.density[int(y * (plate_h / 2))][int(x * (plate_w / 2))];
        if (count < UINT8_MAX) ++count;
    }
    float shimmer[plate_w];
    for (int x = 0; x < plate_w; ++x) {
        const double u = ((x + 0.5) / plate_w) * 2 - 1;
        shimmer[x] = shaking ? float(fabs(sin(t * 40 + u * 3)) * 0.6) : 0;
    }
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        auto &cell = s.cells[y * cols + x];
        const int row = y - plate_y, column = x - plate_x;
        if (row < 0 || row >= plate_h || column < 0 || column >= plate_w) {
            cell = {palette[(x + y) % 3 == 0], s.light};
        } else if (const unsigned count = s.density[row][column]) {
            cell = {palette[9 + std::min(7U, 2 + count)], count > 3 ? s.full : count > 1 ? s.dark : s.medium};
        } else {
            const int shade = std::min(3, int(1 + s.vibration[row][column] * (0.5f + shimmer[column]) * 3));
            cell = {palette[3 + shade], s.light};
        }
    }
    constexpr int left = plate_x - 1, right = plate_x + plate_w;
    constexpr int top = plate_y - 1, bottom = plate_y + plate_h;
    for (int x = left + 1; x < right; ++x) { put(s, x, top, 0x2501, 8); put(s, x, bottom, 0x2501, 8); }
    for (int y = top + 1; y < bottom; ++y) { put(s, left, y, 0x2503, 8); put(s, right, y, 0x2503, 8); }
    put(s, left, top, 0x250f, 8); put(s, right, top, 0x2513, 8);
    put(s, left, bottom, 0x2517, 8); put(s, right, bottom, 0x251b, 8);
    text(s, panel_x, 3, "MODE", 17);
    text(s, panel_x, 4, s.label, 18, 8);
    text(s, panel_x, 7, "FREQ", 17);
    text(s, panel_x, 8, s.frequency, 18, 8);
    text(s, panel_x, 11, "AMP", 17);
    const int bars = pilot::roundjs((shaking ? 0.6 + 0.4 * fabs(sin(t * 9)) : 0.15) * 10);
    for (int x = 0; x < 10; ++x) put(s, panel_x + x, 12, x < bars ? 0x2588 : 0x2591, x < bars ? 19 : 17);
    for (int x = 0; x < modes; ++x) put(s, panel_x + x, 15, x == index ? 0x25cf : 0x25cb, x == index ? 18 : 17);
    for (int x = 0; x < 12; ++x) {
        const int row = 19 + pilot::roundjs(sin(x * (mode[index][0] + mode[index][1]) * 0.25 + t * 12) * (shaking ? 2 : 0.5));
        put(s, panel_x + x, row, 0x2022, 19);
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_chladni_figures = {
    "chladni-figures", sizeof(State), reset, render,
};
