/* Native port of library/pieces/falling-sand.js (Studio original).
 * Source SHA-256: 533047e277a57242f20ad3cae28b8ed049d3fba41c0cd587d9e42a85a139d538
 * kit.js SHA-256: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Tone defaults: library/runtime/canvas.js, paintTone; no piece overrides.
 * Coloured sand pours from moving spouts, piles into striped dunes, then
 * drains through a trapdoor. Preserve 40 Hz stepping and Mulberry32 order.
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
#include "iscreen_scene.h"
#include <cmath>
#include <cstring>

namespace {
constexpr int W = 80, H = 32, L = 2, R = 77, B = 30;
struct State {
    iscreen_scene_cell_t cells[W * H];
    uint8_t sand[W * H], moved[W * H];
    uint32_t random;
    int n;
};
constexpr uint32_t bg[] = {0x08090f, 0x0e1220, 0x141a30, 0x1a2240};
constexpr uint32_t wall[] = {0x3a3f52, 0x5a6278, 0x8a92a8};
constexpr uint32_t sand[] = {0xe8c27a, 0xd88a4a, 0xc85a3a, 0xf0dca8,
                            0xb8743a, 0xe8a0a0, 0xf4e4c4, 0x9a6a3a};
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
void reset_sand(State &s) {
    std::memset(s.sand, 0, sizeof(s.sand));
    // JS reset leaves moved intact; the next step clears it.
    s.n = 0;
    s.random = 4242;
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    std::memset(&s, 0, sizeof(s));
    reset_sand(s);
}
double random(State &s) {
    uint32_t t = (s.random += UINT32_C(0x6d2b79f5));
    t = (t ^ (t >> 15)) * (t | 1U);
    t ^= t + (t ^ (t >> 7)) * (t | 61U);
    return double(t ^ (t >> 14)) / 4294967296.0;
}
int spout(double tt, int s) {
    return int(std::floor(W * (0.22 + s * 0.28) + std::sin(tt * (0.5 + s * 0.23) + s * 2) * 9 + 0.5));
}
void step(State &s) {
    const double tt = s.n / 40.0;
    std::memset(s.moved, 0, sizeof(s.moved));
    for (int y = B - 1; y >= 0; --y) for (int k = L; k <= R; ++k) {
        const int x = s.n % 2 == 0 ? k : L + R - k, i = x + y * W;
        const uint8_t c = s.sand[i];
        if (!c || s.moved[i]) continue;
        if (y + 1 >= B) {
            if (tt > 16.5 && (tt > 22.6 || std::abs(x - W / 2) < 5)) s.sand[i] = 0;
            continue;
        }
        const int d = x + (y + 1) * W;
        if (!s.sand[d]) {
            s.sand[d] = c; s.sand[i] = 0; s.moved[d] = 1; continue;
        }
        const int first = random(s) < 0.5 ? -1 : 1;
        for (int j = 0; j < 2; ++j) {
            const int nx = x + (j == 0 ? first : -first), dd = nx + (y + 1) * W;
            if (nx < L || nx > R) continue;
            if (!s.sand[dd] && !s.sand[nx + y * W]) {
                s.sand[dd] = c; s.sand[i] = 0; s.moved[dd] = 1; break;
            }
        }
    }
    if (tt < 15.5) {
        const int band = 1 + int(std::floor(tt / 2)) % 8;
        for (int j = 0; j < 3; ++j) {
            const int i = spout(tt, j) + W;
            if (random(s) < 0.85 && !s.sand[i]) s.sand[i] = 1 + (band - 1 + j * 3) % 8;
        }
    }
    ++s.n;
}
void put(State &s, int x, int y, uint32_t ch, uint32_t rgb) {
    if (x >= 0 && x < W && y >= 0 && y < H) {
        s.cells[x + y * W] = ch == ' ' ? iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0.0f} :
            iscreen_scene_cell_t{rgb, iscreen_scene_ink(ch)};
    }
}
uint32_t dark(uint32_t rgb) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8)
        out |= uint32_t(std::floor(((rgb >> shift) & 255) * 0.62 + 0.5)) << shift;
    return out;
}
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const int want = int(std::floor(std::fmod(time_us / 1000000.0, 24.0) * 40));
    if (want < s.n) reset_sand(s);
    while (s.n < want) step(s);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
        put(s, x, y, (x * 3 + y) % 5 == 0 ? 0xb7 : 0x2591,
            bg[int(std::fmin(3, std::floor((0.25 + y / double(H) * 0.6) * 4)))]);
    for (int y = 0; y < B; ++y) for (int x = L; x <= R; ++x) {
        const int i = x + y * W, c = s.sand[i];
        if (!c) continue;
        const bool falling = s.moved[i] && y + 1 < B && !s.sand[x + (y + 1) * W];
        const bool top = y == 0 || !s.sand[x + (y - 1) * W];
        put(s, x, y, falling ? 0x2022 : top ? 0x2584 : (x + y) % 3 == 0 ? 0x2593 : 0x2588,
            falling || top || (x * 7 + y * 3) % 5 != 0 ? sand[c - 1] : dark(sand[c - 1]));
    }
    const double tt = s.n / 40.0;
    for (int y = 0; y <= B; ++y) { put(s, L - 1, y, 0x2588, wall[1]); put(s, R + 1, y, 0x2588, wall[1]); }
    for (int x = L - 1; x <= R + 1; ++x) {
        const bool gap = tt > 16.5 && (tt > 22.6 || std::abs(x - W / 2) < 5) && x >= L && x <= R;
        put(s, x, B, gap ? ' ' : 0x2580, wall[2]);
        if (!gap) put(s, x, B + 1, 0x2580, wall[0]);
    }
    if (tt < 15.5) for (int j = 0; j < 3; ++j) {
        const int x = spout(tt, j);
        put(s, x - 1, 0, 0x2580, wall[2]); put(s, x, 0, 0x2588, wall[2]); put(s, x + 1, 0, 0x2580, wall[2]);
    }
    const char *label = tt < 15.5 ? "   pouring" : tt > 16.5 ? "  draining" : "  settling";
    for (int i = 0; i < 10; ++i) put(s, W - 12 + i, H - 1, label[i], 0x8b949e);
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_falling_sand = {"falling-sand", sizeof(State), reset, render};
