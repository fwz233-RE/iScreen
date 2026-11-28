/*
 * Native ports of iScreen-Animation-Studio/library/pieces/wind-grass.js and
 * fireflies.js, with helpers from the sibling library/lib/kit.js.
 * Authoritative Studio source SHA-256:
 * wind-grass.js: ff8fdd762752b3847e1364794679cd9e69ee1718f341517a54dcf45cda99ccb2
 * fireflies.js: 71cd539e26e182935ea2bfbffc4f45d6f302ef07c5bf57040aa9ffb1db800747
 * kit.js: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Source dimensions, palettes, seeds, layer order and time equations retained.
 * The caller renders at ISCREEN_SCENE_FPS (30 Hz); microseconds are real time,
 * independent of the Studio metadata's original 24/20 Hz sampling cadence.
 * State is bounded, caller-owned and allocation-free. No animation frames.
 * Float noise/trigonometry can differ at glyph or palette thresholds from JS.
 *
 * MIT License
 *
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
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
#include "iscreen_scene.h"

#include <cmath>

namespace {
namespace meadow {
constexpr double tau = 6.28318530717958647692;
constexpr int width = 96;
// Cache all glyph coverage once. Firefly halos recolor cells without changing ink.
enum Glyph { light, medium, dark, full, quote, apostrophe, comma, bar,
             slash, backslash, paren, triangle, lower, dot, bullet, disc, glyph_count };
constexpr uint32_t glyphs[glyph_count] = {
    0x2591, 0x2592, 0x2593, 0x2588, '"', '\'', ',', '|', '/', '\\', ')',
    0x25b2, 0x2584, 0xb7, 0x2022, 0x25cf
};
struct Ink {
    float value[glyph_count];
    void reset() {
        for (int i = 0; i < glyph_count; ++i) value[i] = iscreen_scene_ink(glyphs[i]);
    }
};
float clamp(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
int band(float v, int last) {
    const int i = int(std::floor(v));
    return i < 0 ? 0 : i > last ? last : i;
}
int roundjs(float v) { return int(std::floor(v + 0.5f)); }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u +
                 uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) * (1.0f / 4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x - ix, v = y - iy;
    u = u * u * (3.0f - 2.0f * u);
    v = v * v * (3.0f - 2.0f * v);
    const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed);
    const float c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    const float top = a + (b - a) * u, bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}
float fbm(float x, float y, int octaves, int seed) {
    float sum = 0.0f, amp = 0.5f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(x, y, seed + i * 17);
        norm += amp; amp *= 0.5f; x *= 2.0f; y *= 2.0f;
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
// Match kit.gradient's JS arithmetic and rounding outside the hot path.
template <size_t Count>
void gradient(uint32_t *out, int n, const uint32_t (&stops)[Count]) {
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / (n - 1) * (Count - 1);
        const int j = int(std::fmin(double(Count - 2), std::floor(t)));
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            out[i] |= uint32_t(std::floor(a + (b - a) * (t - j) + 0.5)) << shift;
        }
    }
}
template <int Rows> struct Grid {
    iscreen_scene_cell_t cells[width * Rows];
    void put(int x, int y, float ink, uint32_t rgb) {
        if (x >= 0 && y >= 0 && x < width && y < Rows) cells[y * width + x] = {rgb, ink};
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone = {width, Rows, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
};

namespace grass {
constexpr int rows = 32, field = 12, max_blades = (rows - field) * (width + 6);
constexpr int sky = 0, cloud = 10, hill = 13, base = 17, blade = 23;
struct Blade {
    float x, noise_x, inverse_height, phase, depth_light;
    uint8_t row, steps, tip;
};
struct State {
    Grid<rows> grid;
    Ink ink;
    uint32_t palette[35];
    iscreen_scene_cell_t sky_row[field];
    uint8_t hill_top[width];
    float depth_light[rows - field];
    Blade blades[max_blades];
    unsigned int blade_count;
};
void reset(void *memory) {
    State &s = *static_cast<State *>(memory);
    s.ink.reset();
    const uint32_t sky_stops[] = {0x2f6fb8, 0x5a96d6, 0x94bfe8, 0xd4e8f6};
    const uint32_t cloud_stops[] = {0xb8c8dc, 0xe4ecf4, 0xffffff};
    const uint32_t hill_stops[] = {0x3a6a4a, 0x5a8a5a, 0x80a866};
    const uint32_t base_stops[] = {0x0e2a10, 0x1a4016, 0x2a5a1c, 0x3e7424};
    const uint32_t blade_stops[] = {0x2e6a1e, 0x4c8a26, 0x78aa34, 0xa8c84c, 0xd6e48a, 0xf2f6c8};
    gradient(s.palette + sky, 10, sky_stops);
    gradient(s.palette + cloud, 3, cloud_stops);
    gradient(s.palette + hill, 4, hill_stops);
    gradient(s.palette + base, 6, base_stops);
    gradient(s.palette + blade, 12, blade_stops);
    for (int y = 0; y < field; ++y) {
        const float v = clamp(0.2f + (float(y) / field) * 0.6f);
        s.sky_row[y] = {s.palette[sky + band(v * 10.0f, 9)], s.ink.value[light + band(v * 3.0f, 2)]};
    }
    for (int x = 0; x < width; ++x)
        s.hill_top[x] = uint8_t(field - 1 - int(std::floor(fbm(x * 0.03f, 2.0f, 3, 3) * 4.0f)));
    Random r{31};
    // Consume the entire original jit prefix; each row needs only 96 scratch values.
    for (int i = 0; i < field * width; ++i) r.next();
    s.blade_count = 0;
    for (int y = field; y < rows; ++y) {
        double jitter[width];
        for (double &j : jitter) j = r.next();
        const double depth = double(y - field) / (rows - field);
        const int height = 1 + int(std::floor(depth * 6.5));
        s.depth_light[y - field] = float(depth * 0.25);
        for (int x = -6; x < width; ++x) {
            const double j = jitter[(x + 6) % width];
            if (depth < 0.5 && j < 0.3) continue;
            const double bx = x + j * 0.9, h = height * (0.75 + j * 0.5);
            Blade &b = s.blades[s.blade_count++];
            b.x = float(bx); b.noise_x = float(bx * 0.035);
            b.inverse_height = float(1.0 / h); b.phase = float(x * 0.4 + y);
            b.depth_light = float(depth * 0.2); b.row = uint8_t(y);
            b.steps = uint8_t(std::floor(h));
            // Only the last integer segment can satisfy k >= h - 0.5.
            b.tip = uint8_t(j > 0.75 && b.steps >= h - 0.5);
        }
    }
}
bool render(void *memory, uint32_t time_us, uint8_t *out) {
    State &s = *static_cast<State *>(memory);
    const float t = time_us / 1000000.0f;
    const float gust_x = t * 0.55f, gust_y = t * 0.05f, flutter = t * 2.3f;
    // Every source cell is written before blades are overlaid; no clear is needed.
    for (int y = 0; y < field; ++y) for (int x = 0; x < width; ++x) {
        const float c = fbm(x * 0.045f - t * 0.12f, y * 0.25f, 4, 7);
        if (c > 0.56f) s.grid.put(x, y, s.ink.value[c > 0.66f ? full : c > 0.6f ? dark : medium],
                                s.palette[cloud + band((c - 0.56f) * 22.0f, 2)]);
        else s.grid.cells[y * width + x] = s.sky_row[y];
    }
    for (int x = 0; x < width; ++x) for (int y = s.hill_top[x]; y < field + 1; ++y)
        s.grid.put(x, y, s.ink.value[dark], s.palette[hill + band(float(y - s.hill_top[x]), 3)]);
    for (int y = field; y < rows; ++y) for (int x = 0; x < width; ++x) {
        const float gust = fbm(x * 0.035f - gust_x, y * 0.06f + gust_y, 3, 2);
        const float v = clamp(0.2f + (gust - 0.4f) * 1.4f + s.depth_light[y - field]);
        s.grid.put(x, y, s.ink.value[v > 0.55f ? dark : full], s.palette[base + band(v * 6.0f, 5)]);
    }
    for (unsigned int i = 0; i < s.blade_count; ++i) {
        const Blade &b = s.blades[i];
        const float gust = fbm(b.noise_x - gust_x, b.row * 0.06f + gust_y, 3, 2);
        const float bend = (gust - 0.35f) * 2.6f + std::sin(flutter + b.phase) * 0.12f;
        for (int k = 1; k <= b.steps; ++k) {
            const float u = k * b.inverse_height;
            const float offset = bend * u * k * 0.9f, slope = bend * 1.8f * u;
            const Glyph ch = b.tip && k == b.steps ? apostrophe : slope > 0.55f ? slash :
                             slope < -0.45f ? backslash : slope > 0.25f ? paren : bar;
            const float lum = clamp(u * 0.55f + (gust - 0.4f) * 1.2f + b.depth_light);
            s.grid.put(int(std::floor(b.x + offset)), b.row - k + 1, s.ink.value[ch],
                       s.palette[blade + band(lum * 12.0f, 11)]);
        }
    }
    s.grid.finish(out);
    return true;
}
} // namespace grass

namespace fireflies {
constexpr int rows = 34, field = 17, star_count = 30, fly_count = 48;
constexpr int sky = 0, tree = 14, mead = 17, glow = 27, star = 32;
struct Star { uint8_t x, y; float phase; };
struct Fly { float x, y, phase, speed, ax, ay, blink, blink_phase; };
struct State {
    Grid<rows> grid;
    Ink ink;
    uint32_t palette[33];
    uint8_t tree_top[width];
    // Only visible treeline cells are retained; meadow replaces rows 17 and 18.
    iscreen_scene_cell_t trees[width * field];
    float sky_depth[field + 2], meadow_depth[rows - field];
    float halo_distance[5 * 11];
    Star stars[star_count];
    Fly flies[fly_count];
};
void reset(void *memory) {
    State &s = *static_cast<State *>(memory);
    s.ink.reset();
    const uint32_t sky_stops[] = {0x0c0c2e, 0x24184a, 0x4c2a62, 0x8a3e66, 0xd06a52, 0xf0a85a};
    const uint32_t tree_stops[] = {0x030606, 0x071210, 0x0d1c16};
    const uint32_t mead_stops[] = {0x050c08, 0x0a1a10, 0x123018, 0x1e4622, 0x2e5e2a};
    const uint32_t glow_stops[] = {0x3a5a1a, 0x7a9a20, 0xc8e040, 0xf4ff9a, 0xffffe0};
    gradient(s.palette + sky, 14, sky_stops);
    gradient(s.palette + tree, 3, tree_stops);
    gradient(s.palette + mead, 10, mead_stops);
    gradient(s.palette + glow, 5, glow_stops);
    s.palette[star] = 0xe6e0ff;
    for (int x = 0; x < width; ++x) {
        s.tree_top[x] = uint8_t(9 + int(std::floor(fbm(x * 0.09f, 3.0f, 4, 8) * 7.0f -
                                                  std::fmax(0.0f, std::sin(x * 0.21f) * 2.0f))));
        for (int y = s.tree_top[x]; y < field; ++y) {
            const float n = noise(x * 0.4f, y * 0.6f, 2);
            const Glyph ch = y == s.tree_top[x] ? (n > 0.5f ? triangle : lower) : n > 0.7f ? dark : full;
            s.trees[y * width + x] = {s.palette[tree + band(n * 3.0f, 2)], s.ink.value[ch]};
        }
    }
    for (int y = 0; y < field + 2; ++y) s.sky_depth[y] = float(double(y) / (field + 2) * 0.9);
    for (int y = field; y < rows; ++y) s.meadow_depth[y - field] = float(double(y - field) / (rows - field) * 0.5);
    for (int dy = -2; dy <= 2; ++dy) for (int dx = -5; dx <= 5; ++dx)
        s.halo_distance[(dy + 2) * 11 + dx + 5] = std::sqrt(dx * dx * 0.25f + float(dy * dy));
    Random r{77};
    for (Star &a : s.stars) {
        a.x = uint8_t(r.next() * width); a.y = uint8_t(r.next() * 7);
        a.phase = float(r.next() * tau);
    }
    for (Fly &f : s.flies) {
        f.x = float(r.next() * width); f.y = float(field - 6 + r.next() * (rows - field + 5));
        f.phase = float(r.next() * tau); f.speed = float(0.6 + r.next() * 0.9);
        f.ax = float(3 + r.next() * 6); f.ay = float(1 + r.next() * 2);
        f.blink = float(1.2 + r.next() * 1.6); f.blink_phase = float(r.next() * tau);
    }
}
bool render(void *memory, uint32_t time_us, uint8_t *out) {
    State &s = *static_cast<State *>(memory);
    const float t = time_us / 1000000.0f;
    for (int y = 0; y < field + 2; ++y) for (int x = 0; x < width; ++x) {
        const float c = fbm(x * 0.03f + t * 0.02f, y * 0.2f, 3, 1);
        const float v = clamp(s.sky_depth[y] + (c - 0.5f) * 0.35f);
        s.grid.put(x, y, s.ink.value[light + band(c * 3.5f + 0.5f, 3)],
                   s.palette[sky + band(v * 14.0f, 13)]);
    }
    for (const Star &a : s.stars) if (std::sin(t * 1.1f + a.phase) > 0.0f)
        s.grid.put(a.x, a.y, s.ink.value[dot], s.palette[star]);
    for (int x = 0; x < width; ++x) for (int y = s.tree_top[x]; y < field; ++y)
        s.grid.cells[y * width + x] = s.trees[y * width + x];
    constexpr Glyph grass_glyph[] = {quote, apostrophe, comma, bar, slash, backslash};
    for (int y = field; y < rows; ++y) for (int x = 0; x < width; ++x) {
        const float n = fbm(x * 0.08f - t * 0.05f, y * 0.3f, 3, 4);
        const float sway = noise(x * 0.15f + t * 0.4f, y * 0.3f, 6);
        const float v = clamp(0.15f + s.meadow_depth[y - field] + (n - 0.5f) * 0.8f);
        const Glyph ch = n > 0.58f ? grass_glyph[int(std::floor(sway * 6.0f)) % 6] : v > 0.5f ? dark : medium;
        s.grid.put(x, y, s.ink.value[ch], s.palette[mead + band(v * 10.0f, 9)]);
    }
    for (const Fly &f : s.flies) {
        const float phase = t * f.speed;
        const float x = f.x + std::sin(phase * 0.5f + f.phase) * f.ax +
                        std::sin(phase * 1.3f + f.phase * 2.0f) * 1.5f;
        const float y = f.y + std::cos(phase * 0.7f + f.phase) * f.ay;
        const float on = clamp((std::sin(t * f.blink + f.blink_phase) - 0.1f) / 0.6f);
        const int xi = roundjs(x), yi = roundjs(y);
        if (on > 0.15f) {
            const float inverse_radius = 1.0f / (0.8f + on * 1.3f);
            for (int dy = -2; dy <= 2; ++dy) for (int dx = -5; dx <= 5; ++dx) {
                const int xx = xi + dx, yy = yi + dy;
                if ((!dx && !dy) || xx < 0 || xx >= width || yy < 0 || yy >= rows) continue;
                const float d = s.halo_distance[(dy + 2) * 11 + dx + 5] * inverse_radius;
                if (d >= 1.0f) continue;
                const int level = int(std::floor((1.0f - d) * on * 2.4f));
                if (level > 0) {
                    // kit.Grid.get/set retains the existing glyph, including
                    // an earlier fly; only its colour changes in this layer.
                    s.grid.cells[yy * width + xx].rgb = s.palette[glow + (level - 1 > 2 ? 2 : level - 1)];
                }
            }
            s.grid.put(xi, yi, s.ink.value[on > 0.6f ? disc : bullet], s.palette[glow + (on > 0.6f ? 4 : 3)]);
        } else s.grid.put(xi, yi, s.ink.value[dot], s.palette[glow]);
    }
    s.grid.finish(out);
    return true;
}
} // namespace fireflies
} // namespace meadow
} // namespace

extern "C" const iscreen_scene_program_t iscreen_scene_wind_grass = {
    "wind-grass", sizeof(meadow::grass::State), meadow::grass::reset, meadow::grass::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_fireflies = {
    "fireflies", sizeof(meadow::fireflies::State), meadow::fireflies::reset, meadow::fireflies::render
};
