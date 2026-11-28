/* Native Studio travel landscapes. Only immutable balanced artwork is baked.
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
#include "pilot-scene-native.h"

namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
struct State { Painting f; uint8_t layer[N]; };

// Interpolate a moving noise lattice once per row, rather than hashing four
// corners for every pixel. Float arithmetic uses the M33's single precision FPU.
struct NoiseRows {
    uint8_t column[3][W];
    float weight[3][W];
    int first[3], last[3];
    int octaves;
    void prepare(float scale, float travel, int oct) {
        octaves = oct;
        for (int o = 0; o < oct; ++o) {
            first[o] = int(floorf(-travel));
            last[o] = int(floorf((W - 1) / scale - travel)) + 1;
            for (int x = 0; x < W; ++x) {
                const float p = x / scale - travel;
                const int ix = int(floorf(p));
                const float u = p - ix;
                column[o][x] = uint8_t(ix - first[o]);
                weight[o][x] = u * u * (3 - 2 * u);
            }
            scale *= .5f; travel *= 2;
        }
    }
    void row(float y, int seed, float *values) const {
        for (int x = 0; x < W; ++x) values[x] = 0;
        float amplitude = .5f, norm = 0;
        for (int o = 0; o < octaves; ++o) {
            float lattice[W + 2];
            const int iy = int(floorf(y));
            float v = y - iy; v *= v * (3 - 2 * v);
            for (int ix = first[o]; ix <= last[o]; ++ix) {
                const float a = float(noise_hash(ix, iy, seed)) * (1.0f / 4294967296.0f);
                const float b = float(noise_hash(ix, iy + 1, seed)) * (1.0f / 4294967296.0f);
                lattice[ix - first[o]] = a + (b - a) * v;
            }
            for (int x = 0; x < W; ++x) {
                const float *p = lattice + column[o][x];
                values[x] += amplitude * (p[0] + (p[1] - p[0]) * weight[o][x]);
            }
            norm += amplitude; amplitude *= .5f; y *= 2; seed += 17;
        }
        for (int x = 0; x < W; ++x) values[x] /= norm;
    }
};

void birds(Painting &f, const uint8_t *layer, double t, int n, int y, double period, uint32_t rgb) {
    const double bt = fmod(fmod(t / period, 1) + 1, 1);
    const double fx = lerp(W + 12, -30, bt), fy = y + sin(bt * 6) * 4;
    for (int i = 0; i < n; ++i) {
        const int x = roundjs(fx + (i % 4) * 5 + (i > 3 ? 2 : 0));
        const int yy = roundjs(fy + (i / 2 * 2 + i % 2) + sin(t * 2 + i * .7));
        const int wing = yy - (sin(t * 9 + i * .7) > 0);
        const Color c = color(rgb);
        f.add(x, yy, c, 1, layer, 1, true);
        f.add(x - 1, wing, c, 1, layer, 1, true);
        f.add(x + 1, wing, c, 1, layer, 1, true);
    }
}

void palm(Painting &f, double x, int h, double sway) {
    const Color c = color(0x1e3a24);
    double px = x, py = 49;
    for (int i = 0; i <= h; ++i) {
        const double u = double(i) / h;
        px = x + .2 * h * u * u + sway * u * u * 2; py = 49 - i;
        f.put(px, py, c); f.put(px + 1, py, c);
    }
    for (int k = 0; k < 7; ++k) {
        const double a = -PI * .95 + (k / 6.0) * PI * .9 + sway * .05;
        const double length = h * .42 * (.8 + ((k * 37) % 5) / 12.0);
        const double dx = cos(a) * 1.2, dy = sin(a) * .7;
        for (int j = 0; j <= length; ++j) {
            const double u = j / length;
            const double fx = px + dx * j, fy = py + dy * j + u * u * length * .55;
            f.put(fx, fy, c); if (u < .7) f.put(fx, fy + 1, c);
        }
    }
}

void puff(Painting &f, const uint8_t *layer, double t, double u, double v, double size, double speed) {
    const double span = W + size * 8;
    const double cx = fmod(fmod(u * W + t * speed, span) + span, span) - size * 4, cy = v * H;
    for (int k = 0; k < 5; ++k) {
        const double bx = cx + (k - 2) * size * .9, by = cy - (k == 1 || k == 2 ? size * .45 : 0);
        const double r = size * (k == 0 || k == 4 ? .7 : 1);
        for (int y = int(floor(by - r)); y <= by + r * .6; ++y) {
            const Color c = color(y > by + r * .15 ? 0xdce8f0 : 0xffffff);
            for (int x = int(floor(bx - r * 1.4)); x <= bx + r * 1.4; ++x) {
                // All positions are dynamic. Only the circular distance needs sqrt.
                const float dx = float((x - bx) / 1.4), dy = float(y - by);
                const float d = sqrtf(dx * dx + dy * dy) / float(r);
                if (d < 1) f.add(x, y, c, fminf(1, (1 - d) * 3) * .95f, layer, 1, true);
            }
        }
    }
}

namespace bamboo {
#include "bamboo-raft-karsts.inc"
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    if (!p || !grid) return false;
    Painting &f = static_cast<State *>(p)->f;
    if (!f.valid_background) return false;
    const uint8_t *base_layer = static_cast<State *>(p)->layer;
    const double t = us / 1000000.0;
    f.begin();
    NoiseRows noise;
    noise.prepare(24, float(t * .04), 3);
    float values[W];
    for (int y = 56; y < 76; ++y) {
        const float edge = 1 - fabsf((y - 56) / 20.0f - .5f) * 2;
        const float fade = .6f * fminf(1, edge * 1.6f);
        if (fade <= .02f) continue;
        noise.row(float(y / 4.8 + 3), 3, values);
        for (int x = 0; x < W; ++x) {
            const float a = fminf(1, fmaxf(0, (values[x] - .4f) * 2.4f)) * fade;
            if (a > .02f) f.add_cell(y * W + x, color(0xf4f0ec), a);
        }
    }
    const double x = lerp(W + 20, -40, fmod(t + 24, 60) / 60), y = 90, pole = sin(t * .9);
    for (int k = 1; k < 22; ++k) f.add(x + 16 + k * 1.3, y + 1 + k % 2, color(0xf4f0ec), (1 - k / 22.0) * .45, base_layer, 4, true);
    for (int r = 0; r < 3; ++r) f.rect(x - 14, y - 1 + r, x + 16, y + r, color(r % 2 ? 0xc8a060 : 0xe8c890));
    f.rect(x + 2, y - 7, x + 4, y - 1, color(0x2a2622));
    f.rect(x + 1, y - 9, x + 5, y - 8, color(0xe8c8a0));
    f.rect(x + 2, y - 10, x + 4, y - 9, color(0xe8c8a0));
    f.line(x + 4, y - 6, x + 12 + pole * 4, y + 6, color(0x4a3a30));
    f.rect(x - 13, y - 5, x - 12, y - 1, color(0x4a3a30));
    const double gx = x - 12, gy = y - 6;
    for (int yy = int(floor(gy - 5)); yy <= gy + 5; ++yy)
        for (int xx = int(floor(gx - 5)); xx <= gx + 5; ++xx) {
            const float dx = float(xx + .5 - gx), dy = float(yy + .5 - gy);
            const float d = sqrtf(dx * dx + dy * dy);
            if (d <= 1) f.add(xx, yy, color(0xffd27a), 1);
            else if (d < 5) f.add(xx, yy, color(0xffd27a), .6f * powf(1 - (d - 1) * .25f, 1.6f));
        }
    f.put(gx, gy, color(0xffd27a));
    f.rect(x - 6, y - 4, x - 4, y - 1, color(0x2a2622)); f.put(x - 6, y - 5, color(0x2a2622));
    const double d = fmod(t, 9) / 9;
    if (d < .5) { f.rect(x + 8, y - 4, x + 10, y - 1, color(0x2a2622)); f.put(x + 10, y - 5, color(0x2a2622)); }
    else if (d > .75) {
        const double cx = x + 22 + (d - .75) * 30;
        f.rect(cx, y + 6, cx + 3, y + 7, color(0x2a2622)); f.put(cx + 3, y + 5, color(0x2a2622));
        for (int k = 0; k < 6; ++k) f.add(cx - 2 + k, y + 8, color(0xf4f0ec), .5, base_layer, 4, true);
    } else {
        const double s = (d - .5) / .25;
        for (int k = 0; k < 8; ++k) f.add(x + 14 + cos(k) * s * 6, y + 4 + sin(k) * s * 1.5, color(0xffffff), (1 - s) * .7, base_layer, 4, true);
    }
    birds(f, base_layer, t, 5, 18, 17, 0x4a3a30);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace granite {
#include "granite-towers-lake.inc"
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    if (!p || !grid) return false;
    Painting &f = static_cast<State *>(p)->f;
    if (!f.valid_background) return false;
    const uint8_t *base_layer = static_cast<State *>(p)->layer;
    const double t = us / 1000000.0;
    f.begin();
    const int peaks[][2] = {{66, 12}, {96, 6}, {128, 14}};
    for (const auto &peak : peaks) for (int k = 0; k < 30; ++k) {
        const double p = fmod(t * .12 + k / 30.0, 1), x = peak[0] + p * 46;
        const double y = peak[1] + 2 + sin(p * 5 + peak[0]) * 2 + p * 4;
        for (int r = -1; r <= 1; ++r) f.add(x, y + r, color(0xf4ece4), (1 - p) * .55 * (r ? .5 : 1), base_layer, 1, true);
    }
    NoiseRows noise;
    noise.prepare(10, float(t * .3), 2);
    float values[W];
    for (int y = 78; y < 92; ++y) {
        noise.row(y / 2.0f, 3, values);
        for (int x = 0; x < W; ++x) if (values[x] > .62f && base_layer[y * W + x] == 4)
            f.add_cell(y * W + x, color(0xffffff), .2f);
    }
    for (int i = 0; i < 3; ++i) {
        const double x = fmod(t * 3 + i * 18, W + 40) - 20, y = 100 + i;
        const int step = int(floor(t * 3 + i)) % 2;
        f.rect(x, y - 5, x + 6, y - 3, color(0xc8885a));
        f.rect(x + 5, y - 9, x + 6, y - 5, color(0xc8885a)); f.put(x + 7, y - 9, color(0xc8885a));
        for (int l = 0; l <= 5; l += 5) f.rect(x + l, y - 3, x + l + 1, y - step, color(0x3a2a22));
    }
    const double a = t * .25, cx = 150 + cos(a) * 30, cy = 26 + sin(a) * 6;
    for (int k = -5; k <= 5; ++k) f.add(cx + k, cy + ((k < 0 ? -k : k) > 3 ? -1 : 0), color(0x1e1a1e), 1, base_layer, 1, true);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace lagoon {
#include "lagoon-overwater-huts.inc"
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    if (!p || !grid) return false;
    Painting &f = static_cast<State *>(p)->f;
    if (!f.valid_background) return false;
    const uint8_t *base_layer = static_cast<State *>(p)->layer;
    const double t = us / 1000000.0;
    f.begin();
    puff(f, base_layer, t, .3, .1, 6, .7); puff(f, base_layer, t, .75, .2, 5, .5);
    // One sine/cosine pair per frame; advance surf phase with a rotation.
    float sn = float(sin(-t * 1.4)), cs = float(cos(-t * 1.4));
    constexpr float ds = .149438132f, dc = .988771078f;
    for (int x = 0; x < W; ++x) {
        f.add(x, 52, color(0xffffff), (.5f + .5f * sn) * .9f, base_layer, 4, true);
        const float next = sn * dc + cs * ds; cs = cs * dc - sn * ds; sn = next;
    }
    const int palms[][2] = {{8, 12}, {150, 10}, {176, 13}, {186, 9}};
    for (const auto &palm_data : palms) palm(f, palm_data[0], palm_data[1], sin(t * .8 + palm_data[0]) * 1.2);
    const double rx = fmod(t * 3, W + 30) - 15, ry = 96 + sin(t * .4) * 2, flap = sin(t * 2);
    for (int k = -5; k <= 5; ++k) f.add(rx + k, ry + (k < 0 ? -k : k) * .3 * flap, color(0x3a6a8a), .5, base_layer, 5, true);
    f.add(rx, ry - 1, color(0x3a6a8a), .5, base_layer, 5, true);
    for (int k = 1; k < 6; ++k) f.add(rx - 5 - k, ry, color(0x3a6a8a), .35, base_layer, 5, true);
    const double cx = W + 12 - fmod(t * 5, W + 30), cy = 80, dip = sin(t * 6);
    for (int k = 1; k < 12; ++k) f.add(cx + 7 + k * 1.4, cy + 1, color(0xffffff), (1 - k / 12.0) * .6, base_layer, 5, true);
    f.rect(cx - 7, cy - 1, cx + 7, cy + 1, color(0xe86a4a));
    f.line(cx - 3, cy - 2, cx - 3, cy - 5, color(0x2a2a2a)); f.rect(cx - 6, cy - 5, cx + 6, cy - 4, color(0x2a2a2a));
    for (int px = -3; px <= 3; px += 6) {
        f.rect(cx + px, cy - 4, cx + px + 1, cy - 1, color(px < 0 ? 0xf2c84a : 0xffffff));
        f.put(cx + px, cy - 5, color(0x6a5040)); f.line(cx + px + 1, cy - 3, cx + px + 3, cy + 1 + dip, color(0x2a2a2a));
    }
    birds(f, base_layer, t, 3, 14, 18, 0x2a2a2a);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_bamboo_raft_karsts = {
    "bamboo-raft-karsts", sizeof(State), bamboo::reset, bamboo::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_granite_towers_lake = {
    "granite-towers-lake", sizeof(State), granite::reset, granite::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_lagoon_overwater_huts = {
    "lagoon-overwater-huts", sizeof(State), lagoon::reset, lagoon::render
};
