/* Native port of ASCII Magic's falling-leaves.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>

namespace {
constexpr int cols = 96, rows = 34, ground = 28;
constexpr uint32_t palette[] = {
    0xf0c48a, 0xf2cd97, 0xf3d5a4, 0xf5ddb1, 0xf7e3bf, 0xf6e6c7, 0xefdfc3, 0xe8d8c0,
    0xd8a878, 0xc48e60, 0xa87448,
    0x7a2a10, 0x943414, 0xae3e19, 0xc04d1b, 0xd05e1d, 0xdd7322, 0xe78d2a, 0xefa433, 0xf2b63e, 0xf6c84a,
    0x2a1a10, 0x4a2e1a, 0x6a4628,
    0x4a2010, 0x5f2914, 0x753217, 0x893d1a, 0x9e4a1d, 0xaf5821, 0xbd6926, 0xca7b2c, 0xd18d33, 0xd8a03a,
    0xd83a1a, 0xee6a1e, 0xf6a02a, 0xf6d040, 0xa8401a, 0xc88a2a,
};
enum Glyph {
    light, medium, dark, full, lower, upper, twig, diamond, forward, dash,
    backward, slash, bar, backslash, dense, mottled, sparse, glyph_count,
};
constexpr uint32_t glyphs[] = {
    0x2591, 0x2592, 0x2593, 0x2588, 0x2584, 0x2580, 0x25b2, 0x25c6,
    0x25ba, '-', 0x25c4, '/', '|', '\\', '@', '%', '&',
};
constexpr uint32_t random_seed = 51;
struct Leaf { double x, phase, fall, sway, frequency, spin; unsigned color; bool large; };
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    float ink[glyph_count];
    int canopy_base[cols];
    float canopy_distance[14][52];
    iscreen_scene_cell_t litter[(rows - ground) * cols];
    Leaf leaves[64];
};

double random(uint32_t &seed)
{
    seed += UINT32_C(0x6d2b79f5);
    uint32_t z = (seed ^ (seed >> 15)) * (seed | 1U);
    z ^= z + (z ^ (z >> 7)) * (z | 61U);
    return double(z ^ (z >> 14)) / 4294967296.0;
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    for (int x = 0; x < cols; ++x)
        s.canopy_base[x] = 14 + int(std::floor(pilot::fbm(x * 0.06, 2, 3, 4) * 8));
    uint32_t rng = random_seed;
    for (auto &leaf : s.leaves) {
        leaf.x = random(rng) * cols * 1.2 - 10;
        leaf.phase = random(rng);
        leaf.fall = 5 + random(rng) * 6;
        leaf.sway = 2 + random(rng) * 5;
        leaf.frequency = 0.6 + random(rng) * 1.2;
        leaf.spin = 4 + random(rng) * 8;
        leaf.color = unsigned(random(rng) * 6);
        leaf.large = random(rng) < 0.55;
    }
    for (int y = 0; y < 14; ++y) for (int x = 0; x < 52; ++x)
        s.canopy_distance[y][x] = float(hypot((x - 14) / 2.4, (y - 3) * 1.1) / 11);
    for (int y = ground; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        const double n = pilot::noise(x * 0.8, y * 1.5, 6);
        const double m = pilot::noise(x * 0.15, y * 0.4, 7);
        const double value = pilot::clamp(m * 0.8 + (y - ground) * -0.05 + 0.2);
        const Glyph glyph = n > 0.7 ? diamond : n > 0.45 ? dark : n > 0.25 ? medium : mottled;
        const int color = 24 + std::min(9, int((value + n * 0.3) * 8));
        s.litter[(y - ground) * cols + x] = {palette[color], s.ink[glyph]};
    }
}

void put(State &s, int x, int y, Glyph glyph, unsigned color)
{
    if (x >= 0 && y >= 0 && x < cols && y < rows)
        s.cells[y * cols + x] = {palette[color], s.ink[glyph]};
}

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const float sky_time = float(t * 0.03), canopy_time = float(sin(t * 0.8) * 0.15);
    for (int y = 0; y < ground; ++y) {
        const float gradient = 0.2f + float(y) / ground * 0.6f;
        for (int x = 0; x < cols; ++x) {
            const float cloud = pilot::fbm3_fast(x * 0.04f + sky_time, y * 0.15f, 1);
            const int shade = std::min(7, int((gradient + (cloud - 0.5f) * 0.4f) * 8));
            const Glyph glyph = static_cast<Glyph>(light + std::min(3, int(cloud * 4)));
            put(s, x, y, glyph, shade);
        }
    }
    for (int x = 0; x < cols; ++x) for (int y = s.canopy_base[x]; y < ground; ++y) {
        const int color = 8 + std::min(2, (y - s.canopy_base[x]) / 5);
        put(s, x, y, y == s.canopy_base[x] ? lower : full, color);
        if (y == s.canopy_base[x] && x % 9 == 3) put(s, x, y - 1, twig, 8);
    }
    for (int y = 8; y < ground; ++y) for (int x = 10; x <= 15; ++x) {
        const int column = x + (ground - y) / 20;
        put(s, column, y, x == 10 ? dark : full, 21 + (x > 13 ? 2 : x > 11 ? 1 : 0));
    }
    for (int k = 0; k < 14; ++k) put(s, 16 + k, 9 - int(floor(k * 0.35)), upper, 22);
    for (int y = 0; y < 14; ++y) for (int x = 0; x < 52; ++x) {
        const float noise = pilot::fbm3_fast(x * 0.18f + canopy_time, y * 0.35f, 9);
        if (s.canopy_distance[y][x] + (0.5f - noise) * 0.9f >= 1.0f) continue;
        const int shade = std::max(0, std::min(9, int((noise * 1.2f - y * 0.02f + 0.1f) * 10)));
        const Glyph glyph = noise > 0.62f ? dense : noise > 0.5f ? mottled : noise > 0.4f ? dark : sparse;
        put(s, x, y, glyph, 11 + shade);
    }
    memcpy(s.cells + ground * cols, s.litter, sizeof s.litter);
    static const Glyph spin[] = {diamond, forward, dash, backward, diamond, slash, bar, backslash};
    for (const Leaf &leaf : s.leaves) {
        const double progress = fmod(t / leaf.fall + leaf.phase, 1);
        const int y = int(floor(-2 + progress * (ground + 3)));
        const double x = leaf.x + progress * 18 + sin(t * leaf.frequency + leaf.phase * 6.2831853071795864769) * leaf.sway;
        const Glyph glyph = spin[int(t * leaf.spin + leaf.phase * 8) & 7];
        put(s, int(floor(x)), y, glyph, 34 + leaf.color);
        if (leaf.large) {
            const Glyph second = glyph == diamond ? backward : glyph == forward ? diamond : glyph;
            put(s, int(floor(x + 1)), y, second, 34 + leaf.color);
        }
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_falling_leaves = {
    "falling-leaves", sizeof(State), reset, render,
};
