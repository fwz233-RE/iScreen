/* Native port of ASCII Magic's lightning-storm.js (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms. */
#include "pilot-scene-native.h"
#include <algorithm>

namespace {
constexpr int cols = 96, rows = 34, top = 11, ground = 28;
constexpr int sky = 0, hill = 18, rain = 24, bolt = 27;
constexpr uint32_t palette[] = {
    0x07060f, 0x0c0b17, 0x110f1f, 0x161427, 0x1e1b31, 0x25223b, 0x2e2b46, 0x393554, 0x444061,
    0x534e72, 0x666087, 0x79729b, 0x9089b2, 0xaba4cb, 0xc5bee4, 0xd6d0ef, 0xe5e0f7, 0xf4f0ff,
    0x030508, 0x080d12, 0x0e171d, 0x18252e, 0x293c48, 0x3e5868,
    0x4c5878, 0x8f9cc0, 0xd0d8f0, 0xb49cff, 0xe8e0ff, 0xffffff, 0xfff6c8,
};
enum Glyph { light, medium, dark, full, slash, backslash, vertical, comma, star, glyph_count };
constexpr uint32_t glyphs[] = {0x2591, 0x2592, 0x2593, 0x2588, '/', '\\', '|', ',', '*'};
struct Drop { double x, y, speed; };
struct Segment { int x, y, step; bool main; };
// Each trunk step contributes at most one branch of nine steps.
constexpr int max_segments = (ground - top) * 10;
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    Drop drops[340];
    Segment segments[max_segments];
    float ink[glyph_count], proximity[cols], terrain[rows][cols];
    uint8_t horizon[cols];
    int flash_index, segments_used;
};

struct Random {
    uint32_t seed;
    double next() {
        seed += UINT32_C(0x6d2b79f5);
        uint32_t z = (seed ^ (seed >> 15)) * (seed | 1U);
        z ^= z + (z ^ (z >> 7)) * (z | 61U);
        return double(z ^ (z >> 14)) / 4294967296.0;
    }
};

void walk(State &s, Random &rng, double x, int y, int length, double bias, bool main)
{
    for (int i = 0; i < length && y < ground; ++i, ++y) {
        const int step = pilot::roundjs((rng.next() - 0.5) * 3.4 + bias);
        s.segments[s.segments_used++] = {pilot::roundjs(x), y, step, main};
        x += step;
        if (main && rng.next() < 0.2) {
            const int branch = 3 + int(rng.next() * 7);
            const double direction = rng.next() < 0.5 ? -1.2 : 1.2;
            walk(s, rng, x, y + 1, branch, direction, false);
        }
    }
}

void prepare_flash(State &s, int flash_index)
{
    s.flash_index = flash_index;
    s.segments_used = 0;
    Random rng{uint32_t(flash_index) * 7919U + 13U};
    const double x = 12 + rng.next() * (cols - 24);
    const double bias = (rng.next() - 0.5) * 0.6;
    for (int i = 0; i < cols; ++i) s.proximity[i] = float(exp(-fabs(i - x) / 30));
    walk(s, rng, x, top, ground - top, bias, true);
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.flash_index = -1;
    for (int i = 0; i < glyph_count; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    Random rng{3};
    for (auto &drop : s.drops) {
        drop.x = rng.next() * (cols + 30);
        drop.y = rng.next();
        drop.speed = 0.45 + rng.next() * 0.35;
        rng.next(); // Consume the source's fourth draw, preserving the seed sequence.
    }
    for (int x = 0; x < cols; ++x) {
        s.horizon[x] = ground - int(pilot::fbm(x * 0.035, 4, 4, 6) * 5);
        for (int y = s.horizon[x]; y < rows; ++y)
            s.terrain[y][x] = float(pilot::noise(x * 0.5, y * 0.8, 2));
    }
}

void put(State &s, int x, int y, Glyph glyph, int color)
{
    if (x >= 0 && x < cols && y >= 0 && y < rows)
        s.cells[y * cols + x] = {palette[color], s.ink[glyph]};
}

float cloud_noise(float x, float y)
{
    return (pilot::noise_fast(x, y, 1) * 8 + pilot::noise_fast(x * 2, y * 2, 18) * 4 +
            pilot::noise_fast(x * 4, y * 4, 35) * 2 + pilot::noise_fast(x * 8, y * 8, 52)) * (1.0f / 15.0f);
}

float unit(float x) { return std::max(0.0f, std::min(1.0f, x)); }

bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const int index = int(t / 2);
    const double age = t - index * 2;
    if (s.flash_index != index) prepare_flash(s, index);
    const bool on = age < 0.07 || (age > 0.13 && age < 0.2) || (age > 0.27 && age < 0.4);
    const float flash = on ? 1.0f : age > 0.4 ? float(exp(-(age - 0.4) * 5) * 0.4) : 0.0f;
    const float dx = float(t * 0.07), dy = float(t * 0.03);
    for (int y = 0; y < ground; ++y) {
        const bool upper = y < top + 3;
        const float height = (1 - float(y) / (top + 3)) * 0.5f;
        const float height_tone = 0.26f + float(y - top) / ground * 0.1f;
        for (int x = 0; x < cols; ++x) {
            const float noise = cloud_noise(x * 0.035f + dx, y * 0.15f - dy);
            const float cloud = unit((noise - 0.35f) * 1.6f + height);
            const float base = upper ? 0.2f + cloud * 0.42f : height_tone + (noise - 0.5f) * 0.2f;
            const float value = unit(base + flash * (0.25f + 0.4f * s.proximity[x]) * (upper ? cloud + 0.3f : 0.12f));
            const int level = std::min(3, int((upper ? cloud : value) * 4));
            put(s, x, y, static_cast<Glyph>(light + level), sky + std::min(17, int(value * 18)));
        }
    }
    for (int x = 0; x < cols; ++x) for (int y = s.horizon[x]; y < rows; ++y) {
        const float noise = s.terrain[y][x];
        const bool ridge = y == s.horizon[x];
        const float value = unit((ridge ? 0.3f : 0.1f) + noise * 0.25f + flash * 0.4f);
        put(s, x, y, noise > 0.6f ? dark : full, hill + std::min(5, int(value * 6)));
        if (ridge && noise > 0.5f)
            put(s, x, y - 1, noise > 0.75f ? vertical : comma, hill + 1 + int(flash * 3));
    }
    for (const Drop &drop : s.drops) {
        const double y = fmod(drop.y + t * drop.speed * 3.3, 1) * (ground + 4) + 2;
        const int x = pilot::roundjs(drop.x - y * 0.45);
        const int limit = s.horizon[std::max(0, std::min(cols - 1, x))];
        for (int k = 0; k < 2; ++k) {
            const int row = int(floor(y - k));
            if (row < top || row >= limit) continue;
            put(s, pilot::roundjs(drop.x - row * 0.45), row, slash, rain + (k == 0) + (flash > 0.5f));
        }
    }
    if (on || age < 0.5) {
        const Segment *last = nullptr;
        for (int i = 0; i < s.segments_used; ++i) {
            const Segment &segment = s.segments[i];
            if (!segment.main) {
                const Glyph glyph = segment.step < 0 ? slash : segment.step > 0 ? backslash : vertical;
                put(s, segment.x, segment.y, glyph, bolt + on);
                continue;
            }
            last = &segment;
            if (on) {
                put(s, segment.x - 1, segment.y, medium, bolt);
                put(s, segment.x + 1, segment.y, medium, bolt);
            }
            put(s, segment.x, segment.y, on ? full : dark, bolt + (on ? 2 : 1));
        }
        if (on && last) {
            const Glyph impact[] = {backslash, star, vertical, star, slash};
            for (int i = 0; i < 5; ++i) put(s, last->x - 2 + i, last->y, impact[i], bolt + 3);
        }
    }
    static const iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(s.cells, &tone, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_lightning_storm = {
    "lightning-storm", sizeof(State), reset, render,
};
