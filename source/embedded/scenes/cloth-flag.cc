/* Native port of ASCII Magic's cloth-flag.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>

namespace {
constexpr int cols = 92, rows = 32, pole_x = 12, top = 4, width = 66, height = 17;
constexpr int samples_x = width * 2, samples_y = height * 2;
constexpr uint32_t palette[] = {
    0x2a5aa8, 0x3166b4, 0x3871c1, 0x457fcb, 0x538dd4, 0x659cdc, 0x7aace4, 0x90bceb, 0xa8ccf1, 0xc0dcf6,
    0xa8c4e4, 0xcadcf0, 0xe7f0f9, 0xffffff, 0x060c24, 0x0b1439, 0x101d4e, 0x172867, 0x203681, 0x2b469a,
    0x415eb3, 0x5a78cc, 0x6a7080, 0x858b99, 0x9fa5b2, 0xb7bdc8, 0xced3dc, 0xe2e6ed, 0xf0f3f6, 0xffffff,
    0x6a4a0a, 0x8b640c, 0xad7d0d, 0xc89718, 0xe0af26, 0xf2c740, 0xf9db70, 0xfff0a0, 0x5a5e68,
    0xa8acb6, 0xe6e8ee, 0x1e4a1a, 0x2e6a24, 0x4a8a34,
};
enum Glyph { light, medium, dark, full, lower, right, left, lower_left, lower_right, disc, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, 0x2588, 0x2584, 0x2590, 0x258c, 0x2597, 0x2596, 0x25cf};
struct Horizontal {
    float rate[2], sin_phase[2], cos_phase[2];
};
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    float depth[cols * rows];
    float ink[glyph_count];
    Horizontal cloth_x[samples_x + 1];
    uint8_t pattern[samples_y + 1][samples_x + 1];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int k = 0; k < glyph_count; ++k) s.ink[k] = iscreen_scene_ink(glyphs[k]);
    for (int i = 0; i <= samples_x; ++i) {
        const double u = double(i) / samples_x;
        auto &h = s.cloth_x[i];
        h.rate[0] = float(u * (2.6 + 1.2 * u));
        h.rate[1] = float((u + 0.01) * (2.6 + 1.2 * (u + 0.01)));
        h.sin_phase[0] = float(sin(u * 9.5)); h.cos_phase[0] = float(cos(u * 9.5));
        h.sin_phase[1] = float(sin(u * 17)); h.cos_phase[1] = float(cos(u * 17));
        for (int j = 0; j <= samples_y; ++j) {
            const double v = double(j) / samples_y;
            const double diagonal = fabs((v - 0.5) - (u - 0.5) * (double(height) / width) * -2.2);
            const double ring = hypot((u - 0.2) * width, (v - 0.5) * height * 2) / (height * 0.55);
            s.pattern[j][i] = uint8_t(ring > 0.62 && ring < 0.95 ? 30 : diagonal < 0.15 && ring > 0.95 ? 22 : 14);
        }
    }
}

void put(State &s, int x, int y, Glyph glyph, int color)
{
    s.cells[y * cols + x] = {palette[color], s.ink[glyph]};
}

float cloud_field(float x, float y)
{
    return (pilot::noise_fast(x, y, 3) * 8 + pilot::noise_fast(x * 2, y * 2, 20) * 4 +
            pilot::noise_fast(x * 4, y * 4, 37) * 2 + pilot::noise_fast(x * 8, y * 8, 54)) * (1.0f / 15.0f);
}

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const float offset = float(t * 0.5);
    std::fill_n(s.depth, cols * rows, -INFINITY);
    for (int y = 0; y < rows - 3; ++y) {
        const double sky_shade = double(y) / rows * 0.9 + 0.05;
        const Glyph sky_ink = sky_shade > 0.5 ? medium : light;
        const int sky_color = std::min(9, int(sky_shade * 10));
        for (int x = 0; x < cols; ++x) {
            const float cloud = cloud_field(x * 0.05f - offset, y * 0.16f);
            if (cloud > 0.6f) put(s, x, y, cloud > 0.7f ? dark : medium, 10 + std::min(3, int((cloud - 0.6f) * 20)));
            else put(s, x, y, sky_ink, sky_color);
        }
    }
    for (int y = rows - 3; y < rows; ++y) for (int x = 0; x < cols; ++x)
        put(s, x, y, y == rows - 3 ? lower : full, 41 + rows - 1 - y);
    for (int y = top - 1; y < rows - 3; ++y) {
        put(s, pole_x - 1, y, right, 40);
        put(s, pole_x, y, left, 38);
    }
    put(s, pole_x - 1, top - 2, lower, 36);
    put(s, pole_x, top - 2, lower, 36);
    put(s, pole_x - 1, top - 3, lower_left, 37);
    put(s, pole_x, top - 3, lower_right, 37);
    const float wind = float(sin(t * 0.7));
    const float gust = 0.8f + 0.25f * wind;
    const float reach = width * (0.94f - 0.03f * fabsf(wind));
    for (int j = 0; j <= samples_y; ++j) {
        const double v = double(j) / samples_y;
        const double phase_a = -t * 6.2 + v * 1.2, phase_b = -t * 9.1 + v * 3.1;
        const float sine_a = float(sin(phase_a)), cosine_a = float(cos(phase_a));
        const float sine_b = float(sin(phase_b)), cosine_b = float(cos(phase_b));
        // The finite-difference normal evaluates the same waves at u + 0.01.
        const float sine_a2 = float(sin(phase_a + 0.095)), cosine_a2 = float(cos(phase_a + 0.095));
        const float sine_b2 = float(sin(phase_b + 0.17)), cosine_b2 = float(cos(phase_b + 0.17));
        for (int i = 0; i <= samples_x; ++i) {
            const float u = float(i) / samples_x;
            const auto &h = s.cloth_x[i];
            const float a = h.sin_phase[0] * cosine_a + h.cos_phase[0] * sine_a;
            const float b = h.sin_phase[1] * cosine_b + h.cos_phase[1] * sine_b;
            const float z = h.rate[0] * gust * (a * 0.75f + b * 0.25f);
            const float a2 = h.sin_phase[0] * cosine_a2 + h.cos_phase[0] * sine_a2;
            const float b2 = h.sin_phase[1] * cosine_b2 + h.cos_phase[1] * sine_b2;
            const float z2 = h.rate[1] * gust * (a2 * 0.75f + b2 * 0.25f);
            const int x = int(pole_x + 1 + u * reach - fabsf(z) * 0.35f);
            const int y = int(top + float(v) * height + z * 0.22f + u * u * 1.6f);
            const int at = y * cols + x;
            if (z <= s.depth[at]) continue;
            s.depth[at] = z;
            const float shade = std::max(0.22f, std::min(1.0f, 0.6f - (z2 - z) * 4.5f + z * 0.03f));
            const int ink = shade > 0.5f ? full : shade > 0.32f ? dark : medium;
            s.cells[at] = {palette[s.pattern[j][i] + std::min(7, int(shade * 8))], s.ink[ink]};
        }
    }
    put(s, pole_x + 1, top, disc, 39);
    put(s, pole_x + 1, top + height, disc, 39);
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_cloth_flag = {
    "cloth-flag", sizeof(State), reset, render,
};
