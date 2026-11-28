/* Native port of ASCII Magic's image.js scenery animation (MIT).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * See source/host/ascii_magic/LICENSE for the license and warranty terms.
 * Source photographs: César Couto (Ocean Sunset), Vincentiu Solomon
 * (Starry Ridge). See the original Studio pieces for photo credits. */
#include "iscreen_scene.h"
#include "asset-inflate.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int width = 192, height = 108, cells = width * height;
constexpr double pi = 3.14159265358979323846;
constexpr unsigned swatch_count = ISCREEN_SCENE_PALETTE_COLORS * 8U;
struct Motion {
    bool palms;
    int birds;
    bool shooting;
    unsigned dark, light;
};
struct Asset {
    const uint8_t *bytes;
    size_t size;
    const uint32_t *palette;
    size_t colors;
    Motion motion;
};
struct State {
    uint16_t background[cells], swatches[cells];
    uint16_t background_counts[swatch_count], counts[swatch_count];
    float ink[8];
    bool ready;
};

namespace ocean {
#include "ocean-sunset.inc"
constexpr Asset asset = {pixels_deflate, sizeof pixels_deflate, colors, sizeof colors / sizeof *colors, motion};
}
namespace ridge {
#include "starry-ridge.inc"
constexpr Asset asset = {pixels_deflate, sizeof pixels_deflate, colors, sizeof colors / sizeof *colors, motion};
}
namespace temple {
#include "temple-sunset.inc"
constexpr Asset asset = {pixels_deflate, sizeof pixels_deflate, colors, sizeof colors / sizeof *colors, motion};
}

template<const Asset &asset>
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    static constexpr uint32_t glyphs[] = {0x2581, 0x2582, 0x2583, 0x2584, 0x2585, 0x2586, 0x2587, 0x2588};
    for (unsigned i = 0; i < 8; ++i) s.ink[i] = iscreen_scene_ink(glyphs[i]);
    std::memset(s.background_counts, 0, sizeof s.background_counts);
    auto *planes = reinterpret_cast<uint8_t *>(s.swatches);
    s.ready = iscreen_scene_inflate(asset.bytes, asset.size, planes, sizeof s.swatches);
    if (!s.ready) return;
    for (int i = 0; i < cells; ++i) {
        const unsigned swatch = planes[i] | (unsigned(planes[cells + i]) << 8);
        s.background[i] = uint16_t(swatch);
        if (swatch >= asset.colors * 8U) { s.ready = false; return; }
        ++s.background_counts[swatch];
    }
}

inline void replace_swatch(State &s, uint16_t &current, unsigned swatch)
{
    if (current == swatch) return;
    --s.counts[current];
    ++s.counts[swatch];
    current = uint16_t(swatch);
}

void dot(State &s, double x, double y, unsigned swatch)
{
    x += 0.5;
    y += 0.5;
    if (x < 0 || y < 0 || x >= width || y >= height) return;
    replace_swatch(s, s.swatches[int(y) * width + int(x)], swatch);
}

void swatch_span(State &s, int x, int y, int count, unsigned swatch)
{
    if (y < 0 || y >= height) return;
    uint16_t *row = s.swatches + y * width;
    const int limit = std::min(width, x + count);
    for (int column = std::max(0, x); column < limit; ++column)
        replace_swatch(s, row[column], swatch);
}

void blob(State &s, float x, float y, int diameter, unsigned swatch)
{
    // Round the stencil origin once. Its other positions are integer offsets.
    const float half = diameter * 0.5f;
    const int left = int(std::floor(x - half + 0.5f));
    const int top = int(std::floor(y - half + 0.5f));
    if (diameter == 0) {
        swatch_span(s, left, top, 1, swatch);
    } else if (diameter == 2) {
        swatch_span(s, left + 1, top, 1, swatch);
        swatch_span(s, left, top + 1, 3, swatch);
        swatch_span(s, left + 1, top + 2, 1, swatch);
    } else if (diameter == 3) {
        swatch_span(s, left + 1, top, 2, swatch);
        swatch_span(s, left, top + 1, 4, swatch);
        swatch_span(s, left, top + 2, 4, swatch);
        swatch_span(s, left + 1, top + 3, 2, swatch);
    } else {
        swatch_span(s, left + 2, top, 1, swatch);
        swatch_span(s, left + 1, top + 1, 3, swatch);
        swatch_span(s, left, top + 2, 5, swatch);
        swatch_span(s, left + 1, top + 3, 3, swatch);
        swatch_span(s, left + 2, top + 4, 1, swatch);
    }
}

void draw_palms(State &s, double t, unsigned dark)
{
    static constexpr float palms[][4] = {{0.03f, 0.72f, 0.08f, 0.17f}, {0.13f, 0.5f, 0.045f, 0.12f},
                                         {0.97f, 0.75f, -0.085f, 0.18f}, {0.875f, 0.48f, -0.05f, 0.12f}};
    for (const auto &palm : palms) {
        const float sway = float(std::sin(t * 0.6 + palm[0] * 9)) * 0.01f * width;
        const float x0 = palm[0] * width, y0 = height + 2;
        const float x1 = x0 + palm[2] * width + sway, y1 = height - palm[1] * height;
        const float cx = x0 + palm[2] * width * 0.15f;
        for (int i = 0; i <= 90; ++i) {
            const float u = i * (1.0f / 90), w = 1 - u;
            const float x = w * w * x0 + 2 * w * u * cx + u * u * x1;
            const float y = y0 + (y1 - y0) * u;
            blob(s, x, y, i < 32 ? 4 : i < 72 ? 3 : 2, dark);
        }
        for (int f = 0; f < 11; ++f) {
            const float side = f < 6 ? -1.0f : 1.0f;
            const double spread = (f / 10.0) * pi;
            const double angle = pi + spread + std::sin(t * 0.9 + f * 1.7 + palm[0] * 7) * 0.05;
            const float length = palm[3] * width * float(0.75 + 0.3 * std::sin(f * 2.3 + 1));
            const float tilt = float(std::cos(angle));
            const float reach = tilt * length;
            const float lift = float(std::sin(spread) * 0.55 * 0.7) * length;
            const float sag = length * 0.62f;
            for (int i = 0; i <= 50; ++i) {
                const float u = i * 0.02f;
                const float x = x1 + reach * u;
                const float y = y1 - lift * u + sag * u * u;
                blob(s, x, y, i < 25 ? 2 : 0, dark);
                if (i > 6 && i % 3 == 0) {
                    const int leaves = std::max(1, int(3.4f * (1 - u) + 0.5f));
                    for (int k = 1; k <= leaves; ++k) {
                        blob(s, x - k * side * 0.15f, y + k, 0, dark);
                        blob(s, x + tilt * 0.5f, y + k * 0.8f, 0, dark);
                    }
                }
            }
        }
        blob(s, x1, y1 + 1, 4, dark);
        blob(s, x1 - 1.5f, y1 + 3, 2, dark);
        blob(s, x1 + 1.5f, y1 + 3, 2, dark);
    }
}

void draw_birds(State &s, double t, int count, unsigned dark)
{
    const double progress = std::fmod(t, 22) / 22;
    const double px = width + 20 - progress * (width + 60);
    const double py = height * 0.22 + std::sin(progress * 5) * 5;
    for (int i = 0; i < count; ++i) {
        const double phase = i * 1.3;
        const double x = px + ((i * 7) % 23 + i * 2) * (0.9 + (i % 3) * 0.08);
        const double y = py + ((i * 5) % 9) - 4 + std::sin(t * 1.5 + phase) * 1.5;
        const bool up = std::sin(t * 8 + phase) > 0;
        dot(s, x, y, dark);
        dot(s, x - 1, y - up, dark);
        dot(s, x + 1, y - up, dark);
        if (!up) {
            dot(s, x - 2, y + 1, dark);
            dot(s, x + 2, y + 1, dark);
        }
    }
}

void shooting_star(State &s, double t, unsigned light)
{
    const double progress = std::fmod(t, 9) / 9;
    if (progress >= 0.09) return;
    const double x = width * (0.25 + std::fmod(0.4 * std::floor(t / 9), 2) * 0.5);
    for (int i = 0; i < 14; ++i) {
        const double u = progress / 0.09 - i * 0.012;
        if (u < 0) break;
        const int level = i < 3 ? 7 : std::max(3, 6 - (i >> 2));
        dot(s, x + u * width * 0.5, height * 0.12 + u * height * 0.18, light + level);
    }
}

template<const Asset &asset>
bool render(void *memory, uint32_t us, uint8_t *out)
{
    State &s = *static_cast<State *>(memory);
    if (!s.ready) return false;
    const double t = us / 1000000.0;
    std::memcpy(s.swatches, s.background, sizeof s.swatches);
    std::memcpy(s.counts, s.background_counts, sizeof s.counts);
    if (asset.motion.palms) draw_palms(s, t, asset.motion.dark * 8U);
    if (asset.motion.birds) draw_birds(s, t, asset.motion.birds, asset.motion.dark * 8U);
    if (asset.motion.shooting) shooting_star(s, t, asset.motion.light * 8U);
    static const iscreen_scene_tone_t tone = {width, height, true, 0, 0, 0, 0.82f, 0, 0};
    iscreen_scene_halftone_palette(s.swatches, &tone, asset.palette, asset.colors, s.ink, s.counts, out);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_ocean_sunset =
    {"ocean-sunset", sizeof(State), reset<ocean::asset>, render<ocean::asset>};
extern "C" const iscreen_scene_program_t iscreen_scene_starry_ridge =
    {"starry-ridge", sizeof(State), reset<ridge::asset>, render<ridge::asset>};
extern "C" const iscreen_scene_program_t iscreen_scene_temple_sunset =
    {"temple-sunset", sizeof(State), reset<temple::asset>, render<temple::asset>};
