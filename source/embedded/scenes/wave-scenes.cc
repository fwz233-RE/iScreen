/* Native math for ASCII Magic's Lissajous Scope and Wave Interference.
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com). MIT; the full notice
 * is distributed in source/host/ascii_magic/LICENSE.
 */
#include "iscreen_scene.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {
constexpr double tau = 6.28318530717958647692;

template <int Width, int Height>
void put(iscreen_scene_cell_t *cells, int x, int y, uint32_t glyph, uint32_t rgb)
{
    if (x < 0 || x >= Width || y < 0 || y >= Height) return;
    cells[y * Width + x] = glyph == ' '
        ? iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0.0f}
        : iscreen_scene_cell_t{rgb, iscreen_scene_ink(glyph)};
}

template <int Width, int Height>
void text(iscreen_scene_cell_t *cells, int x, int y, const char *label, uint32_t rgb)
{
    while (*label) {
        const unsigned char first = (unsigned char)*label++;
        const uint32_t glyph = first == 0xc2 && *label ? (unsigned char)*label++ : first;
        put<Width, Height>(cells, x++, y, glyph, rgb);
    }
}

namespace scope {
constexpr int cols = 80, rows = 32, points = 2400;
constexpr int left = 2, top = 1, width = cols - 4, height = rows - 4;
constexpr int center_x = left + width / 2, center_y = top + height / 2;
constexpr uint32_t background[] = {0x020604, 0x04100a, 0x081a10};
constexpr uint32_t graticule[] = {0x0c2a18, 0x164a2a, 0x2a7a44};
constexpr uint32_t beam[] = {0x0a3a1a, 0x115726, 0x197432, 0x219540, 0x2ab750, 0x43d469,
                             0x65ef87, 0x8bffa7, 0xb6ffc7, 0xdcffe3, 0xedfff1, 0xffffff};
constexpr uint8_t ratios[][2] = {{1, 2}, {3, 2}, {1, 1}, {3, 4}, {2, 3}, {1, 3}, {5, 4}, {4, 3}};
constexpr iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
struct State {
    iscreen_scene_cell_t base[cols * rows], cells[cols * rows];
    uint8_t hits_top[cols * rows], hits_bottom[cols * rows];
    float sine[points];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < points; ++i) s.sine[i] = (float)std::sin(i * (tau / points));
    for (int y = 0; y < rows; ++y) for (int x = 0; x < cols; ++x) {
        const double radius = std::hypot((x - center_x) / double(width), (y - center_y) / double(height));
        const int band = (int)std::fmax(0, std::floor((.6 - radius * .9) * 3));
        put<cols, rows>(s.base, x, y, 0x2591, background[band]);
    }
    for (int y = top; y <= top + height; ++y) for (int x = left; x <= left + width; ++x) {
        const bool gx = (x - left) % 8 == 0, gy = (y - top) % 4 == 0;
        const bool axis = x == center_x || y == center_y;
        if (gx && gy) put<cols, rows>(s.base, x, y, 0x253c, graticule[axis ? 2 : 1]);
        else if (axis) put<cols, rows>(s.base, x, y, y == center_y ? 0x2500 : 0x2502, graticule[1]);
        else if (gx || gy) put<cols, rows>(s.base, x, y, 0xb7, graticule[0]);
    }
    for (int x = 2; x < 79; ++x) for (int y : {0, 30}) {
        put<cols, rows>(s.base, x, y, 0x2500, graticule[2]);
    }
    for (int y = 1; y < 30; ++y) for (int x : {1, 79}) {
        put<cols, rows>(s.base, x, y, 0x2502, graticule[2]);
    }
    put<cols, rows>(s.base, 1, 0, 0x256d, graticule[2]);
    put<cols, rows>(s.base, 79, 0, 0x256e, graticule[2]);
    put<cols, rows>(s.base, 1, 30, 0x2570, graticule[2]);
    put<cols, rows>(s.base, 79, 30, 0x256f, graticule[2]);
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const unsigned int phase = (unsigned int)(t / 6.0);
    const unsigned int a = ratios[phase % 8][0], b = ratios[phase % 8][1];
    const float fade = (float)std::fmin(1.0, (t - phase * 6.0) * (8.0 / 6.0));
    std::memcpy(s.cells, s.base, sizeof(s.cells));
    std::memset(s.hits_top, 0, sizeof(s.hits_top));
    std::memset(s.hits_bottom, 0, sizeof(s.hits_bottom));
    // The younger trace has the highest rank, so it may replace older hits.
    for (unsigned int rank = 1; rank <= 3; ++rank) {
        const double angle = (t - (3 - rank) * .15) * .55;
        const float sn = (float)std::sin(angle), cs = (float)std::cos(angle);
        unsigned int horizontal = 0, vertical = 0;
        for (int i = 0; i < points; ++i) {
            const float wave = s.sine[horizontal] * cs + s.sine[(horizontal + points / 4) % points] * sn;
            const int x = (int)(center_x + wave * 37.0f);
            const float y = center_y + s.sine[vertical] * 13.75f;
            const int row = (int)y;
            uint8_t *hits = y - row < .5f ? s.hits_top : s.hits_bottom;
            hits[row * cols + x] = (uint8_t)rank;
            horizontal += a;
            if (horizontal >= points) horizontal -= points;
            vertical += b;
            if (vertical >= points) vertical -= points;
        }
    }
    constexpr float weights[] = {0, .35f, .6f, 1};
    const float full = iscreen_scene_ink(0x2588), upper = iscreen_scene_ink(0x2580), lower = iscreen_scene_ink(0x2584);
    for (int i = 0; i < cols * rows; ++i) {
        const unsigned int u = s.hits_top[i], l = s.hits_bottom[i];
        const float strength = weights[u > l ? u : l] * fade;
        if (strength >= .05f) s.cells[i] = {beam[(int)(1.0f + strength * 10.9f)], u && l ? full : u ? upper : lower};
    }
    char label[28];
    std::snprintf(label, sizeof(label), " X:Y = %u:%u ", a, b);
    text<cols, rows>(s.cells, left + 1, rows - 1, label, 0x7aff9a);
    const int degrees = (int)std::floor(std::fmod(t * .55 * (360.0 / tau), 360.0) + .5);
    std::snprintf(label, sizeof(label), " phase %3d\xc2\xb0 ", degrees);
    text<cols, rows>(s.cells, cols - 20, rows - 1, label, 0x2a7a44);
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

namespace waves {
constexpr int cols = 96, rows = 34, table_size = 2048;
constexpr iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
constexpr uint32_t palette[] = {0x02041a, 0x040c2f, 0x061443, 0x091d58, 0x0b296d, 0x0d3581,
    0x11347a, 0x152a5e, 0x191f42, 0x183b5b, 0x165d7d, 0x167e9d, 0x249bb4, 0x32b8cb,
    0x4fd0de, 0x80e1ed, 0xb1f3fb, 0xd0faff, 0xe7fcff, 0xffffff};
struct State {
    iscreen_scene_cell_t cells[cols * rows];
    float sine[table_size + 1];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < table_size; ++i) s.sine[i] = (float)std::sin(i * (tau / table_size));
    s.sine[table_size] = s.sine[0];
}

float sine(const State &s, float angle)
{
    const float phase = angle * (float)(table_size / tau);
    int base = (int)phase;
    if (base > phase) --base;
    const float fraction = phase - base;
    const unsigned int i = (unsigned int)base & (table_size - 1U);
    return s.sine[i] + (s.sine[i + 1] - s.sine[i]) * fraction;
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    const double displacement = 11.0 + 6.0 * std::sin(t * .25);
    const float left_x = (float)(48.0 - displacement), right_x = (float)(48.0 + displacement);
    const float phase = (float)std::fmod(5.2 * t, tau);
    constexpr float wave_number = (float)(tau / 6.5);
    constexpr float ink[] = {.25f, .5f, .75f, 1.0f};
    for (int y = 0; y < rows; ++y) {
        const float dy = y * 2.0f - 29.0f;
        for (int x = 0; x < cols; ++x) {
            const float left = x + .5f - left_x, right = x + .5f - right_x;
            const float r1 = std::sqrt(left * left + dy * dy), r2 = std::sqrt(right * right + dy * dy);
            const float amp = sine(s, wave_number * r1 - phase) / std::sqrt(1.0f + r1 * .15f) +
                sine(s, wave_number * r2 - phase) / std::sqrt(1.0f + r2 * .15f);
            const float value = std::fmax(0.0f, std::fmin(1.0f, (amp / 1.7f + 1.0f) * .5f));
            const int level = (int)std::fmin(3.0f, std::fabs(amp) * 2.6f);
            s.cells[y * cols + x] = {palette[(int)std::fmin(19.0f, value * 20.0f)], ink[level]};
        }
    }
    const int sources[] = {(int)(48.0 - displacement), (int)(48.0 + displacement)};
    for (int x : sources) {
        put<cols, rows>(s.cells, x, 15, 0x25cf, 0xffffff);
        put<cols, rows>(s.cells, x - 1, 15, '(', 0xffd23a);
        put<cols, rows>(s.cells, x + 1, 15, ')', 0xffd23a);
    }
    const int spacing = (int)std::floor(displacement * 20.0 + .5);
    char label[40];
    std::snprintf(label, sizeof(label), " wavelength 6.5  spacing %d.%d ", spacing / 10, spacing % 10);
    text<cols, rows>(s.cells, cols - (int)std::strlen(label) - 1, rows - 1, label, 0xc8d0e0);
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_lissajous = {"lissajous", sizeof(scope::State), scope::reset, scope::render};
extern "C" const iscreen_scene_program_t iscreen_scene_wave_interference = {"wave-interference", sizeof(waves::State), waves::reset, waves::render};
