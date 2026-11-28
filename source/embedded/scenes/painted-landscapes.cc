/* Native ports of painted scenes from library/pieces and their shared
 * scene.js movement helpers. Only the immutable RGB background and mask
 * are baked. All motion and dot sizes are calculated on the board.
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
#include <algorithm>

namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
struct State {
    Painting painting;
    uint8_t layer[N];
    float fall_sin[W], fall_cos[W];
    uint8_t mist_columns[W][3];
    float mist_weights[W][3];
};

void prepare_fall_phases(State &s)
{
    for (int x = 0; x < W; ++x) {
        const double phase = sin(x * 91.7) * 4375.5;
        const double angle = (phase - floor(phase)) * 16.5;
        s.fall_sin[x] = float(sin(angle));
        s.fall_cos[x] = float(cos(angle));
    }
}

void setup(State &s, const uint8_t *packed, size_t bytes)
{
    s.painting.reset_background_compact(packed, bytes, s.layer);
    prepare_fall_phases(s);
}

void falls(State &s, double t, int x0, int x1, int y0, int y1, double speed, int mask,
           Color blue = color(0xa9c8dc))
{
    const Color white = color(0xffffff);
    const double phase = (y0 - t * speed) * 0.55;
    const float time_sin = float(sin(phase)), time_cos = float(cos(phase));
    float sine[W], cosine[W];
    for (int x = x0; x < x1; ++x) {
        sine[x] = time_sin * s.fall_cos[x] + time_cos * s.fall_sin[x];
        cosine[x] = time_cos * s.fall_cos[x] - time_sin * s.fall_sin[x];
    }
    // Walk contiguous pixels in PSRAM. Each column keeps its own phase.
    constexpr float step_sin = 0.522687229f, step_cos = 0.852524522f;
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const int cell = x + y * W;
        if (mask < 0 || s.layer[cell] == mask)
            s.painting.add_cell(cell, sine[x] > 0.1f ? white : blue, 0.85f);
        const float next = sine[x] * step_cos + cosine[x] * step_sin;
        cosine[x] = cosine[x] * step_cos - sine[x] * step_sin;
        sine[x] = next;
    }
}

struct MistRow {
    // Scales in these scenes are at least 10, so even the fourth step of
    // the lattice uses fewer than W nodes across a row.
    float lattice[3][W + 2];
    void prepare(float start, float end, float y, int seed)
    {
        constexpr float hash_to_unit = 1.0f / 4294967296.0f;
        for (int octave = 0; octave < 3; ++octave) {
            const int iy = int(floorf(y));
            float v = y - iy;
            v *= v * (3 - 2 * v);
            const int first = int(floorf(start)), last = int(floorf(end)) + 1;
            for (int x = first; x <= last; ++x) {
                const float top = float(noise_hash(x, iy, seed)) * hash_to_unit;
                const float bottom = float(noise_hash(x, iy + 1, seed)) * hash_to_unit;
                lattice[octave][x - first] = top + (bottom - top) * v;
            }
            start *= 2; end *= 2; y *= 2; seed += 17;
        }
    }
    float at(const uint8_t (&columns)[3], const float (&weights)[3]) const
    {
        float sum = 0;
        for (int octave = 0; octave < 3; ++octave) {
            const float *neighbor = &lattice[octave][columns[octave]];
            sum += float(4 >> octave) * (neighbor[0] + (neighbor[1] - neighbor[0]) * weights[octave]);
        }
        return sum * (1.0f / 7.0f);
    }
};

void mist(State &s, double t, int y0, int y1, float alpha, float speed, float scale, float cut, int seed,
          uint32_t rgb = 0xeef6ff)
{
    const Color cloud = color(rgb);
    const float travel = float(t) * speed;
    const float inv_scale = 1.0f / scale;
    MistRow row;
    // Every row samples the same horizontal coordinates this frame.
    for (int x = 0; x < W; ++x) {
        float position = x * inv_scale - travel;
        float start = -travel;
        for (int octave = 0; octave < 3; ++octave) {
            const int ix = int(position) - (position < int(position));
            const int left = int(start) - (start < int(start));
            const float fraction = position - ix;
            s.mist_columns[x][octave] = uint8_t(ix - left);
            s.mist_weights[x][octave] = fraction * (fraction * (3 - 2 * fraction));
            position *= 2;
            start *= 2;
        }
    }
    for (int y = y0; y < y1; ++y) {
        const float edge = 1.0f - fabsf(float(y - y0) / (y1 - y0) - 0.5f) * 2.0f;
        const float shadow = alpha * std::min(1.0f, edge * 1.6f);
        if (shadow <= 0.02f) continue;
        row.prepare(-travel, (W - 1) * inv_scale - travel, y * inv_scale * 5.0f + seed, seed);
        for (int x = 0; x < W; ++x) {
            const float noise = row.at(s.mist_columns[x], s.mist_weights[x]);
            const float blend = std::max(0.0f, std::min(1.0f, (noise - cut) * 2.4f)) * shadow;
            if (blend > 0.02f) s.painting.add_cell(x + y * W, cloud, blend);
        }
    }
}

void birds(State &s, double t, int n, int y, double period, uint32_t rgb, double spread, int last_mask = 1)
{
    const double bt = fmod(fmod(t / period, 1) + 1, 1);
    const double fx = lerp(W + 12, -30, bt), fy = y + sin(bt * 6) * 4;
    for (int i = 0; i < n; ++i) {
        const int x = roundjs(fx + ((i % 4) * 5 + (i > 3 ? 2 : 0)) * spread);
        const int yy = roundjs(fy + (i / 2 * 2 + i % 2) * spread + sin(t * 2 + i * 0.7));
        const int wing = yy - (sin(t * 9 + i * 0.7) > 0);
        const Color c = color(rgb);
        const auto paint = [&](int px, int py) {
            if (px < 0 || px >= W || py < 0 || py >= H) return;
            const int cell = px + py * W, terrain = s.layer[cell];
            if (!last_mask || (terrain >= 1 && terrain <= last_mask)) s.painting.put(px, py, c);
        };
        paint(x, yy);
        paint(x - 1, wing);
        paint(x + 1, wing);
    }
}

namespace black_sand {
#include "black-sand-falls.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    falls(s, t, 96, 112, 19, 80, 30, 3);
    mist(s, t, 60, 92, 0.8f, -0.08f, 12, 0.35f, 3);
    const double progress = fmod(t, 30) / 30;
    const double x = lerp(30, 82, progress);
    const int y = roundjs(lerp(104, 86, progress)), step = int(t * 3) % 2;
    f.put(x, y - 3, color(0xffd23a));
    f.put(x, y - 2, color(0xe84a3a));
    f.put(x, y - 1, color(0xe84a3a));
    f.put(x - step, y, color(0x2a1c18));
    f.put(x + 1 - step, y, color(0x2a1c18));
    for (int i = 0; i < 3; ++i) {
        const double fly_x = fmod(t * (8 + i * 3) + i * 60, W + 30) - 15;
        const double fly_y = 36 + i * 8 + sin(t + i) * 3;
        for (int dx = -2; dx <= 2; ++dx) f.put(fly_x + dx, fly_y - (abs(dx) == 1), color(0xffffff));
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace granite {
#include "granite-valley-falls.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    falls(s, t, 53, 57, 32, 78, 28, -1);
    mist(s, t, 66, 86, 0.55f, -0.06f, 10, 0.4f, 3);
    const int line = int(floor(76 - fmod(t, 30) / 30 * 50));
    for (int y = line; y < 76; ++y)
        for (int x = 156; x < 186; ++x)
            if (s.layer[x + y * W] == 2) f.add_cell(x + y * W, color(0x5a4a6a), 0.35f);
    birds(s, t, 4, 14, 16, 0x1e1a24, 1);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace rainbow {
#include "thundering-falls-rainbow.inc"
constexpr uint32_t COLORS[] = {0xe84a4a, 0xf8a83a, 0xf8e84a, 0x4ac84a, 0x4a8ae8, 0x8a5ae8};
constexpr int ARC_SAMPLES = 237; // [0.15, pi - 0.15) in 0.012 increments
constexpr int lip = 40, foot = 86;
constexpr unsigned mask_words = W / 32;
struct WaterPixel { float r, g, b; };
struct RainbowState {
    State scene;
    WaterPixel water[foot - lip][2][2]; // row, gap, bright streak
    uint32_t water_mask[foot - lip][mask_words];
    uint16_t arc[6][ARC_SAMPLES];
    unsigned counts[6];
    bool uniform_water_rows;
};

bool gap_column(int x) {
    return (x >= 34 && x < 37) || (x >= 92 && x < 95) || (x >= 150 && x < 153);
}

void prepare_water(RainbowState &s)
{
    const float streak[2][3] = {{169, 200, 220}, {255, 255, 255}};
    const float gap_color[3] = {42, 42, 50};
    memset(s.water_mask, 0, sizeof s.water_mask);
    s.uniform_water_rows = true;
    for (int y = lip; y < foot; ++y) {
        int reference = -1;
        for (int x = 0; x < W; ++x) {
            const int cell = x + y * W;
            if (s.scene.layer[cell] != 3) continue;
            s.water_mask[y - lip][x / 32] |= UINT32_C(1) << (x % 32);
            if (reference < 0) reference = cell;
            else if (memcmp(s.scene.painting.background + cell * 3,
                            s.scene.painting.background + reference * 3, 3 * sizeof(float)) != 0)
                s.uniform_water_rows = false;
        }
        if (reference < 0) continue;
        const float *base = s.scene.painting.background + reference * 3;
        // The waterfall face is painted with one RGB value per row. The
        // two possible streak colors and the stripes crossing them are fixed.
        for (int tone = 0; tone < 2; ++tone) {
            float water[3], dark[3];
            for (int channel = 0; channel < 3; ++channel) {
                water[channel] = base[channel] + (streak[tone][channel] - base[channel]) * 0.85f;
                dark[channel] = water[channel] + (gap_color[channel] - water[channel]) * 0.6f;
            }
            s.water[y - lip][0][tone] = {water[0], water[1], water[2]};
            s.water[y - lip][1][tone] = {dark[0], dark[1], dark[2]};
        }
    }
}

void draw_water(RainbowState &s, double t)
{
    if (!s.uniform_water_rows) {
        falls(s.scene, t, 0, W, lip, foot, 26, 3);
        for (int y = 44; y < foot; ++y) for (int x = 0; x < W; ++x) {
            const int cell = x + y * W;
            if (gap_column(x) && s.scene.layer[cell] == 3)
                s.scene.painting.add_cell(cell, color(0x2a2a32), 0.6f);
        }
        return;
    }
    const double phase = (lip - t * 26) * 0.55;
    const float phase_sin = float(sin(phase)), phase_cos = float(cos(phase));
    float sine[W], cosine[W];
    for (int x = 0; x < W; ++x) {
        sine[x] = phase_sin * s.scene.fall_cos[x] + phase_cos * s.scene.fall_sin[x];
        cosine[x] = phase_cos * s.scene.fall_cos[x] - phase_sin * s.scene.fall_sin[x];
    }
    Painting &painting = s.scene.painting;
    constexpr float step_sin = 0.522687229f, step_cos = 0.852524522f;
    for (int y = lip; y < foot; ++y) {
        const uint32_t *mask = s.water_mask[y - lip];
        memcpy(painting.touched + y * mask_words, mask, sizeof s.water_mask[0]);
        float *pixels = painting.rgb + y * W * 3;
        const auto &row = s.water[y - lip];
        for (int x = 0; x < W; ++x) {
            if (mask[x / 32] & (UINT32_C(1) << (x % 32))) {
                const WaterPixel &pixel = row[y >= 44 && gap_column(x)][sine[x] > 0.1f];
                pixels[x * 3] = pixel.r;
                pixels[x * 3 + 1] = pixel.g;
                pixels[x * 3 + 2] = pixel.b;
            }
            const float next = sine[x] * step_cos + cosine[x] * step_sin;
            cosine[x] = cosine[x] * step_cos - sine[x] * step_sin;
            sine[x] = next;
        }
    }
}
void reset(void *p)
{
    RainbowState &s = *static_cast<RainbowState *>(p);
    setup(s.scene, base_rgb_asset, sizeof base_rgb_asset);
    if (!s.scene.painting.valid_background) return;
    prepare_water(s);
    for (int k = 0; k < 6; ++k) {
        s.counts[k] = 0;
        const double r = 64 - k * 1.6;
        for (double a = 0.15; a < PI - 0.15; a += 0.012) {
            const double y = 112 - sin(a) * r;
            const int x = roundjs(96 + cos(a) * r * 1.4), iy = roundjs(y);
            if (y > 52 && iy < H && x >= 0 && x < W)
                s.arc[k][s.counts[k]++] = uint16_t(x + iy * W);
        }
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    RainbowState &state = *static_cast<RainbowState *>(p);
    State &s = state.scene;
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    draw_water(state, t);
    mist(s, t, 56, 104, 0.95f, -0.12f, 18, 0.32f, 7);
    for (int k = 0; k < 6; ++k)
        for (unsigned i = 0; i < state.counts[k]; ++i)
            f.add_cell(state.arc[k][i], color(COLORS[k]), 0.45f);
    birds(s, t, 2, 22, 12, 0x1e1e28, 2);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

void thick_line(Painting &f, double x0, double y0, double x1, double y1, Color c, int width)
{
    const int steps = std::max(1, int(ceil(hypot(x1 - x0, y1 - y0) * 2)));
    for (int i = 0; i <= steps; ++i) {
        const double x = lerp(x0, x1, double(i) / steps), y = lerp(y0, y1, double(i) / steps);
        for (int dy = -(width - 1) / 2; dy <= width / 2; ++dy)
            for (int dx = -(width - 1) / 2; dx <= width / 2; ++dx) f.put(x + dx, y + dy, c);
    }
}

namespace giraffes {
#include "giraffes-below-peak.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
void animal(Painting &f, double x, double y, double scale, double phase, int dir)
{
    const Color hide = color(0xf0b860), spot = color(0x5a3a22);
    const double bob = sin(phase) * 2 * scale;
    f.rect(x - 5 * scale, y - 16 * scale, x + 5 * scale, y - 11 * scale, hide);
    for (int k = 0; k < 6; ++k) f.put(x - 4 * scale + k * 1.7 * scale, y - 14 * scale + (k % 2) * scale, spot);
    constexpr int legs[] = {-4, -2, 2, 4};
    for (int lx : legs) {
        const double left = x + lx * scale;
        f.rect(left, y - 11 * scale, left + std::max(1.0, scale * 0.8), y, hide);
    }
    const double nx = x + dir * 4 * scale, ny = y - 16 * scale;
    thick_line(f, nx, ny, nx + dir * 4 * scale, ny - 12 * scale + bob, hide, std::max(1, roundjs(scale * 1.2)));
    f.rect(nx + dir * 3 * scale, ny - 14 * scale + bob, nx + dir * 7 * scale, ny - 11 * scale + bob, hide);
    f.put(nx + dir * 4 * scale, ny - 15 * scale + bob, spot);
    f.line(x - dir * 5 * scale, y - 15 * scale, x - dir * 7 * scale, y - 10 * scale, spot);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    mist(s, t, 46, 62, 0.6f, 0.04f, 28, 0.42f, 3, 0xf0d8a8);
    animal(f, 66 + sin(t * 0.05) * 16, 104, 2.2, t * 0.6, 1);
    animal(f, 124 + sin(t * 0.04 + 2) * 12, 96, 1.6, t * 0.7 + 1, -1);
    animal(f, 100 + sin(t * 0.06 + 4) * 8, 88, 1, t * 0.5 + 2, 1);
    birds(s, t, 7, 20, 15, 0x1e1612, 1);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace stone_pillars {
#include "stone-pillar-forest.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    mist(s, t, 58, 96, 0.7f, 0.08f, 30, 0.4f, 3, 0xffffff);
    mist(s, t, 84, H, 0.6f, 0.12f, 24, 0.38f, 8, 0xffffff);
    const Color cable = color(0x4a4a4a);
    f.line(0, 22, W, 40, cable);
    const double phase = fmod(t, 40) / 20;
    const double x = lerp(10, W - 14, phase < 1 ? phase : 2 - phase), y = lerp(22, 40, x / W);
    f.line(x + 2, y, x + 2, y + 4, cable);
    f.rect(x - 1, y + 4, x + 6, y + 9, color(0xe86a4a));
    f.rect(x, y + 5, x + 5, y + 7, color(0xf2c84a));
    birds(s, t, 5, 48, 15, 0x2a2a2a, 1.2, 0);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace grand_canyon {
#include "grand-canyon-rim.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
void cloud(State &s, double t, double u, double length, double v, double thick, uint32_t rgb, double speed)
{
    const double span = W * (1 + length) + 20, half = length * W / 2;
    const float cx = float(fmod(fmod(u * W - t * speed * 1.6, span) + span, span) - half - 10);
    const float cy = float(v * H), thickness = float(thick), inv_half = float(1 / half);
    const int first = std::max(0, int(floor(cx - half))), last = std::min(W, int(ceil(cx + half)));
    const Color c = color(rgb);
    for (int x = first; x < last; ++x) {
        const float along = 1 - fabsf((x - cx) * inv_half);
        if (along <= 0) continue;
        const float wobble = float(sin(x * 0.11 + v * 40) * thick);
        for (int y = int(floor(cy - thickness * 3)); y <= cy + thickness * 3; ++y) {
            const int cell = x + y * W;
            if (s.layer[cell] != 1) continue;
            const float alpha = std::min(1.0f, along * 2) * std::max(0.0f,
                1 - fabsf(y - cy - wobble) / (thickness * 1.6f * (0.4f + along)));
            if (alpha > 0.05f) s.painting.add_cell(cell, c, alpha * 0.7f);
        }
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    cloud(s, t, 0.2, 0.32, 0.14, 1.2, 0xf4b090, 0.4);
    cloud(s, t, 0.7, 0.26, 0.24, 1, 0xc890a8, 0.35);
    const Color raven = color(0x1a1214);
    for (int i = 0; i < 2; ++i) {
        const double a = t * 0.35 + i * 3, x = 110 + cos(a) * (26 + i * 10), y = 50 + sin(a) * 6;
        const int tip = sin(t * 2 + i) > 0.7 ? -1 : 0;
        f.put(x, y, raven);
        for (int side = -1; side <= 1; side += 2) {
            f.put(x + side, y - 1, raven);
            f.put(x + 2 * side, y - 1 + tip, raven);
            f.put(x + 3 * side, y + tip, raven);
        }
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace outback {
#include "red-rock-outback-dusk.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
void animal(Painting &f, double x, double y, double phase, double scale)
{
    const double hop = fabs(sin(phase)) * 5 * scale, yy = y - hop;
    const Color fur = color(0x5a3a2a);
    const double cy = yy - 4 * scale, rx = 3 * scale, ry = 2.2 * scale;
    for (int iy = int(floor(cy - ry - 1)); iy < int(ceil(cy + ry + 1)); ++iy)
        for (int ix = int(floor(x - rx - 1)); ix < int(ceil(x + rx + 1)); ++ix) {
            const double dx = (ix + 0.5 - x) / rx, dy = (iy + 0.5 - cy) / ry;
            if (dx * dx + dy * dy <= 1) f.put(ix, iy, fur);
        }
    f.rect(x + 2 * scale, yy - 8 * scale, x + 3.5 * scale, yy - 5 * scale, fur);
    f.put(x + 3 * scale, yy - 9 * scale, fur);
    f.line(x - 2 * scale, yy - 3 * scale, x - 7 * scale, yy - scale + hop * 0.2, fur);
    f.line(x, yy - 2 * scale, x + scale, yy, fur);
    f.line(x + scale, yy, x + 3 * scale, yy, fur);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    for (int i = 0; i < 3; ++i) {
        const double x = fmod(t * 12 + i * 22, W + 60) - 30, y = 96 + i * 4, phase = t * 5 + i;
        for (int k = 1; k < 8; ++k)
            f.add(x - 4 - k * 2, y - fabs(sin(phase - k * 0.3)) * 2, color(0xe8b080), (1 - k / 8.0) * 0.4);
        animal(f, x, y, phase, 1 + i * 0.15);
    }
    const double a = t * 0.3, ex = 150 + cos(a) * 24, ey = 18 + sin(a) * 5;
    for (int k = -4; k <= 4; ++k) f.add(ex + k, ey - (abs(k) > 2), color(0x1e1210), 1, s.layer, 1, true);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace fjord {
#include "fjord-ferry-passage.inc"
void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    reset_asset(s.painting, s.layer);

    prepare_fall_phases(s);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    falls(s, t, 24, 26, 12, 71, 24, 3);
    falls(s, t, 168, 170, 12, 71, 24, 3);
    const double progress = fmod(t, 24) / 24;
    const double scale = lerp(1.3, 0.35, progress), x = lerp(70, 98, progress), y = lerp(100, 74, progress);
    const Color spray = color(0xf4f0e8);
    for (int k = 1; k < 16; ++k) {
        const double a = (1 - k / 16.0) * 0.5;
        f.add(x - k * 0.8 * scale, y + k * 1.2 * scale, spray, a, s.layer, 5, true);
        f.add(x + 12 * scale + k * 0.8 * scale, y + k * 1.2 * scale, spray, a, s.layer, 5, true);
    }
    f.rect(x, y - 4 * scale, x + 12 * scale, y, color(0xffffff));
    f.rect(x, y - scale, x + 12 * scale, y, color(0xc83a2a));
    f.rect(x + 2 * scale, y - 8 * scale, x + 9 * scale, y - 4 * scale, spray);
    f.rect(x + 7 * scale, y - 11 * scale, x + 9 * scale, y - 8 * scale, color(0x1e1e2a));
    birds(s, t, 5, 26, 14, 0xffffff, 1.3, 2);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace canoe {
#include "turquoise-lake-canoe.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    mist(s, t, 68, 86, 0.45f, 0.05f, 24, 0.48f, 3, 0xf4ece4);
    constexpr double span = W + 60, y = 94;
    const double x = fmod(fmod(0.2 * span + t * 4, span) + span, span) - 30;
    const Color foam = color(0xffffff), hull = color(0xe83a2a), paddle = color(0x1e1a1e);
    for (int k = 2; k < 22; ++k) {
        const double a = (1 - k / 22.0) * 0.45;
        f.add(x - k, y + 1 + k * 0.2, foam, a, s.layer, 4, true);
        f.add(x - k, y - k * 0.12, foam, a * 0.6, s.layer, 4, true);
    }
    for (int i = -9; i <= 9; ++i) {
        const double u = abs(i) / 9.0, lift = u * u * u * 2;
        f.put(x + i, y - lift, hull);
        f.put(x + i, y + 1 - lift * 0.5, hull);
    }
    for (int i = 0; i < 2; ++i) {
        const double px = x + (i ? 4 : -4);
        f.rect(px, y - 5, px + 1, y - 1, i ? paddle : color(0xffd23a));
        f.put(px, y - 6, color(0xf4ece4));
        f.line(px, y - 3, px + (sin(t * 2.2 + i * PI) > 0 ? 3 : -3), y + 2, paddle);
    }
    birds(s, t, 4, 12, 17, 0x1e1a1e, 1);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

void person(Painting &f, double x, int y, uint32_t jacket, uint32_t face, uint32_t shoes, int step)
{
    f.put(x, y - 3, color(face));
    f.put(x, y - 2, color(jacket));
    f.put(x, y - 1, color(jacket));
    f.put(x - step, y, color(shoes));
    f.put(x + 1 - step, y, color(shoes));
}

namespace basalt {
#include "basalt-column-coast.inc"
struct Coast {
    State scene;
    float swell[4][W], ripple[4][W], foam[4][W];
};
void reset(void *p)
{
    Coast &s = *static_cast<Coast *>(p);
    setup(s.scene, base_rgb_asset, sizeof base_rgb_asset);
    for (int k = 0; k < 4; ++k) for (int x = 0; x < W; ++x) {
        s.swell[k][x] = float(sin(x * 0.07 + k * 2.1) * 3);
        s.ripple[k][x] = float(sin(x * 0.19 + k) * 0.8);
        s.foam[k][x] = float(0.6 + 0.4 * fbm(x / 6.0, k * 3, 2, 9));
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    Coast &coast = *static_cast<Coast *>(p);
    State &s = coast.scene;
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0, phase = fmod(t, 5) / 5;
    f.begin();
    const Color foam = color(0xf4f8f8);
    for (int k = 0; k < 4; ++k) {
        const double v = fmod(fmod(t / 5 + k / 4.0, 1) + 1, 1);
        const float y = float(lerp(54, 80, pow(v, 0.8)));
        const float fade = float(v < 0.85 ? 0.85 : (1 - v) * 5.6), envelope = float(1 - v);
        for (int x = 0; x < W; ++x) {
            const int row = int(y + coast.swell[k][x] * envelope + coast.ripple[k][x] + 0.5f);
            const int cell = x + row * W;
            const float amount = fade * coast.foam[k][x];
            if (s.layer[cell] == 3) f.add_cell(cell, foam, amount);
            if (s.layer[cell + W] == 3) f.add_cell(cell + W, foam, amount * 0.5f);
        }
    }
    if (phase > 0.55 && phase < 0.95) {
        const double v = (phase - 0.55) / 0.4, radius = v * 12;
        for (int k = 0; k < 30; ++k) {
            const double angle = k / 30.0 * PI;
            f.add(118 + cos(angle) * radius * 1.6, 70 - sin(angle) * radius, color(0xffffff), (1 - v) * 0.8);
        }
    }
    const double progress = fmod(t, 26) / 26;
    person(f, lerp(40, 92, progress), roundjs(lerp(100, 70, progress)), 0xe84a3a, 0xf2c84a, 0x2a1c18, int(t * 3) % 2);
    birds(s, t, 4, 18, 13, 0xffffff, 1.4);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace redwood {
#include "redwood-forest-light.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const Color light = color(0xfff8e0);
    const float time_offset = float(t) * 0.12f;
    f.begin();
    for (int beam = 0; beam < 4; ++beam) for (int y = 0; y < 90; ++y) {
        const double center = 40 + beam * 38 + y * 0.55;
        const float ny = y * 0.125f;
        for (int dx = -4; dx <= 4; ++dx) {
            const double x = center + dx;
            const int col = roundjs(x);
            if (col < 0 || col >= W) continue;
            const float nx = float(x) * 0.1f - time_offset;
            const float n = (2 * noise_fast(nx, ny, beam + 3) + noise_fast(nx * 2, ny * 2, beam + 20)) * (1.0f / 3.0f);
            const float alpha = (1 - abs(dx) * 0.2f) * std::max(0.0f, std::min(1.0f, n * 1.5f - 0.15f)) * 0.75f;
            if (alpha > 0.02f) f.add_cell(col + y * W, light, alpha);
        }
    }
    mist(s, t, 60, 92, 0.4f, 0.06f, 24, 0.45f, 3, 0xf4f4e4);
    for (int k = 0; k < 20; ++k)
        f.add(fmod(k * 37 + t * 2, W), fmod(k * 23 + sin(t * 0.5 + k) * 4, 80), light, 0.6);
    const int y = roundjs(lerp(H - 4, 88, fmod(t, 30) / 30));
    const double x = 96 + sin(y / 6.0) * 10 - (y - 84) * 1.4;
    person(f, x, y, 0xe86a4a, 0xe8c8a0, 0x2a2420, int(t * 3) % 2);
    f.rect(x - 1, y - 2, x, y - 1, color(0x3a6aa8));
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

void ellipse(Painting &f, double cx, double cy, double rx, double ry, Color c)
{
    for (int y = std::max(0, int(floor(cy - ry - 1))); y < std::min(H, int(ceil(cy + ry + 1))); ++y) {
        const double dy = (y + 0.5 - cy) / ry;
        for (int x = std::max(0, int(floor(cx - rx - 1))); x < std::min(W, int(ceil(cx + rx + 1))); ++x) {
            const double dx = (x + 0.5 - cx) / rx;
            if (dx * dx + dy * dy <= 1) f.put(x, y, c);
        }
    }
}

namespace slot_canyon {
#include "slot-canyon-light.inc"
struct Canyon {
    State scene;
    double grain_y[40], grain_x[40];
};
void reset(void *p)
{
    Canyon &s = *static_cast<Canyon *>(p);
    reset_asset(s.scene.painting);
    for (int i = 0; i < 40; ++i) {
        const double random = sin(i * 12.9898) * 43758.5453;
        s.grain_y[i] = (random - floor(random)) * 90;
        s.grain_x[i] = sin(i * 7.7) * 2;
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    Canyon &s = *static_cast<Canyon *>(p);
    Painting &f = s.scene.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const double beam = lerp(80, 112, 0.5 - 0.5 * cos(fmod(t, 40) / 40 * PI * 2));
    const Color light = color(0xfff4d8), dust = color(0xffe8c0), sand = color(0xffffff);
    f.begin();
    for (int y = 10; y < 100; ++y) {
        const double center = beam + (y - 10) * 0.12, width = 2.2 + (y - 10) * 0.04;
        const float inv_width = float(1 / (width + 1));
        for (int x = int(floor(center - width)); x <= center + width; ++x)
            f.add_cell(x + y * W, light, (1.0f - fabsf(x - float(center)) * inv_width) * 0.6f);
    }
    ellipse(f, beam + 11, 98, 7, 1.6, dust);
    for (int i = 0; i < 40; ++i) {
        const double y = fmod(s.grain_y[i] + t * (10 + (i % 5) * 3), 90) + 10;
        f.add(beam + (y - 10) * 0.12 + s.grain_x[i], y, sand, 0.8);
    }
    for (int i = 0; i < 24; ++i)
        f.add(fmod(i * 37 + t * 2, W), 20 + ((i * 53) % 70) + sin(t * 0.5 + i) * 2, dust, 0.35);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace glacier_lagoon {
#include "glacier-lagoon-ice.inc"
struct Berg { int x, y, width, height; double speed; char kind; };
constexpr Berg bergs[] = {{10,70,22,12,0.5,'w'}, {64,66,14,8,0.35,'b'}, {110,74,28,14,0.42,'s'},
                          {160,64,12,7,0.3,'w'}, {36,88,18,10,0.55,'b'}, {140,92,24,11,0.48,'w'}};
struct Lagoon {
    State scene;
    double widths[6][14];
};
void reset(void *p)
{
    Lagoon &s = *static_cast<Lagoon *>(p);
    setup(s.scene, base_rgb_asset, sizeof base_rgb_asset);
    for (int i = 0; i < 6; ++i) for (int y = 0; y < bergs[i].height; ++y) {
        const Berg &b = bergs[i];
        s.widths[i][y] = b.width * (0.6 + 0.4 * sin(double(y) / b.height * PI)) + sin(y * 1.7 + b.x) * 2;
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    Lagoon &s = *static_cast<Lagoon *>(p);
    Painting &f = s.scene.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const Color white = color(0xffffff);
    f.begin();
    for (int i = 0; i < 6; ++i) {
        const Berg &b = bergs[i];
        const double x = fmod(b.x + t * b.speed, W + b.width + 20) - b.width - 10;
        const Color lit = b.kind == 'b' ? color(0x8ad0f0) : white;
        const Color shade = color(b.kind == 'b' ? 0x4a9ad0 : 0xc8d8e8);
        for (int row = 0; row < b.height; ++row) {
            const double width = s.widths[i][row], first = x + (b.width - width) / 2;
            const bool stripe = b.kind == 's' && int(row / 2.5) % 2 == 0;
            for (int col = 0; col < width; ++col) {
                Color ice = mix(lit, shade, col / width);
                if (stripe) ice = mix(ice, color(0x2a2a2e), 0.55);
                f.put(first + col, b.y - b.height + row, ice);
                f.add(first + col, b.y + (b.height - row) * 0.7, ice, 0.35, s.scene.layer, 4, true);
            }
        }
    }
    const double phase = fmod(t, 12) / 12;
    if (phase < 0.5) {
        const double x = 90 + phase * 20;
        const Color seal = color(0x5a5a62);
        ellipse(f, x, 100, 4, 1.6, seal);
        ellipse(f, x + 3, 99, 1.6, 1.4, seal);
        for (int k = 0; k < 10; ++k) f.add(x + cos(k) * 7, 100 + sin(k) * 1.5, white, 0.3, s.scene.layer, 4, true);
    }
    for (int i = 0; i < 4; ++i) {
        const double x = fmod(t * 14 + i * 50, W + 20) - 10, y = 40 + i * 3 + sin(t * 3 + i) * 3;
        const double wing = y - (sin(t * 10 + i) > 0);
        f.put(x, y, white);
        f.put(x - 1, wing, white);
        f.put(x + 1, wing, white);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace calving {
#include "glacier-calving-front.inc"
constexpr int center = 112, waterline = 78;
struct State {
    Painting painting;
    uint8_t layer[N];
    double splash_cos[40], splash_sin[40];
};

void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    s.painting.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    for (int k = 0; k < 40; ++k) {
        const double angle = (k / 40.0) * PI;
        s.splash_cos[k] = cos(angle);
        s.splash_sin[k] = sin(angle);
    }
}

void berg(Painting &f, double x, int y, int width)
{
    // Intersect the two sloping sides with the center of each covered row.
    const Color snow = color(0xf4f8fc), ice = color(0x8ac8e8);
    for (int row = y - 5; row < y; ++row) {
        const double py = row + 0.5;
        const double left = x + 2 * (y - py) / 5;
        const double right = py >= y - 4 ? x + width - 2 * (y - py) / 4 :
            x + 2 + (width - 4) * (py - (y - 5));
        for (int col = int(ceil(left - 0.5)); col + 0.5 < right; ++col)
            f.put(col, row, row > y - 2 ? ice : snow);
    }
}

bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    struct Iceberg { int x, y, width; double speed; };
    static constexpr Iceberg icebergs[] = {{20, 86, 9, 0.6}, {70, 96, 6, 0.4},
                                           {150, 90, 12, 0.5}, {120, 104, 5, 0.7}};
    for (const Iceberg &iceberg : icebergs)
        berg(f, fmod(iceberg.x + t * iceberg.speed, W + 20) - 10, iceberg.y, iceberg.width);

    const double phase = fmod(t, 16);
    const Color white = color(0xffffff);
    if (phase > 4 && phase < 9) {
        const double fall = clamp((phase - 4) / 2.2), drop = fall * fall * 34, lean = fall * 4;
        for (int y = 50; y < 70; ++y) for (int x = center; x < center + 12; ++x) {
            f.put(x + lean * (70 - y) / 20, std::min(double(waterline - 1), y + drop),
                  color((x + y) % 5 ? 0xf4f8fc : 0x8ac8e8));
        }
        if (fall > 0.05) {
            for (int y = 50; y < 70; ++y) for (int x = center; x < center + 12; ++x)
                f.add(x, y, color(0x2a6a9a), 0.5, s.layer, 3, true);
        }
    }
    if (phase > 6 && phase < 11) {
        const double progress = (phase - 6) / 5, r = progress * 26, fade = 1 - progress;
        for (int k = 0; k < 40; ++k)
            f.add(center + 6 + s.splash_cos[k] * r, waterline - s.splash_sin[k] * r * 0.7 * fade, white, fade * 0.9);
        for (int x = 0; x < W; ++x) {
            if (fabs(abs(x - center - 6) - progress * 60) < 2)
                f.add(x, waterline + 2 + progress * 6, white, fade * 0.7, s.layer, 4, true);
        }
    }
    const double boat = 40 + sin(t * 0.1) * 6;
    f.rect(boat, 100, boat + 20, 104, color(0xe84a3a));
    f.rect(boat + 4, 96, boat + 15, 100, white);
    for (int k = 0; k < 4; ++k) f.put(boat + 6 + k * 2, 98, color(0x1e2a3a));
    const double crossing = fmod(t, 16) / 16;
    const double flock_x = lerp(W + 12, -30, crossing), flock_y = 20 + sin(crossing * 6) * 4;
    for (int i = 0; i < 4; ++i) {
        const int x = roundjs(flock_x + i * 5), y = roundjs(flock_y + i + sin(t * 2 + i * 0.7));
        const int wing = y - (sin(t * 9 + i * 0.7) > 0);
        const Color ink = color(0x1e2a3a);
        f.add(x, y, ink, 1, s.layer, 1, true);
        f.add(x - 1, wing, ink, 1, s.layer, 1, true);
        f.add(x + 1, wing, ink, 1, s.layer, 1, true);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace baobab {
#include "baobab-avenue-dusk.inc"
void reset(void *p) { setup(*static_cast<State *>(p), base_rgb_asset, sizeof base_rgb_asset); }
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0, phase = fmod(t, 20) / 20;
    const double scale = lerp(0.3, 1.4, phase), x = lerp(98, 112, phase), y = lerp(82, 100, phase);
    const Color dark = color(0x140e10);
    f.begin();
    for (int k = 1; k < 10; ++k) f.add(x + sin(k) * 3 * scale, y - k * 1.2 * scale, color(0xf4e0c0), (1 - k / 10.0) * 0.4 * scale);
    f.rect(x - 3 * scale, y - 6 * scale, x + 4 * scale, y - 2 * scale, color(0xe8c8a0));
    f.rect(x - 3 * scale, y - 2 * scale, x - 2 * scale, y, dark);
    f.rect(x + 3 * scale, y - 2 * scale, x + 4 * scale, y, dark);
    f.rect(x - 4 * scale, y - 13 * scale, x + 5 * scale, y - 6 * scale, color(0x5a3a2a));
    ellipse(f, x + 0.5, y - 5 * scale, 3 * scale, 3 * scale, dark);
    const double walker = fmod(0.2 * (W + 60) + t * 3, W + 60) - 30;
    f.rect(walker, 96, walker + 2, 102, color(0xe84a3a));
    f.put(walker, 95, dark);
    f.rect(walker - 1, 93, walker + 3, 94, color(0xf2c84a));
    for (int i = 0; i < 6; ++i) {
        const double travel = fmod(t * 0.15 + i / 6.0, 1);
        const double bx = 176 + travel * 40 - i * 30 * travel, by = 22 - travel * 18 + sin(t * 6 + i) * 2;
        const double wing = by - (sin(t * 14 + i) > 0);
        f.put(bx, by, dark);
        f.put(bx - 1, wing, dark);
        f.put(bx + 1, wing, dark);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace bamboo {
#include "bamboo-grove-path.inc"
struct Grove {
    State scene;
    double leaf_x[30], leaf_y[30], leaf_speed[30];
    double wheel_x[12], wheel_y[12];
};
void reset(void *p)
{
    Grove &s = *static_cast<Grove *>(p);
    setup(s.scene, base_rgb_asset, sizeof base_rgb_asset);
    for (int i = 0; i < 30; ++i) {
        const double a = sin(i * 12.9898 + 5) * 43758.5453;
        const double b = sin(i * 78.233 + 5) * 12543.123;
        s.leaf_y[i] = (a - floor(a)) * H;
        s.leaf_x[i] = (b - floor(b)) * W;
        s.leaf_speed[i] = 3 * (0.6 + (b - floor(b)) * 0.8);
    }
    for (int i = 0; i < 12; ++i) {
        const double a = i / 12.0 * PI * 2;
        s.wheel_x[i] = cos(a) * 2.5;
        s.wheel_y[i] = sin(a) * 2.5;
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    Grove &s = *static_cast<Grove *>(p);
    Painting &f = s.scene.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const float sway = float(sin(t * 0.5) * 0.6);
    const Color foliage = color(0x4a7a3a);
    f.begin();
    for (int y = 0; y < 14; ++y) for (int x = 0; x < W; ++x) {
        const float nx = x * 0.2f + sway, ny = y * (1.0f / 3.0f);
        const float n = (2 * noise_fast(nx, ny, 4) + noise_fast(nx * 2, ny * 2, 21)) * (1.0f / 3.0f);
        if (n > 0.55f - y * 0.02f && n > 0.5f)
            f.add_cell(x + y * W, foliage, std::min(1.0f, (n - 0.5f) * 3) * 0.8f);
    }
    const double phase = fmod(t, 16) / 16;
    const double scale = lerp(0.4, 2.2, phase * phase), x = 96 + 6 * scale, y = lerp(62, H - 2, phase * phase);
    const Color roof = color(0x3a3a3a), wheel = color(0x2a2420), face = color(0xe8c8a0);
    f.rect(x - 3 * scale, y - 7 * scale, x + 3 * scale, y - 3 * scale, color(0xe85a4a));
    f.rect(x - 3 * scale, y - 9 * scale, x + 3 * scale, y - 7 * scale, roof);
    for (int i = 0; i < 12; ++i) f.put(x + s.wheel_x[i] * scale, y - 2.5 * scale + s.wheel_y[i] * scale, wheel);
    f.line(x - 3 * scale, y - 4 * scale, x - 9 * scale, y - 4 * scale, wheel);
    f.rect(x - 10 * scale, y - 7 * scale, x - 9 * scale, y - 2 * scale, roof);
    f.rect(x - 10 * scale, y - 9 * scale, x - 8.6 * scale, y - 7 * scale, face);
    const double foot = (int(t * 6) % 2) ? 1.5 : -1.5;
    f.line(x - 10 * scale, y - 2 * scale, x - (10 + foot) * scale, y, wheel);
    constexpr uint32_t jackets[] = {0xf2c84a, 0xffffff, 0x3a3a3a};
    for (int i = 0; i < 3; ++i) {
        const double q = fmod(t / 34 + i / 3.0, 1), size = lerp(1, 0.4, q);
        person(f, 96 - 10 * size - i * 4 * size, roundjs(lerp(H - 2, 64, q)), jackets[i], 0xe8c8a0, 0x2a1c18, int(t * 3 + i) % 2);
    }
    for (int i = 0; i < 30; ++i) {
        const double lx = fmod(fmod(s.leaf_x[i] + sin(t * 0.8 + i) * 3, W) + W, W);
        const double ly = fmod(s.leaf_y[i] + t * s.leaf_speed[i], H + 4) - 2;
        f.add(lx, ly, color(0xc8d8a0), 0.9);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

void puffs(State &s, double t, double u, double v, double size, double speed, Color shade,
           Color highlight = color(0xffffff))
{
    const double span = W + size * 8;
    const double cx = fmod(fmod(u * W + t * speed, span) + span, span) - size * 4;
    const double cy = v * H;
    for (int k = 0; k < 5; ++k) {
        const double bx = cx + (k - 2) * size * 0.9;
        const double by = cy - ((k == 1 || k == 2) ? size * 0.45 : 0);
        const double radius = size * ((k == 0 || k == 4) ? 0.7 : 1);
        const int first = std::max(0, int(floor(bx - radius * 1.4)));
        const int last = std::min(W - 1, int(floor(bx + radius * 1.4)));
        if (first > last) continue;
        const float inv_x = float(1 / (radius * 1.4));
        const float inv_y = float(1 / radius);
        for (int y = std::max(0, int(floor(by - radius))); y < H && y <= by + radius * 0.6; ++y) {
            const float dy = (y - float(by)) * inv_y;
            const Color ink = y > by + radius * 0.15 ? shade : highlight;
            for (int x = first; x <= last; ++x) {
                const int cell = x + y * W;
                if (s.layer[cell] != 1) continue;
                const float dx = (x - float(bx)) * inv_x;
                const float distance = dx * dx + dy * dy;
                if (distance < 1) s.painting.add_cell(cell, ink, std::min(1.0f, (1 - sqrtf(distance)) * 3) * 0.95f);
            }
        }
    }
}

namespace travertine {
#include "white-travertine-pools.inc"
constexpr double terraces[] = {38, 42, 47.5, 54.5, 63, 73, 84.5, 97.5, 112};
constexpr int trickles[][2] = {{82, 2}, {104, 3}, {126, 2}, {150, 3}, {172, 2}};
constexpr uint32_t canopy[] = {0xf08a5a, 0xf2c84a, 0xe86a7a};
struct Wader { int x, terrace, phase; uint32_t coat; };
constexpr Wader waders[] = {{96, 5, 0, 0xf08a5a}, {120, 6, 2, 0x3a6aa8},
                            {160, 4, 4, 0xe86a7a}, {140, 7, 1, 0xf2c84a}};

void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    reset_asset(s.painting, s.layer);

    prepare_fall_phases(s);
}

bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    for (const auto &trickle : trickles) {
        for (unsigned row = 2; row + 1 < sizeof terraces / sizeof *terraces; row += 2) {
            const int x = trickle[0] + int(row) * 3;
            const int y0 = int(floor(terraces[row] + 1));
            const int y1 = int(ceil(terraces[row + 1] - 2));
            falls(s, t + row, x, x + trickle[1], y0, y1, 10, 3, color(0xc8e8f8));
        }
    }
    for (const Wader &wader : waders) {
        const int x = wader.x + roundjs(sin(t * 0.15 + wader.phase) * 8);
        const double y = terraces[wader.terrace] - 1;
        person(f, x, roundjs(y), wader.coat, 0xe8c8a0, 0xbce4f4, int(t * 1.5 + wader.phase) % 2);
    }
    const Color dark = color(0x2a2a2a);
    for (int i = 0; i < 3; ++i) {
        const double progress = fmod(t / 50 + i / 3.0, 1);
        const double x = lerp(-20, W + 20, progress);
        const double y = 8 + i * 6 + progress * 10 + sin(t * 0.8 + i);
        for (int k = -4; k <= 4; ++k) {
            const int arch = (k * k + 4) / 8;
            f.put(x + k, y - 3 + arch, color(canopy[i]));
            f.put(x + k, y - 2 + arch, color(canopy[i]));
        }
        f.line(x - 4, y - 1, x, y + 4, dark);
        f.line(x + 4, y - 1, x, y + 4, dark);
        f.rect(x - 1, y + 4, x + 1, y + 6, dark);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace salt_flat {
#include "salt-flat-mirror.inc"
constexpr int horizon = H / 2;
struct SaltState {
    State scene;
    uint32_t crust[N / 32];
    double reflection_alpha[horizon];
};

Color reflect(const SaltState &s, int at, int row, const float *rgb)
{
    const Color source = {rgb[0], rgb[1], rgb[2]};
    if (s.crust[at / 32] & (UINT32_C(1) << (at % 32))) return mix(source, color(0xffffff), 0.35);
    return mix(source, color(0x6a5a8a), s.reflection_alpha[row - horizon]);
}

void reset(void *p)
{
    SaltState &s = *static_cast<SaltState *>(p);
    Painting &f = s.scene.painting;
    f.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
    f.reset_layer(base_layer_deflate, sizeof base_layer_deflate, s.scene.layer);
    if (!f.valid_background) return;
    memset(s.crust, 0, sizeof s.crust);
    for (int y = horizon; y < H; ++y) {
        s.reflection_alpha[y - horizon] = clamp(double(y - horizon) / 260);
        for (int x = 0; x < W; ++x) {
            const int at = y * W + x;
            if (y > 88 && (fabs(sin(x * 0.3 + y * 0.52)) < 0.08 ||
                           fabs(sin(x * 0.3 - y * 0.52)) < 0.08)) {
                s.crust[at / 32] |= UINT32_C(1) << (at % 32);
            }
            const Color reflected = reflect(s, at, y, f.background + ((H - 1 - y) * W + x) * 3);
            f.background[3 * at] = float(reflected.r);
            f.background[3 * at + 1] = float(reflected.g);
            f.background[3 * at + 2] = float(reflected.b);
        }
    }
}

bool render(void *p, uint32_t us, uint8_t *grid)
{
    SaltState &s = *static_cast<SaltState *>(p);
    Painting &f = s.scene.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    const Color shade = color(0xc8a0b8), dark = color(0x1e1820);
    puffs(s.scene, t, 0.15, 0.22, 8, 1, shade, color(0xffe0c8));
    puffs(s.scene, t, 0.55, 0.14, 10, 0.7, shade, color(0xffe8d8));
    puffs(s.scene, t, 0.85, 0.3, 6, 1.3, shade, color(0xffe0c8));
    const double jeep = fmod(t * 7, W + 30) - 15;
    f.rect(jeep, horizon - 4, jeep + 8, horizon - 1, color(0xe84a3a));
    f.rect(jeep + 1, horizon - 6, jeep + 6, horizon - 4, dark);
    for (int person = 0; person < 2; ++person) {
        const double x = (person ? 150 : 40) + sin(t * 0.1 + person * 1.3) * 10;
        f.rect(x, horizon - 6, x + 1, horizon - 1, dark);
        f.put(x, horizon - 7, color(0xe8c8a8));
    }
    // The reflected base is prepared at reset. Reflect only this frame's
    // strokes, then let Painting restore the static cells vacated last frame.
    for (int word = 0; word < horizon * W / 32; ++word) {
        uint32_t mask = f.touched[word];
        while (mask) {
            const int index = word * 32 + __builtin_ctz(mask);
            const int x = index % W, y = H - 1 - index / W;
            const int at = y * W + x;
            f.put(x, y, reflect(s, at, y, f.rgb + index * 3));
            mask &= mask - 1U;
        }
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace desert_road {
#include "desert-buttes-road.inc"
void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    s.painting.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
    s.painting.reset_layer(base_layer_deflate, sizeof base_layer_deflate, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p);
    Painting &f = s.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const Color shade = color(0xe8f0f8), shadow = color(0x7a3a2a);
    f.begin();
    puffs(s, t, 0.1, 0.18, 7, 1.2, shade);
    puffs(s, t, 0.5, 0.12, 6, 0.9, shade);
    puffs(s, t, 0.85, 0.26, 5, 1.5, shade);
    const float shift = float(t) * 0.04f;
    for (int y = 66; y < H; ++y) {
        const float ny = y * (1.0f / 6.0f);
        for (int x = 0; x < W; ++x) {
            const int cell = x + y * W;
            if (s.layer[cell] != 3) continue;
            const float nx = x * (1.0f / 24.0f) - shift;
            const float cloud = (2 * noise_fast(nx, ny, 3) + noise_fast(nx * 2, ny * 2, 20)) * (1.0f / 3.0f);
            if (cloud > 0.6f) f.add_cell(cell, shadow, (cloud - 0.6f) * 1.2f);
        }
    }
    const double progress = fmod(t, 14) / 14;
    if (progress < 0.9) {
        const double scale = 1 / (1 + progress * 12), x = 96 + 6 * scale, y = 66 + 40 * scale;
        for (int k = 1; k < 10; ++k)
            f.add(x + sin(k) * 2 * scale, y + k * 1.4 * scale, color(0xf4c8a0), (1 - k / 10.0) * 0.5);
        f.rect(x - 5 * scale, y - 4 * scale, x + 5 * scale, y, color(0xd83a3a));
        f.rect(x - 3 * scale, y - 6 * scale, x + 3 * scale, y - 4 * scale, color(0x1e1a1e));
    }
    const double x = 60 + cos(t * 0.4) * 18, y = 20 + sin(t * 0.4) * 4;
    for (int k = -3; k <= 3; ++k) f.add(x + k, y - (abs(k) > 1), color(0x1e1a1e), 1, s.layer, 1, true);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace sea_cliff {
#include "sea-cliff-puffins.inc"
struct PuffinCoast {
    State scene;
    float swell[3][W], ripples[3][W];
    float foam[2][3][W];
};
void reset(void *p)
{
    PuffinCoast &s = *static_cast<PuffinCoast *>(p);
    setup(s.scene, base_rgb_asset, sizeof base_rgb_asset);
    for (int wave = 0; wave < 3; ++wave) for (int x = 0; x < W; ++x) {
        s.swell[wave][x] = float(sin(x * 0.07 + wave * 2.1) * 2);
        s.ripples[wave][x] = float(sin(x * 0.19 + wave) * 0.8);
        for (int cycle = 0; cycle < 2; ++cycle)
            s.foam[cycle][wave][x] = float(0.6 + 0.4 * fbm(x / 6.0, wave * 3 + cycle, 2, 9));
    }
}
void puffin(Painting &f, double x, double y, double size, int facing)
{
    const Color dark = color(0x141418), white = color(0xffffff), orange = color(0xff7a2a);
    ellipse(f, x, y - 5 * size, 3 * size, 4.5 * size, dark);
    ellipse(f, x + facing * 0.8 * size, y - 4 * size, 1.8 * size, 3.4 * size, white);
    ellipse(f, x + facing * 0.6 * size, y - 9 * size, 2.4 * size, 2.2 * size, white);
    f.rect(x - size, y - 11.2 * size, x + 1.2 * size, y - 10.4 * size, dark);
    f.put(x + facing * 1.2 * size, y - 9.2 * size, dark);
    const double px[] = {x + facing * 2 * size, x + facing * 5 * size, x + facing * 2 * size};
    const double py[] = {y - 10 * size, y - 9 * size, y - 7.6 * size};
    for (int row = int(floor(py[0])); row <= py[2]; ++row) {
        for (int col = int(floor(std::min(px[0], px[1]))); col <= std::max(px[0], px[1]); ++col) {
            bool inside = false;
            for (int i = 0, j = 2; i < 3; j = i++) {
                const double yy = row + 0.5;
                if ((py[i] > yy) != (py[j] > yy) && col + 0.5 < (px[j] - px[i]) * (yy - py[i]) / (py[j] - py[i]) + px[i])
                    inside = !inside;
            }
            if (inside) f.put(col, row, orange);
        }
    }
    f.rect(x - 1.5 * size, y, x - 0.5 * size, y + 0.8 * size, orange);
    f.rect(x + 0.5 * size, y, x + 1.5 * size, y + 0.8 * size, orange);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    PuffinCoast &s = *static_cast<PuffinCoast *>(p);
    Painting &f = s.scene.painting;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const Color shade = color(0xe8eef4), foam = color(0xf4f8f8), dark = color(0x141418);
    f.begin();
    puffs(s.scene, t, 0.2, 0.18, 6, 1, shade);
    puffs(s.scene, t, 0.7, 0.12, 5, 0.8, shade);
    const int cycle = std::min(1, int(t / 4.5));
    for (int wave = 0; wave < 3; ++wave) {
        const double progress = fmod(fmod(t / 4.5 + wave / 3.0, 1) + 1, 1);
        const float y = float(lerp(56, 66, pow(progress, 0.8)));
        const float fade = float(progress < 0.85 ? 0.85 : (1 - progress) * 5.6);
        for (int x = 0; x < W; ++x) {
            const int row = int(y + s.swell[wave][x] * float(1 - progress) + s.ripples[wave][x] + 0.5f);
            const int cell = x + row * W;
            const float amount = fade * s.foam[cycle][wave][x];
            if (s.scene.layer[cell] == 2) f.add_cell(cell, foam, amount);
            if (s.scene.layer[cell + W] == 2) f.add_cell(cell + W, foam, amount * 0.5f);
        }
    }
    constexpr double standing[][4] = {{34, 98, 2.4, 0}, {62, 92, 1.8, 1.7}, {92, 102, 2.8, 3.1}, {128, 90, 1.6, 4.4}};
    for (const auto &bird : standing) {
        const int direction = sin(t * 0.6 + bird[3]) > 0 ? 1 : -1;
        puffin(f, bird[0] + roundjs(sin(t * 0.2 + bird[3]) * 3), bird[1], bird[2], direction);
    }
    for (int i = 0; i < 4; ++i) {
        const double progress = fmod(t / 6 + i / 4.0, 1);
        const double x = lerp(W + 10, 20, progress), y = 50 - sin(progress * PI) * 14 + i * 4;
        const int wing = sin(t * 24 + i) > 0 ? -2 : 3;
        f.rect(x, y, x + 3, y + 2, dark);
        f.put(x - 1, y + 1, color(0xff7a2a));
        f.put(x + 1, y + wing, dark);
        f.put(x + 2, y + wing, dark);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}
}

extern "C" const iscreen_scene_program_t iscreen_scene_black_sand_falls = {
    "black-sand-falls", sizeof(State), black_sand::reset, black_sand::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_granite_valley_falls = {
    "granite-valley-falls", sizeof(State), granite::reset, granite::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_thundering_falls_rainbow = {
    "thundering-falls-rainbow", sizeof(rainbow::RainbowState), rainbow::reset, rainbow::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_giraffes_below_peak = {
    "giraffes-below-peak", sizeof(State), giraffes::reset, giraffes::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_stone_pillar_forest = {
    "stone-pillar-forest", sizeof(State), stone_pillars::reset, stone_pillars::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_grand_canyon_rim = {
    "grand-canyon-rim", sizeof(State), grand_canyon::reset, grand_canyon::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_red_rock_outback_dusk = {
    "red-rock-outback-dusk", sizeof(State), outback::reset, outback::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_fjord_ferry_passage = {
    "fjord-ferry-passage", sizeof(State), fjord::reset, fjord::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_turquoise_lake_canoe = {
    "turquoise-lake-canoe", sizeof(State), canoe::reset, canoe::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_basalt_column_coast = {
    "basalt-column-coast", sizeof(basalt::Coast), basalt::reset, basalt::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_redwood_forest_light = {
    "redwood-forest-light", sizeof(State), redwood::reset, redwood::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_slot_canyon_light = {
    "slot-canyon-light", sizeof(slot_canyon::Canyon), slot_canyon::reset, slot_canyon::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_glacier_calving_front = {
    "glacier-calving-front", sizeof(calving::State), calving::reset, calving::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_glacier_lagoon_ice = {
    "glacier-lagoon-ice", sizeof(glacier_lagoon::Lagoon), glacier_lagoon::reset, glacier_lagoon::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_baobab_avenue_dusk = {
    "baobab-avenue-dusk", sizeof(State), baobab::reset, baobab::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_bamboo_grove_path = {
    "bamboo-grove-path", sizeof(bamboo::Grove), bamboo::reset, bamboo::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_white_travertine_pools = {
    "white-travertine-pools", sizeof(State), travertine::reset, travertine::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_salt_flat_mirror = {
    "salt-flat-mirror", sizeof(salt_flat::SaltState), salt_flat::reset, salt_flat::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_desert_buttes_road = {
    "desert-buttes-road", sizeof(State), desert_road::reset, desert_road::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_sea_cliff_puffins = {
    "sea-cliff-puffins", sizeof(sea_cliff::PuffinCoast), sea_cliff::reset, sea_cliff::render
};
