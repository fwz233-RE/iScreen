/* Native port of ASCII Magic's cloud-drift.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>

namespace {
constexpr int cols = 100, rows = 32;
constexpr double span = cols + 60;
constexpr uint32_t palette[] = {
    0x1458b0, 0x1c62b9, 0x246cc1, 0x2d77ca, 0x3982d0, 0x448dd7,
    0x5298dc, 0x63a3e1, 0x74afe5, 0x87bbe9, 0x9cc6ec, 0xb0d2f0,
    0x6a7a94, 0x8190a8, 0x98a6bb, 0xafbacb, 0xc4cdda, 0xd7dfe8,
    0xe7ecf3, 0xf3f7fa, 0xfafcfd, 0xffffff, 0x1e5a2a, 0x296f2f,
    0x378535, 0x4a9a3a, 0xfff4c0, 0xffffff,
};
enum Glyph { light, medium, dark, full, lower, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, 0x2588, 0x2584};
struct Puff { float x, y, radius, inv_radius; };
struct Cloud {
    double x, speed, left, right, top, bottom;
    float y;
    Puff puffs[8];
    int count;
};
struct State {
    Cloud clouds[9];
    float ink[glyph_count];
    uint8_t hill_top[cols];
    iscreen_scene_cell_t background[cols * rows];
    iscreen_scene_cell_t cells[cols * rows];
};

double next_random(uint32_t &seed)
{
    seed += UINT32_C(0x6d2b79f5);
    uint32_t bits = (seed ^ (seed >> 15)) * (seed | 1U);
    bits ^= bits + (bits ^ (bits >> 7)) * (bits | 61U);
    return double(bits ^ (bits >> 14)) * (1.0 / 4294967296.0);
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        const double distance = hypot((x - 84) * 0.5, y - 5);
        const double shade = pilot::clamp(0.1 + double(y) / rows * 0.75 + exp(-distance / 6) * 0.5 +
                                          (pilot::noise(x * 0.05, y * 0.2, 1) - 0.5) * 0.1);
        auto &cell = s.background[y * cols + x];
        cell = {palette[std::min(11, int(shade * 12))], s.ink[light + std::min(2, int(shade * 3))]};
        if (distance < 2.3) cell = {palette[27], s.ink[full]};
    }
    for (int x = 0; x < cols; ++x) s.hill_top[x] = rows - 2 - int(pilot::fbm(x * 0.04, 2, 3, 5) * 3);
    uint32_t seed = 14;
    for (int i = 0; i < 9; ++i) {
        const int layer = i % 3;
        Cloud &cloud = s.clouds[layer * 3 + i / 3];
        const double size = 0.42 + layer * 0.22 + next_random(seed) * 0.2;
        cloud.count = 5 + int(next_random(seed) * 4);
        cloud.left = cloud.top = 1e9;
        cloud.right = cloud.bottom = -1e9;
        for (int j = 0; j < cloud.count; ++j) {
            const double x = (j - 3) * 4.2 * size + (next_random(seed) - 0.5) * 3;
            const double y = -next_random(seed) * 2.2 * size;
            const double radius = (3 + next_random(seed) * 3.2) * size;
            cloud.puffs[j] = {float(x), float(y), float(radius), float(1.0 / radius)};
            cloud.left = std::min(cloud.left, (x - radius) * 2);
            cloud.right = std::max(cloud.right, (x + radius) * 2);
            cloud.top = std::min(cloud.top, y - radius);
            cloud.bottom = std::max(cloud.bottom, y + radius);
        }
        cloud.x = double(i) / 9 * span + next_random(seed) * 10;
        const double y = 5 + layer * 7 + next_random(seed) * 3;
        cloud.y = float(y);
        cloud.top += y;
        cloud.bottom += y;
        cloud.speed = 0.8 + layer * 0.9;
    }
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const float drift = float(t * 0.1);
    memcpy(s.cells, s.background, sizeof s.cells);
    for (int i = 0; i < 9; ++i) {
        const Cloud &cloud = s.clouds[i];
        const double x = fmod(cloud.x + t * cloud.speed, span) - 30;
        const int left = std::max(0, int(floor(x + cloud.left)));
        const int right = std::min(cols - 1, int(floor(x + cloud.right)));
        const int top = std::max(0, int(floor(cloud.top)));
        const int bottom = std::min(rows - 1, int(floor(cloud.bottom)));
        for (int y = top; y <= bottom; ++y) {
            const float offset_y = y - cloud.y;
            const bool flat = offset_y > 0.5f;
            float dy2[8], slopes[8];
            for (int j = 0; j < cloud.count; ++j) {
                const Puff &puff = cloud.puffs[j];
                const float dy = flat ? (offset_y - 0.5f) * 2.2f : offset_y - puff.y;
                dy2[j] = dy * dy;
                slopes[j] = (puff.y - puff.radius * 0.4f - offset_y) * puff.inv_radius;
            }
            for (int col = left; col <= right; ++col) {
                float closest2 = 1.0f, highest = -1e9f;
                const float offset_x = (col - float(x)) * 0.5f;
                for (int j = 0; j < cloud.count; ++j) {
                    const Puff &puff = cloud.puffs[j];
                    const float dx = offset_x - puff.x;
                    const float distance2 = dx * dx + dy2[j];
                    if (distance2 >= puff.radius * puff.radius) continue;
                    closest2 = std::min(closest2, distance2 * puff.inv_radius * puff.inv_radius);
                    highest = std::max(highest, slopes[j]);
                }
                if (closest2 >= 1.0f) continue;
                const float strength = 1.0f - sqrtf(closest2);
                const float noise = pilot::noise_fast(col * 0.35f + drift, y * 0.6f, 4) - 0.5f;
                if (strength + noise * 0.25f < 0.05f) continue;
                const float shade = 0.55f + highest * 0.5f + strength * 0.3f + noise * 0.2f - (i < 3 ? 0.15f : 0.0f);
                const int band = std::max(0, std::min(9, int(shade * 10.0f)));
                s.cells[y * cols + col] = {palette[12 + band], s.ink[strength < 0.12f ? medium : strength < 0.22f ? dark : full]};
            }
        }
    }
    for (int x = 0; x < cols; ++x) {
        const int start = s.hill_top[x];
        for (int y = start; y < rows; ++y)
            s.cells[y * cols + x] = {palette[22 + std::min(3, y - start)], s.ink[y == start ? lower : full]};
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_cloud_drift = {
    "cloud-drift", sizeof(State), reset, render,
};
