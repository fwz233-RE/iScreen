/*
 * Native procedural ports of sibling Studio library/pieces/campfire.js and
 * bonsai-tree.js, using library/lib/kit.js algorithms. Original dimensions,
 * seeds, palettes, floor semantics and layer order are retained. Render at
 * ISCREEN_SCENE_FPS (30 Hz) with real microseconds, independent of source fps.
 * All mutable storage belongs to the caller; no heap or recorded frames.
 * Authoritative Studio SHA-256:
 * campfire.js: 09edda587d9556bc9deac96f274decddd83ab5036ce110f563172db37b88d123
 * bonsai-tree.js: 97f85fc692f3fafa57185596df0881073e98c956475257040d567461e6862160
 * kit.js: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Isolated host full replay: 121/241 frames including terminal samples,
 * respectively; both match Studio's packed fixed-grid output byte for byte.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 *
 * MIT License
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "pilot-scene-native.h"
#include <algorithm>
#include <cmath>

namespace {
namespace nature {
const double tau = 6.28318530717958647692;
double clamp(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int band(double v, int last) { const int i = int(std::floor(v)); return i > last ? last : i; }
double hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return double(h ^ (h >> 16)) / 4294967296.0;
}
double noise(double x, double y, int seed = 0) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    double u = x - ix, v = y - iy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    const double a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed);
    const double c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    const double top = a + (b - a) * u, bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}
double fbm(double x, double y, int octaves, int seed) {
    double sum = 0, amp = 0.5, norm = 0, f = 1;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(x * f, y * f, seed + i * 17);
        norm += amp; amp *= 0.5; f *= 2;
    }
    return sum / norm;
}
struct Random {
    uint32_t a;
    double next() {
        a += 0x6d2b79f5u;
        uint32_t t = (a ^ (a >> 15)) * (a | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return double(t ^ (t >> 14)) / 4294967296.0;
    }
};
enum Glyph { light, medium, dark, full, dot, star, period, colon, plus, at,
             lower, upper, diamond, underscore, slash, percent, ampersand, dash,
             vertical, backslash, soil_dot, left_paren, seed_dot, right_paren, count };
const uint32_t glyphs[count] = {0x2591, 0x2592, 0x2593, 0x2588, 0xb7, '*', '.', ':', '+', '@',
                              0x2584, 0x2580, 0x25c6, '_', '/', '%', '&', '-', '|', '\\',
                              'o', '(', 0x25cf, ')'};
template<int Cols, int Rows> struct Grid {
    iscreen_scene_cell_t cells[Cols * Rows];
    float ink[count];
    uint32_t palette[48];
    void reset() { for (int i = 0; i < count; ++i) ink[i] = iscreen_scene_ink(glyphs[i]); }
    void put(double x, double y, Glyph ch, int color) {
        const int xx = int(std::floor(x)), yy = int(std::floor(y));
        if (xx >= 0 && yy >= 0 && xx < Cols && yy < Rows) cells[yy * Cols + xx] = {palette[color], ink[ch]};
    }
    template<size_t N> void gradient(int start, int n, const uint32_t (&stops)[N]) {
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / (n - 1) * (N - 1);
            const int j = band(t, int(N) - 2);
            uint32_t rgb = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
                rgb |= uint32_t(std::floor(a + (b - a) * (t - j) + 0.5)) << shift;
            }
            palette[start + i] = rgb;
        }
    }
    void finish(uint8_t *out) {
        const iscreen_scene_tone_t tone = {Cols, Rows, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
};
namespace campfire {
struct Star { double x, y, phase; };
struct Spark { double x, life, phase, speed, sway; };
struct Stone { double x, y, radius, side; };
struct State {
    Grid<80, 34> grid;
    Star stars[40]; Spark sparks[46]; Stone stones[11];
    float glow[34][80], ground_noise[10][80], flame_inverse_width[21];
};
void reset(void *memory) {
    State &s = *static_cast<State *>(memory); s.grid.reset();
    const uint32_t bg[] = {0x05070f, 0x0d1124, 0x22162a, 0x4a2218, 0x7a3a16};
    const uint32_t ground[] = {0x0a0806, 0x22150c, 0x4a2a14, 0x7a4a22};
    const uint32_t stone[] = {0x1c1c22, 0x3e3a40, 0x7a6458, 0xb08a6a};
    const uint32_t log[] = {0x2a1408, 0x5a3018, 0x8a5430, 0xc08850};
    const uint32_t fire[] = {0x4a0a04, 0xa01c06, 0xe04a0a, 0xff8a1a, 0xffc84a, 0xfff4c0};
    s.grid.gradient(0, 12, bg); s.grid.gradient(12, 8, ground);
    s.grid.gradient(20, 6, stone); s.grid.gradient(26, 6, log); s.grid.gradient(32, 14, fire);
    s.grid.palette[46] = 0xcfd8ff;
    Random r{5};
    for (Star &a : s.stars) { a.x = std::floor(r.next() * 80); a.y = std::floor(r.next() * 9); a.phase = r.next() * tau; }
    for (Spark &a : s.sparks) {
        a.x = (r.next() - 0.5) * 14; a.life = 1.6 + r.next() * 1.6;
        a.phase = r.next(); a.speed = 6 + r.next() * 6; a.sway = r.next() * tau;
    }
    for (int i = 0; i < 11; ++i) {
        const double a = double(i) / 11 * tau + 0.2;
        s.stones[i] = {40 + std::cos(a) * 17, 27.5 + std::sin(a) * 3.2, 2.4 + r.next() * 1.2, std::sin(a)};
    }
    for (int i = 1; i < 11; ++i) {
        const Stone a = s.stones[i]; int j = i;
        while (j > 0 && s.stones[j - 1].side > a.side) { s.stones[j] = s.stones[j - 1]; --j; }
        s.stones[j] = a;
    }
    for (int y = 0; y < 34; ++y) {
        for (int x = 0; x < 80; ++x) {
            if (y < 24) {
                s.glow[y][x] = float(std::exp(-std::hypot((x - 40) / 2.0, (y - 20) * 1.1) / 13));
            } else {
                s.glow[y][x] = float(std::exp(-std::hypot((x - 40) / 2.6, (y - 26) * 1.4) / 9));
                s.ground_noise[y - 24][x] = float(noise(x * .5, y * .9, 4));
            }
        }
    }
    for (int y = 7; y <= 27; ++y) {
        const double height = (27 - y) / 20.0;
        s.flame_inverse_width[y - 7] = float(1 / (std::pow(1 - height, .7) * 12 + 1));
    }
}
void stones(State &s, bool back) {
    for (const Stone &a : s.stones) {
        if ((a.side < 0) != back) continue;
        for (int y = int(std::floor(a.y - a.radius * 0.5)); y <= a.y + a.radius * 0.5; ++y)
            for (int x = int(std::floor(a.x - a.radius)); x <= a.x + a.radius; ++x) {
                const double d = std::hypot((x - a.x) / a.radius, (y - a.y) / (a.radius * 0.5));
                if (d >= 1) continue;
                const double lit = clamp(0.8 - (y - a.y + a.radius * 0.5) / a.radius * 0.6 + (back ? 0.2 : 0) - d * 0.2);
                s.grid.put(x, y, d > 0.8 ? dark : full, 20 + band(lit * 6, 5));
            }
    }
}
void capsule(State &s, double x0, double y0, double x1, double y1, double rad, double near) {
    const double dx = x1 - x0, dy = (y1 - y0) * 2, length2 = dx * dx + dy * dy;
    for (int y = int(std::floor(std::fmin(y0, y1) - rad)); y <= std::ceil(std::fmax(y0, y1) + rad); ++y)
        for (int x = int(std::floor(std::fmin(x0, x1) - rad * 2)); x <= std::ceil(std::fmax(x0, x1) + rad * 2); ++x) {
            const double px = x - x0, py = (y - y0) * 2, u = clamp((px * dx + py * dy) / length2);
            const double ex = px - u * dx, ey = py - u * dy, d = std::hypot(ex, ey) / (rad * 2);
            if (d >= 1) continue;
            const double lit = clamp(0.9 - ey / (rad * 2) * 0.5 - d * 0.4 + near);
            const bool end = u < 0.04 || u > 0.96;
            s.grid.put(x, y, end ? at : d > 0.7 ? dark : full, 26 + band(std::floor(lit * 6) + (end ? 1 : 0), 5));
        }
}
bool render(void *memory, uint32_t us, uint8_t *out) {
    State &s = *static_cast<State *>(memory); const double t = double(us) / 1000000;
    const double flick = 0.85 + 0.15 * std::sin(t * 11) * std::sin(t * 7.3);
    const float flicker = float(flick);
    const auto saturate = [](float value) { return std::max(0.f, std::min(1.f, value)); };
    const auto paint = [&](int x, int y, Glyph glyph, int index) {
        s.grid.cells[y * 80 + x] = {s.grid.palette[index], s.grid.ink[glyph]};
    };
    const float sky_drift = float(t * .2);
    for (int y = 0; y < 24; ++y) for (int x = 0; x < 80; ++x) {
        const float n = pilot::fbm3_fast(x * .06f, y * .12f - sky_drift, 2);
        const float value = saturate(s.glow[y][x] * flicker * 1.1f + (n - .5f) * .25f + .08f);
        const auto glyph = Glyph(light + std::min(3, int((value + n * .3f) * 3.5f)));
        paint(x, y, glyph, std::min(11, int(value * 12)));
    }
    for (const Star &a : s.stars) if (std::sin(t * 1.3 + a.phase) > -0.2) s.grid.put(a.x, a.y, dot, 46);
    for (int y = 24; y < 34; ++y) for (int x = 0; x < 80; ++x) {
        const float n = s.ground_noise[y - 24][x];
        const float value = saturate(s.glow[y][x] * flicker + n * .25f);
        paint(x, y, n > .7f ? medium : n > .35f ? dark : light, 12 + std::min(7, int(value * 8)));
    }
    stones(s, true);
    const Glyph fire_glyph[] = {period, colon, star, plus, medium, dark, full};
    for (int y = 7; y <= 27; ++y) {
        const float height = (27 - y) * .05f;
        const float sway = float(std::sin(t * 2.1 + y * .25)) * height * 3;
        const float inverse_width = s.flame_inverse_width[y - 7];
        const float noise_y = y * .22f + float(t * 4.2);
        for (int x = 24; x <= 56; ++x) {
            const float dx = (x - 40 - sway) * inverse_width;
            if (std::fabs(dx) > 1.4f) continue;
            const float n = pilot::fbm3_fast(x * .17f, noise_y, 3);
            const float intensity = (1 - dx * dx) * (1.3f - height * 1.05f) + (n - .5f) * 1.3f - height * .25f;
            if (intensity < .1f) continue;
            const float v = saturate(intensity);
            paint(x, y, fire_glyph[std::min(6, int(v * 7))], 32 + std::min(13, int(v * 14)));
        }
    }
    capsule(s, 25, 28, 46, 23, 1.4, 0.15 * flick);
    capsule(s, 55, 28, 34, 23, 1.4, 0.15 * flick);
    capsule(s, 31, 29, 50, 29, 1.2, 0.15 * flick);
    stones(s, false);
    for (const Spark &a : s.sparks) {
        const double age = std::fmod(t / a.life + a.phase, 1.0), y = 22 - age * a.speed * a.life * 1.4;
        const double x = 40 + a.x * (1 + age) + std::sin(t * 3 + a.sway) * age * 4;
        if (y >= 0) s.grid.put(x, y, age < 0.4 ? star : age < 0.75 ? dot : period, 32 + int(std::fmax(4.0, 13 - std::floor(age * 10))));
    }
    s.grid.finish(out); return true;
}
} // namespace campfire

namespace bonsai {
struct Point { double x, y, w; };
struct Fall { double x, phase, period; };
constexpr int width = 84, height = 36;
struct State {
    Grid<width, height> grid;
    iscreen_scene_cell_t background[width * height];
    Point trunk[41];
    Fall falls[6];
};
void paint_background(State &s);
void reset(void *memory) {
    State &s = *static_cast<State *>(memory); s.grid.reset();
    const uint32_t wall[] = {0x2a2420, 0x3e342c, 0x54463a, 0x6a5a48, 0x80705a};
    const uint32_t table[] = {0x1e140c, 0x3a2614, 0x5a3c20, 0x7a5430};
    const uint32_t pot[] = {0x123048, 0x1c4a6a, 0x2c6a8e, 0x5a98b8};
    const uint32_t bark[] = {0x2a1a10, 0x4a3220, 0x6e4e32, 0x94704a};
    const uint32_t leaf[] = {0x14401c, 0x1e5a24, 0x2e7a2c, 0x4a9a36, 0x78bc48, 0xa8d860};
    s.grid.gradient(0, 10, wall); s.grid.gradient(10, 6, table); s.grid.gradient(16, 6, pot);
    s.grid.palette[22] = 0x2a1c10; s.grid.palette[23] = 0x4a3420;
    s.grid.gradient(24, 6, bark); s.grid.gradient(30, 12, leaf);
    s.grid.palette[42] = 0x3a6a24; s.grid.palette[43] = 0x5a8a2c;
    for (int i = 0; i <= 40; ++i) {
        const double u = i / 40.0;
        s.trunk[i] = {42 + std::sin(u * 4.2) * 8 * (0.4 + u) - u * 4, 25 - u * 15, 2.8 - u * 2};
    }
    Random r{88};
    for (Fall &a : s.falls) { a.x = r.next() * 40 + 22; a.phase = r.next(); a.period = 4 + r.next() * 4; }
    paint_background(s);
    std::copy(s.grid.cells, s.grid.cells + width * height, s.background);
}
void thick(State &s, double x0, double y0, double x1, double y1, double w0, double w1) {
    const int n = int(std::ceil(std::hypot(x1 - x0, (y1 - y0) * 2))) * 2 + 1;
    for (int i = 0; i <= n; ++i) {
        const double u = double(i) / n, x = x0 + (x1 - x0) * u, y = y0 + (y1 - y0) * u, w = w0 + (w1 - w0) * u;
        const int rw = int(std::floor(w * 2 + 0.5));
        for (int dx = -rw; dx <= rw; ++dx) {
            const double lit = clamp(0.55 - double(dx) / (rw + 1) * 0.5 + noise((x + dx) * 0.8, y * 1.3, 3) * 0.25);
            s.grid.put(x + dx, y, rw == 0 ? slash : std::abs(dx) == rw ? dark : full, 24 + band(lit * 6, 5));
        }
    }
}
void paint_background(State &s) {
    for (int y = 0; y < 30; ++y) for (int x = 0; x < width; ++x) {
        const double d = std::hypot((x - 42) / 2.2, double(y - 14));
        const double v = clamp(0.75 - d / 28 + (fbm(x * 0.05, y * 0.1, 3, 2) - 0.5) * 0.3);
        s.grid.put(x, y, Glyph(light + band(v * 4, 3)), band(v * 10, 9));
    }
    for (int y = 30; y < 36; ++y) for (int x = 0; x < 84; ++x) {
        const double grain = noise(x * 0.08, y * 2.5, 5);
        s.grid.put(x, y, y == 30 ? upper : grain > 0.55 ? dark : full, 10 + (y == 30 ? 5 : band(grain * 4, 5)));
    }
    for (int y = 25; y < 31; ++y) {
        const double u = (y - 25) / 6.0, hw = y == 25 ? 22 : 20 - u * 3;
        for (int x = int(std::floor(42 - hw)); x <= 42 + hw; ++x) {
            const double a = (x - 42) / hw, lit = clamp(0.6 - a * 0.35 - u * 0.2);
            Glyph ch = y == 25 ? lower : std::fabs(a) > 0.95 ? dark : full;
            if (y == 27 && std::fabs(a) < 0.85 && x % 6 == 0) ch = diamond;
            s.grid.put(x, y, ch, 16 + band(std::floor(lit * 6) + (y == 25 ? 1 : 0), 5));
        }
    }
    for (int x = 22; x <= 62; ++x) {
        const bool moss = noise(x * 0.5, 1) > 0.55;
        s.grid.put(x, 24, moss ? lower : underscore, moss ? 42 : 23);
    }
    for (int i = 0; i < 40; ++i) {
        const Point &a = s.trunk[i], &b = s.trunk[i + 1]; thick(s, a.x, a.y, b.x, b.y, a.w, b.w);
    }
    const int from[] = {22, 30, 40, 16};
    const double branches[][3] = {{22, 14, 0.9}, {60, 11, 0.8}, {36, 6, 0.7}, {58, 19, 0.7}};
    for (int i = 0; i < 4; ++i) {
        const Point &a = s.trunk[from[i]]; const double *b = branches[i];
        const double mx = (a.x + b[0]) / 2, my = b[1] + (a.y - b[1]) * 0.3;
        thick(s, a.x, a.y, mx, my, b[2], b[2] * 0.6); thick(s, mx, my, b[0], b[1], b[2] * 0.6, 0.2);
    }
}
bool render(void *memory, uint32_t us, uint8_t *out) {
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    std::copy(s.background, s.background + width * height, s.grid.cells);
    const float nx = float(t * .6), ny = float(t * .2);
    constexpr double pads[][4] = {{20, 12, 10, 3.2}, {61, 9, 10, 3}, {37, 4, 12, 3.6}, {60, 17, 8, 2.6}, {32, 9, 6, 2.2}};
    for (const auto &p : pads) {
        const double px = p[0], py = p[1], rx = p[2], ry = p[3];
        const float sway = float(std::sin(t * 1.3 + px * .1) * .6);
        const float inv_rx = float(.5 / rx), inv_ry = float(1 / ry);
        const int left = std::max(0, int(std::floor(px - rx * 2 - 2)));
        const int right = std::min(width - 1, int(std::floor(px + rx * 2 + 2)));
        const int top = std::max(0, int(std::floor(py - ry - 1)));
        const int bottom = std::min(height - 1, int(std::floor(py + ry)));
        for (int y = top; y <= bottom; ++y) {
            const float yy = y - float(py);
            const float vertical_distance = (yy > 0 ? yy * 1.8f : yy) * inv_ry;
            const float row_center = float(px) + sway * (1 - yy * inv_ry);
            const float row_light = .75f - (yy + float(ry)) * (.3f * inv_ry);
            const float noise_row = y * .6f - ny;
            for (int x = left; x <= right; ++x) {
                const float u = x * .35f + nx;
                const float n = (2 * pilot::noise_fast(u, noise_row, 6) +
                                 pilot::noise_fast(2 * u, 2 * noise_row, 23)) * (1.0f / 3.0f);
                const float dx = (x - row_center) * inv_rx, edge = 1 - (.5f - n) * .45f;
                if (dx * dx + vertical_distance * vertical_distance > edge * edge) continue;
                const float wave = std::sin(float(t * 2.5 + x * .4 + y));
                const float light_level = std::max(0.f, std::min(1.f, row_light + (n - .5f) * .9f + wave * .08f));
                const auto glyph = n > .68f ? star : n > .52f ? dark : n > .36f ? percent : ampersand;
                s.grid.cells[y * width + x] = {s.grid.palette[30 + std::min(11, int(light_level * 12))], s.grid.ink[glyph]};
            }
        }
    }
    for (const Fall &a : s.falls) {
        const double age = std::fmod(t / a.period + a.phase, 1.0);
        if (age <= 0.85) s.grid.put(a.x + std::sin(t * 2 + a.phase * 9) * 2, 9 + age * 22,
                                  std::sin(t * 6 + a.phase * 5) > 0 ? diamond : dash, 39);
    }
    s.grid.finish(out); return true;
}
} // namespace bonsai

namespace growing {
constexpr int cols = 90, rows = 36, ground_y = 29, center_x = 45;
constexpr int sky = 0, soil = 10, grass = 16, bark = 19, leaf = 25, sun = 41;
// A binary first split, then at most three children to depth six.
constexpr int max_tips = 2 * 3 * 3 * 3 * 3 * 3;
constexpr int max_branches = 1 + 2 + 6 + 18 + 54 + 162 + max_tips + 13;
struct Branch {
    double x, y, x1, y1, begin, end;
    Glyph thin_glyph;
    int depth;
    bool root;
};
struct Tip { double x, y, time, seed; };
struct Falling { double phase, sway, offset; };
struct State {
    Grid<cols, rows> grid;
    Branch branches[max_branches];
    Tip tips[max_tips];
    Falling falling[60];
    iscreen_scene_cell_t floor_cells[(rows - ground_y) * cols];
    float sunshine[ground_y * cols];
    float foliage_noise[rows * cols];
    int branch_count, tip_count;
    double growth_time;
};
void branch(State &s, Random &r, double x, double y, double angle, double length,
            int depth, double start, bool root) {
    const double cosine = std::cos(angle), sine = std::sin(angle);
    const double x1 = x + cosine * length, y1 = y + sine * length, end = start + length;
    const double heading = std::atan2(y1 - y, x1 - x);
    const double along = std::cos(heading), across = std::sin(heading);
    const Glyph thin = std::abs(along) < .38 ? vertical : std::abs(along) > .92 ? underscore :
                       along * across > 0 ? slash : backslash;
    s.branches[s.branch_count++] = {x, y, x1, y1, start, end, thin, depth, root};
    s.growth_time = std::max(s.growth_time, end);
    if (depth >= (root ? 3 : 6)) {
        if (!root) s.tips[s.tip_count++] = {x1, y1, end, r.next()};
        return;
    }
    const int children = depth < 1 ? 2 : r.next() < .35 ? 3 : 2;
    for (int i = 0; i < children; ++i) {
        const double direction = children == 2 ? (i ? 1 : -1) * (.35 + r.next() * .25) : (i - 1) * .55;
        const double spread = direction + (r.next() - .5) * .2;
        const double size = length * (.68 + r.next() * .12);
        branch(s, r, x1, y1, angle + spread, size, depth + 1, end, root);
    }
}
void reset(void *memory) {
    State &s = *static_cast<State *>(memory);
    auto &grid = s.grid;
    grid.reset();
    constexpr uint32_t sky_colors[] = {0x3a6fb0, 0x6a9ad0, 0xa8c8e8, 0xe2eef4};
    constexpr uint32_t soil_colors[] = {0x1e120a, 0x3a2414, 0x5c3a20, 0x7c5430};
    constexpr uint32_t grass_colors[] = {0x2a5a1e, 0x4a8a2a, 0x7ab840};
    constexpr uint32_t bark_colors[] = {0x2a1a0e, 0x4e321c, 0x76502e, 0x9a7046};
    constexpr uint32_t leaf_colors[] = {0x1f5a1c, 0x2f7a26, 0x4e9e34, 0x86c04a, 0xc8c03a, 0xe89a2a, 0xd0581e, 0xa8301a};
    grid.gradient(sky, 10, sky_colors);
    grid.gradient(soil, 6, soil_colors);
    grid.gradient(grass, 3, grass_colors);
    grid.gradient(bark, 6, bark_colors);
    grid.gradient(leaf, 16, leaf_colors);
    grid.palette[sun] = 0xfff2b0;
    s.branch_count = s.tip_count = 0;
    s.growth_time = 0;
    Random r{42};
    branch(s, r, 0, 0, tau / 4, 6.3, 0, 0, false);
    branch(s, r, 0, 0, -tau / 4, 2.5, 1, 0, true);
    for (Falling &fall : s.falling) {
        fall.phase = r.next();
        fall.sway = r.next() * tau;
        fall.offset = (r.next() - .5) * 10;
    }
    for (int y = 0; y < ground_y; ++y) {
        for (int x = 0; x < cols; ++x) {
            s.sunshine[y * cols + x] = float(std::exp(-std::hypot((x - 76) / 2.0, y - 5) / 5) * .6);
        }
    }
    for (int y = ground_y; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            const double n = fbm(x * .15, y * .4, 2, 5);
            const int color = soil + band((1 - double(y - ground_y) / (rows - ground_y)) * 3 + n * 3, 5);
            const bool dots = noise(x * .9, y * 1.3, 7) > .85;
            s.floor_cells[(y - ground_y) * cols + x] = {grid.palette[dots ? soil + 5 : color],
                grid.ink[dots ? soil_dot : n > .62 ? medium : n > .38 ? dark : full]};
        }
    }
}
void render_branches(State &s, double growth, double shown, bool fade) {
    for (int i = 0; i < s.branch_count; ++i) {
        const Branch &branch = s.branches[i];
        if (shown <= branch.begin && !branch.root) continue;
        const double span = branch.root ? clamp(growth * 2) : clamp((shown - branch.begin) / (branch.end - branch.begin));
        if (span <= 0) continue;
        const double dx = (branch.x + (branch.x1 - branch.x) * span) - branch.x;
        const double dy = (branch.y + (branch.y1 - branch.y) * span) - branch.y;
        const double thick = branch.root ? .4 : std::max(.2, (1.9 - branch.depth * .33) * (.4 + .6 * growth));
        const int steps = int(std::ceil(std::hypot(dx, dy) * 3)) + 1;
        const int width = int(std::floor(thick * 2 + .5));
        for (int k = 0; k <= steps; ++k) {
            const double u = double(k) / steps;
            const double x = center_x + (branch.x + dx * u) * 2, y = ground_y - (branch.y + dy * u);
            if (thick < .45) {
                s.grid.put(x, y, fade ? light : branch.thin_glyph, bark + (branch.root ? 4 : 2));
            } else {
                for (int offset = -width; offset <= width; ++offset) {
                    const double level = clamp(.5 - double(offset) / (width + 1) * .45);
                    const auto glyph = fade ? light : std::abs(offset) == width ? dark : full;
                    s.grid.put(x + offset, y, glyph, bark + band(level * 6, 5));
                }
            }
        }
    }
}
void render_leaves(State &s, double t, double shown, double amount, double autumn) {
    if (amount <= .02) return;
    const float drift = float(std::sin(t * 1.3) * .3);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) s.foliage_noise[y * cols + x] = pilot::noise_fast(x * .45f + drift, y * .8f, 11);
    }
    for (int i = 0; i < s.tip_count; ++i) {
        const Tip &tip = s.tips[i];
        if (shown < tip.time) continue;
        const double radius = 3.2 * amount * (.8 + tip.seed * .4);
        const double tx = center_x + tip.x * 2, ty = ground_y - tip.y;
        const int rx = int(std::ceil(radius * 2)), ry = int(std::ceil(radius));
        const int left = std::max(0, int(std::floor(tx - rx))), right = std::min(cols - 1, int(std::floor(tx + rx)));
        const int top = std::max(0, int(std::floor(ty - ry))), bottom = std::min(rows - 1, int(std::floor(ty + ry)));
        const float cx = float(tx), cy = float(ty), inv = float(1 / radius);
        const int season = int(std::floor(autumn * 9 + tip.seed * autumn * 3));
        for (int y = top; y <= bottom; ++y) {
            const float dy = (y - cy) * inv, shade = .7f - (y - cy) * (.35f / (ry + 1));
            for (int x = left; x <= right; ++x) {
                const int cell = y * cols + x;
                const float n = s.foliage_noise[cell];
                const float dx = (x - cx) * (.5f * inv), edge = 1 - (n - .5f) * .7f;
                if (dx * dx + dy * dy > edge * edge) continue;
                const int color = leaf + std::min(15, int(std::max(0.f, std::min(1.f, shade + (n - .5f) * .6f)) * 4) + season);
                const Glyph glyph = n > .66f ? at : n > .5f ? percent : n > .3f ? dark : ampersand;
                s.grid.cells[cell] = {s.grid.palette[color], s.grid.ink[glyph]};
            }
        }
    }
}
bool render(void *memory, uint32_t us, uint8_t *out) {
    State &s = *static_cast<State *>(memory);
    auto &grid = s.grid;
    const double t = us / 1000000.0, phase = std::fmod(t + 10, 18);
    const double growth = clamp((phase - 1.2) / 7.5);
    const double leaf_growth = clamp((phase - 6.5) / 3.5);
    const double autumn = clamp((phase - 12) / 2.5), drop = clamp((phase - 14) / 2.6), fade = clamp((phase - 17) / .9);
    const float drift = float(t * .03);
    for (int y = 0; y < ground_y; ++y) {
        const float gradient = .15f + float(y) / ground_y * .55f;
        for (int x = 0; x < cols; ++x) {
            const int cell = y * cols + x;
            const float n = pilot::fbm3_fast(x * .04f + drift, y * .15f, 2);
            const float v = std::max(0.f, std::min(1.f, gradient + (n - .5f) * .5f + s.sunshine[cell]));
            grid.cells[cell] = {grid.palette[sky + std::min(9, int(v * 10))], grid.ink[std::min(3, int(v * 3.6f))]};
        }
    }
    for (int y = 3; y <= 7; ++y) {
        for (int x = 70; x <= 82; ++x) {
            const float dx = (x - 76) * .5f, dy = float(y - 5);
            if (dx * dx + dy * dy < 2.4f * 2.4f) grid.put(x, y, full, sun);
        }
    }
    std::copy(s.floor_cells, s.floor_cells + (rows - ground_y) * cols, grid.cells + ground_y * cols);
    for (int x = 0; x < cols; ++x) {
        const float n = pilot::noise_fast(x * .7f, float(t * .5), 3);
        grid.put(x, ground_y - 1, n > .6f ? slash : n > .3f ? vertical : backslash, grass + (x % 3 ? 1 : 2));
        grid.put(x, ground_y, upper, grass);
    }
    if (phase < 2.2) {
        grid.put(center_x - 1, ground_y + 2, left_paren, bark + 3);
        grid.put(center_x, ground_y + 2, seed_dot, bark + 3);
        grid.put(center_x + 1, ground_y + 2, right_paren, bark + 3);
        if (phase > .6) grid.put(center_x, ground_y + 1, vertical, grass + 1);
        if (phase > 1) {
            grid.put(center_x - 1, ground_y - 1, backslash, grass + 2);
            grid.put(center_x, ground_y - 1, vertical, grass + 2);
            grid.put(center_x + 1, ground_y - 1, slash, grass + 2);
        }
    }
    const double shown = growth * s.growth_time;
    render_branches(s, growth, shown, fade > .5);
    render_leaves(s, t, shown, leaf_growth * (1 - drop * .95) * (1 - fade), autumn);
    if (drop > 0 && fade < 1) {
        for (unsigned i = 0; i < sizeof s.falling / sizeof s.falling[0]; ++i) {
            const Falling &fall = s.falling[i];
            const double a = clamp(drop * 1.6 - fall.phase * .6);
            if (a <= 0 || a >= 1) continue;
            const Tip &tip = s.tips[i % s.tip_count];
            const double tx = center_x + tip.x * 2, ty = ground_y - tip.y;
            const double x = tx + fall.offset * a + std::sin(t * 3 + fall.sway) * 2;
            const double y = ty + (ground_y - 1 - ty) * a;
            grid.put(x, y, std::sin(t * 5 + fall.sway) > 0 ? diamond : dash, leaf + 10 + int(fall.phase * 5));
        }
    }
    grid.finish(out);
    return true;
}
} // namespace growing
} // namespace nature
} // namespace

extern "C" const iscreen_scene_program_t iscreen_scene_campfire = {
    "campfire", sizeof(nature::campfire::State), nature::campfire::reset, nature::campfire::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_bonsai_tree = {
    "bonsai-tree", sizeof(nature::bonsai::State), nature::bonsai::reset, nature::bonsai::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_growing_tree = {
    "growing-tree", sizeof(nature::growing::State), nature::growing::reset, nature::growing::render
};
