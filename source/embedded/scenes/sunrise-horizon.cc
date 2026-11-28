/* Native port of ASCII Magic's sunrise-horizon.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>

namespace {
constexpr int cols = 96, rows = 34, horizon = 21, center = 48;
constexpr double tau = 6.28318530717958647692;
constexpr uint32_t sky[7][5] = {
    {0x04061a, 0x06081d, 0x070920, 0x090b23, 0x0a0c26},
    {0x141238, 0x1e143d, 0x271641, 0x311846, 0x3a1a4a},
    {0x2c2a64, 0x492e62, 0x66325f, 0x83365d, 0xa03a5a},
    {0x3e4c94, 0x6b587e, 0x976367, 0xc46f51, 0xf07a3a},
    {0x3a6ab4, 0x6b7c9f, 0x9d8d8a, 0xce9f75, 0xffb060},
    {0x3a82cc, 0x6998c1, 0x97adb6, 0xc6c3ab, 0xf4d8a0},
    {0x3a8ad8, 0x5fa1df, 0x85b8e6, 0xaacfed, 0xcfe6f4},
};
constexpr uint32_t sea[7][3] = {
    {0x05081a, 0x040613, 0x02040c}, {0x1a1430, 0x120f26, 0x0a0a1c},
    {0x4a2a4a, 0x32213d, 0x1a1830}, {0x6a4050, 0x47384d, 0x24304a},
    {0x4a6a8a, 0x345477, 0x1e3e64}, {0x2e6a9a, 0x245a8a, 0x1a4a7a},
    {0x1e5a90, 0x1a5288, 0x164a80},
};
constexpr uint32_t sunlight[] = {0xff7a2a, 0xffb04a, 0xffe08a, 0xfff8dc};
constexpr float bayer[2][2] = {{0, 0.5f}, {0.75f, 0.25f}};
enum Glyph { light, medium, dark, full, star, dot, equal, dash, wave, tilde, upper, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, 0x2588, '*', 0xb7, '=', '-', 0x2248, '~', 0x2580};
struct Star { int x, y; double phase; };
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    float ink[glyph_count];
    Star stars[60];
    float sun_x2[cols];
    float reflection[rows - horizon - 1][cols];
    float sin_x[cols], cos_x[cols];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    uint32_t rng = 8;
    const auto next = [&]() {
        rng += UINT32_C(0x6d2b79f5);
        uint32_t bits = (rng ^ (rng >> 15)) * (rng | 1U);
        bits ^= bits + (bits ^ (bits >> 7)) * (bits | 61U);
        return double(bits ^ (bits >> 14)) * (1.0 / 4294967296.0);
    };
    for (auto &point : s.stars) point = {int(next() * cols), int(next() * 15), next() * tau};
    for (int x = 0; x < cols; ++x) {
        const double dx = (x - center) * 0.5;
        s.sun_x2[x] = float(dx * dx);
        s.sin_x[x] = float(sin(x * 0.7));
        s.cos_x[x] = float(cos(x * 0.7));
        for (int y = horizon + 1; y < rows; ++y) {
            const double depth = double(y - horizon) / (rows - horizon);
            const double u = (x - center) / (3 + depth * 9);
            s.reflection[y - horizon - 1][x] = float(exp(-u * u));
        }
    }
}

int shade_band(float shade, int max_band)
{
    return std::min(max_band, std::max(0, int(shade)));
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const double phase = fmod(t + 26 * 0.2, 26) / 26;
    const double elevation = 0.5 - 0.5 * cos(phase * tau);
    const double sun_y = horizon + 5 - elevation * 19;
    const double brightness = pilot::clamp(elevation * 1.15);
    const double time_color = brightness * 5.999;
    const float sky_offset = float(t * 0.03), sea_offset_x = float(t * 0.2), sea_offset_y = float(t * 0.15);
    const float glow_strength = float(pilot::clamp(1.3 - fabs(brightness - 0.45) * 1.6));
    int palette_row[2][2];
    for (int y = 0; y < 2; ++y) for (int x = 0; x < 2; ++x)
        palette_row[y][x] = std::min(6, int(time_color + bayer[y][x] * 0.999));
    for (int y = 0; y < horizon; ++y) {
        const float sky_shade = float(pow(double(y) / horizon, 1.4 - brightness * 0.5) * 4);
        const float distance_y = float(y - sun_y);
        for (int x = 0; x < cols; ++x) {
            const float cloud = pilot::fbm3_fast(x * 0.035f + sky_offset, y * 0.2f, 3);
            const float distance = sqrtf(s.sun_x2[x] + distance_y * distance_y);
            const float glow = expf(-distance * 0.1f) * glow_strength;
            const int shade = shade_band(sky_shade + glow * 2 + (cloud - 0.5f) * 1.5f + bayer[y & 1][x & 1], 4);
            const int glyph = cloud > 0.62f && y > 3 && y < horizon - 3 ? dark : light + shade_band(cloud * 3, 2);
            s.cells[y * cols + x] = {sky[palette_row[y & 1][x & 1]][shade], s.ink[glyph]};
        }
    }
    if (brightness < 0.45) for (const auto &point : s.stars) {
        if (sin(t * 1.4 + point.phase) > brightness * 3 - 0.5)
            s.cells[point.y * cols + point.x] = {0xe0e4ff, s.ink[brightness < 0.2 ? star : dot]};
    }
    for (int y = std::max(0, int(floor(sun_y - 5.5))); y < horizon && y <= sun_y + 5.5; ++y) {
        for (int x = center - 14; x <= center + 14; ++x) {
            const double dy = y - sun_y;
            const double distance2 = s.sun_x2[x] + dy * dy;
            if (distance2 < 3.35 * 3.35) {
                const int band = std::min(3, int((1 - sqrt(distance2) / 3.35) * 3 + brightness * 1.5));
                s.cells[y * cols + x] = {sunlight[band], s.ink[full]};
            } else if (distance2 < 4.75 * 4.75 && brightness > 0.05) {
                s.cells[y * cols + x] = {sunlight[1], s.ink[medium]};
            }
        }
    }
    const float reflection_strength = sun_y > horizon - 1 ? 0 : float(pilot::clamp(0.4 + brightness));
    for (int y = horizon + 1; y < rows; ++y) {
        const float depth = float(y - horizon) / (rows - horizon);
        const double wave_phase = t * 3 + y * 1.9;
        const float wave_sin = float(sin(wave_phase)), wave_cos = float(cos(wave_phase));
        for (int x = 0; x < cols; ++x) {
            const float value = pilot::fbm3_fast(x * 0.08f - sea_offset_x, y * 0.7f + sea_offset_y, 5);
            const int band = shade_band(depth * 2.5f + (value - 0.5f) * 2 + bayer[y & 1][x & 1], 2);
            const float shimmer = wave_sin * s.cos_x[x] + wave_cos * s.sin_x[x];
            const float beam = s.reflection[y - horizon - 1][x] * reflection_strength;
            const float glint = beam * (0.5f + 0.5f * shimmer) * (value > 0.45f ? 1.0f : 0.5f);
            auto &cell = s.cells[y * cols + x];
            if (glint > 0.45f) cell = {sunlight[glint > 0.7f ? 3 : 2], s.ink[glint > 0.7f ? equal : dash]};
            else cell = {sea[palette_row[y & 1][x & 1]][band], s.ink[value > 0.6f ? wave : value > 0.4f ? tilde : dark]};
        }
    }
    const uint32_t horizon_color = sky[std::min(6, int(time_color))][4];
    for (int x = 0; x < cols; ++x) s.cells[horizon * cols + x] = {horizon_color, s.ink[upper]};
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_sunrise_horizon = {
    "sunrise-horizon", sizeof(State), reset, render,
};
