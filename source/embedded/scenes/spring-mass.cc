/* Native port of ASCII Magic's Spring Mass (library/pieces/spring-mass.js).
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com). MIT; see
 * source/host/ascii_magic/LICENSE for the full notice.
 */
#include "iscreen_scene.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
constexpr int cols = 84, rows = 34, top = 2;
constexpr iscreen_scene_tone_t tone = {cols, rows, false, 0, 0, 0, -1, 0, 0};
constexpr uint32_t background[] = {0x0e1220, 0x141a2c, 0x1a2238, 0x222c48};
constexpr uint32_t coil[] = {0x7a869e, 0xb8c4d8, 0xf0f4fa};
constexpr uint32_t weights[][3] = {
    {0x7a1a24, 0xd0384a, 0xff8a96}, {0x0e3a7a, 0x2a72d8, 0x8ac0ff},
    {0x0e5a3a, 0x24a86a, 0x8ae8b8}, {0x6a4a0a, 0xd89a1a, 0xffd878},
};
struct State {
    iscreen_scene_cell_t background[cols * rows];
    iscreen_scene_cell_t cells[cols * rows];
};

void put(iscreen_scene_cell_t *cells, int x, int y, uint32_t glyph, uint32_t rgb)
{
    if (x < 0 || x >= cols || y < 0 || y >= rows) return;
    cells[y * cols + x] = glyph == ' ' ? iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0.0f}
                                      : iscreen_scene_cell_t{rgb, iscreen_scene_ink(glyph)};
}

void text(iscreen_scene_cell_t *cells, int x, int y, const char *label, uint32_t rgb)
{
    for (; *label; ++label) put(cells, x++, y, (unsigned char)*label, rgb);
}

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int y = 0; y < rows; ++y) {
        const double intensity = .3 + .5 * std::exp(-std::abs(y - 14) / 14.0);
        const uint32_t color = background[(int)(intensity * 4.0)];
        for (int x = 0; x < cols; ++x) put(s.background, x, y, (x + y) % 2 ? 0x2591 : ' ', color);
    }
    for (int x = 2; x <= cols - 9; ++x) {
        put(s.background, x, top - 1, 0x2584, 0x7a8294);
        put(s.background, x, top, 0x2580, 0x3a4050);
    }
    for (int y = top + 1; y < rows - 1; ++y) {
        const bool major = (y - top) % 5 == 0;
        put(s.background, cols - 7, y, 0x2502, 0x6a7488);
        put(s.background, cols - 6, y, major ? 0x2500 : 0x2574, major ? 0xa8b0c0 : 0x3a4256);
        if (major) {
            char label[12];
            std::snprintf(label, sizeof(label), "%2d", (y - top) * 2);
            text(s.background, cols - 4, y, label, 0x6a7488);
        }
    }
}

void spring(iscreen_scene_cell_t *cells, int x, double start, double end, int width, int color)
{
    const int first = (int)std::ceil(start), last = (int)std::ceil(end);
    for (int y = first; y < last; ++y) {
        const bool odd = (y - first) % 2;
        put(cells, x - width, y, odd ? 0x250c : 0x2514, coil[color - 1]);
        for (int i = 1 - width; i < width; ++i) {
            put(cells, x + i, y, 0x2500, coil[odd ? color - 1 : color]);
        }
        put(cells, x + width, y, odd ? 0x2518 : 0x2510, coil[color]);
    }
}

void weight(iscreen_scene_cell_t *cells, int x, double y, int width, int height, int group)
{
    const int row = (int)std::floor(y);
    for (int j = 0; j < height; ++j) for (int i = 0; i < width; ++i) {
        const int shade = !i || !j ? 2 : i == width - 1 || j == height - 1 ? 0 : 1;
        put(cells, x - width / 2 + i, row + j, j == 0 ? 0x2584 : 0x2588, weights[group][shade]);
    }
    text(cells, x - 2, row + height / 2, group == 1 ? "4 kg" : "1 kg", weights[group][2]);
    put(cells, x, row - 1, 0x2534, 0x7a8294);
}

bool render(void *memory, uint32_t time_us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    std::memcpy(s.cells, s.background, sizeof(s.cells));
    const double t = time_us / 1000000.0;
    constexpr double phi = 1.618033988749895;
    const double a = 2.6 * std::cos(2.2 * std::sqrt((3.0 - std::sqrt(5.0)) / 2.0) * t);
    const double b = 1.6 * std::cos(2.2 * std::sqrt((3.0 + std::sqrt(5.0)) / 2.0) * t + .4);
    const double y[] = {14.0 + 4.5 * std::cos(t * 3.1), 17.0 + 5.0 * std::cos(t * 1.9 + 1.0),
                        10.0 + (a + b), 22.0 + (a * phi - b / phi)};
    const int x[] = {12, 32, 56, 56};
    const int heights[] = {4, 5, 3, 3};
    for (int i = 0; i < 4; ++i) {
        spring(s.cells, x[i], i == 3 ? y[2] + 3.0 : top + 1.0, y[i] - 1.0,
               i == 1 ? 4 : 3, i == 3 ? 1 : 2);
        weight(s.cells, x[i], y[i], i == 1 ? 13 : 11, heights[i], i);
    }
    for (int i = 0; i < 4; ++i) {
        put(s.cells, cols - 8, (int)std::floor(y[i] + (i < 2 ? 2.0 : 1.0)), 0x25b6, weights[i][2]);
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_spring_mass = {"spring-mass", sizeof(State), reset, render};
