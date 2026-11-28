/* Native ports of Studio tulip-fields-windmill, desert-oasis-palms and
 * rainforest-river-canoe. Only immutable balanced RGB and masks are baked;
 * all source motion, layer ordering, colours and real-time periods remain live.
 * Caller-owned bounded state, C++11, no allocation.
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

void ellipse(Painting &f, double cx, double cy, double rx, double ry, Color c)
{
    for (int y = int(fmax(0, floor(cy - ry - 1))); y < fmin(H, ceil(cy + ry + 1)); ++y)
        for (int x = int(fmax(0, floor(cx - rx - 1))); x < fmin(W, ceil(cx + rx + 1)); ++x) {
            const double dx = (x + .5 - cx) / rx, dy = (y + .5 - cy) / ry;
            if (dx * dx + dy * dy <= 1) f.put(x, y, c);
        }
}
void puff(State &s, double t, double u, double v, double size, double speed)
{
    const double span = W + size * 8;
    const double cx = fmod(fmod(u * W + t * speed, span) + span, span) - size * 4, cy = v * H;
    for (int k = 0; k < 5; ++k) {
        const double bx = cx + (k - 2) * size * .9, by = cy - (k == 1 || k == 2 ? size * .45 : 0);
        const double r = size * (k == 0 || k == 4 ? .7 : 1);
        for (int y = int(floor(by - r)); y <= by + r * .6; ++y)
            for (int x = int(floor(bx - r * 1.4)); x <= bx + r * 1.4; ++x) {
                const double d = hypot((x - bx) / 1.4, y - by) / r;
                if (d < 1) s.f.add(x, y, color(y > by + r * .15 ? 0xdce6f0 : 0xffffff),
                                     clamp((1 - d) * 3) * .95, s.layer, 1, true);
            }
    }
}
void birds(State &s, double t)
{
    const double bt = fmod(fmod(t / 16, 1) + 1, 1);
    const double fx = lerp(W + 12, -30, bt), fy = 12 + sin(bt * 6) * 4;
    for (int i = 0; i < 5; ++i) {
        const int x = roundjs(fx + (i % 4) * 5 + (i > 3 ? 2 : 0));
        const int y = roundjs(fy + (i / 2 * 2 + i % 2) + sin(t * 2 + i * .7));
        const int wing = y - (sin(t * 9 + i * .7) > 0);
        s.f.add(x, y, color(0x2a2420), 1, s.layer, 1, true);
        s.f.add(x - 1, wing, color(0x2a2420), 1, s.layer, 1, true);
        s.f.add(x + 1, wing, color(0x2a2420), 1, s.layer, 1, true);
    }
}
void palm(Painting &f, double x, double y, int h, double lean, double sway)
{
    const Color c = color(0x3a5a2a);
    double px = x, py = y;
    for (int i = 0; i <= h; ++i) {
        const double u = double(i) / h;
        px = x + lean * h * u * u + sway * u * u * 2; py = y - i;
        f.put(px, py, c); f.put(px + 1, py, c);
    }
    for (int k = 0; k < 7; ++k) {
        const double a = -PI * .95 + (k / 6.0) * PI * .9 + sway * .05;
        const double length = h * .42 * (.8 + ((k * 37) % 5) / 12.0);
        for (int j = 0; j <= length; ++j) {
            const double u = j / length;
            const double fx = px + cos(a) * j * 1.2, fy = py + sin(a) * j * .7 + u * u * length * .55;
            f.put(fx, fy, c); if (u < .7) f.put(fx, fy + 1, c);
        }
    }
}

namespace tulip {
#include "tulip-fields-windmill.inc"
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p); Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    puff(s, t, .15, .12, 6, .8); puff(s, t, .55, .08, 5, .6); puff(s, t, .85, .22, 4, .7);
    const double a0 = (t / 8) * PI * 2;
    for (int k = 0; k < 4; ++k) {
        const double a = a0 + (k * PI) / 2, ca = cos(a), sa = sin(a), px = -sa, py = ca;
        for (int r = 2; r < 24; ++r) {
            f.put(128 + ca * r, 24 + sa * r, color(0x2a2420));
            if (r > 5) for (int w = 1; w < 5; ++w)
                f.put(128 + ca * r + px * w, 24 + sa * r + py * w, color((r + w) % 3 == 0 ? 0x2a2420 : 0xf4ead8));
        }
    }
    f.rect(127, 23, 130, 26, color(0x2a2420));
    const double q = fmod(t, 20) / 20, y = lerp(H - 2, 58, q), scale = lerp(1.6, .5, q);
    const double x = 116 - (y - 54) * .9;
    const int sp = int(floor(t * 6)) % 2;
    f.rect(x - scale, y - 6 * scale, x + scale, y - 3 * scale, color(0xe86a4a));
    f.rect(x - .5 * scale, y - 7.5 * scale, x + scale, y - 6 * scale, color(0xe8c8a0));
    for (int i = 0; i < 2; ++i) {
        const double dx = (i ? 2.5 : -2.5) * scale;
        f.put(x + dx - 1, y - 1, color(0x2a2420)); f.put(x + dx + 1, y - 1, color(0x2a2420));
        f.put(x + dx, y - 2 + sp, color(0x2a2420)); f.put(x + dx, y, color(0x2a2420));
    }
    f.line(x - 2.5 * scale, y - 1, x + 2.5 * scale, y - 1, color(0x2a2420));
    birds(s, t);
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace oasis {
#include "desert-oasis-palms.inc"
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(p); Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    for (int i = 0; i < 2; ++i) for (int k = 0; k < 24; ++k) {
        const double q = fmod(t * .6 + k / 24.0, 1);
        const double x = (i ? 40 : 150) - 4 + q * 30 + sin(double(k)) * 3;
        const double y = (i ? 66 - 26 : 56 - 18) - 1 - q * 4 + sin(k * 2.0) * 1.5;
        f.add(x, y, color(0xfff4dc), (1 - q) * .55);
    }
    static const double palms[][4] = {{56,88,22,.3},{70,84,28,-.1},{84,83,18,.2},{122,83,24,-.25},{138,86,30,.15},{148,90,20,-.3}};
    for (const auto &a : palms) palm(f, a[0], a[1], int(a[2]), a[3], sin(t * .9 + a[0]) * 1.4);
    for (int x = 50; x < 150; ++x) for (int y = 84; y < 100; ++y) if (s.layer[y * W + x] == 3) {
        const int src = (164 - y) * W + x;
        const float *rgb = f.touched[src / 32] & (UINT32_C(1) << (src % 32)) ? f.rgb : f.background;
        if (rgb[src * 3 + 1] < 110) f.add(x, y, color(0x3a5a2a), .4, s.layer, 3, true);
    }
    for (int k = 0; k < 16; ++k) {
        const double r = fmod(t * 3, 10) + 1, a = (k / 16.0) * PI * 2;
        f.add(108 + cos(a) * r * 2, 86 + sin(a) * r * .4, color(0xffffff), .45 * (1 - r / 11), s.layer, 3, true);
    }
    const double q = fmin(1, fmod(t, 36) / 28);
    for (int i = 0; i < 3; ++i) {
        const double u = clamp(q - i * .08);
        const int step = u < 1 ? int(floor(t * 3 + i)) : 0;
        const int x = roundjs(lerp(186, 112, u) + i * 10), y = roundjs(lerp(56, 84, u) + i);
        if (i == 0) {
            f.rect(x, y - 6, x + 1, y - 1, color(0xfff4dc)); f.rect(x, y - 8, x + 1, y - 6, color(0x3a6aa8));
            f.put(x + step % 2, y, color(0x2a2420)); continue;
        }
        ellipse(f, x, y - 6, 4, 2, color(0x5a3a28)); ellipse(f, x, y - 8, 2, 1.4, color(0x5a3a28));
        f.line(x - 3, y - 6, x - 6, y - 10, color(0x5a3a28)); f.rect(x - 8, y - 11, x - 5, y - 10, color(0x5a3a28));
        static const int legs[][2] = {{-3,0},{-1,1},{2,1},{3,0}};
        for (const auto &leg : legs) f.line(x + leg[0], y - 5, x + leg[0] + ((step + leg[1]) % 2 ? 1 : -1), y, color(0x5a3a28));
    }
    const double ha = t * .4, hx = 60 + cos(ha) * 30, hy = 14 + sin(ha) * 5;
    f.put(hx, hy, color(0x2a2420)); f.put(hx - 1, hy, color(0x2a2420)); f.put(hx + 1, hy, color(0x2a2420));
    f.put(hx - 2, hy - 1, color(0x2a2420)); f.put(hx + 2, hy - 1, color(0x2a2420));
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}

namespace river {
#include "rainforest-river-canoe.inc"
struct RiverState : State { double vine_top; };
void reset(void *p) {
    RiverState &s = *static_cast<RiverState *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    const double d = fabs(26 - 100.0) / 100;
    s.vine_top = 66 - 6 - d * 42 - fbm(26 / 6.0, 1, 3, 3) * 6 - fabs(sin(26 / 5.5)) * 4 * d + 4;
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    RiverState &s = *static_cast<RiverState *>(p); Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    const float mist_drift = float(t * .05);
    const Color mist = color(0xf4f0e8);
    for (int y = 59; y < 76; ++y) {
        const float noise_y = y * (1.0f / 4.4f) + 3.0f;
        const float edge = 1.0f - fabsf((y - 58) * (1.0f / 18.0f) - .5f) * 2.0f;
        const float row_opacity = .6f * fminf(1.0f, edge * 1.6f);
        for (int x = 0; x < W; ++x) {
            const float n = fbm3_fast(x * (1.0f / 22.0f) - mist_drift, noise_y, 3);
            const float opacity = fminf(1.0f, (n - .38f) * 2.4f) * row_opacity;
            if (opacity > .02f) f.add_cell(y * W + x, mist, opacity);
        }
    }
    const double q = fmod(t + 8, 30) / 30, scale = lerp(.5, 1.6, q);
    const double x = lerp(106, 60, q), y = lerp(70, 100, q), dip = sin(t * 4);
    for (int k = 1; k < 16; ++k) {
        f.add(x - 10 * scale - k * .6, y - k * .8 * scale * .4, color(0xf4f0e8), (1 - k / 16.0) * .5, s.layer, 3, true);
        f.add(x + 10 * scale + k * .6, y - k * .8 * scale * .4, color(0xf4f0e8), (1 - k / 16.0) * .5, s.layer, 3, true);
    }
    f.rect(x - 10 * scale, y - 1.5 * scale, x + 10 * scale, y, color(0x5a3a28));
    for (int i = 0; i < 2; ++i) {
        const double dx = i ? 4 : -4;
        f.rect(x + dx * scale - scale, y - 5 * scale, x + dx * scale + scale, y - 1.5 * scale, color(i ? 0xf2c84a : 0xe85a4a));
        f.rect(x + dx * scale - scale * .8, y - 7 * scale, x + dx * scale + scale * .8, y - 5 * scale, color(0xe8c8a0));
        f.line(x + dx * scale + scale, y - 4 * scale, x + dx * scale + 3 * scale, y + dip * 2 * scale, color(0x2a2420));
    }
    for (int i = 0; i < 2; ++i) {
        const double mx = lerp(-10, W + 10, fmod(t / 14 + i * .04, 1)), my = 16 + i * 4 + sin(t * 2 + i) * 2;
        const Color c = color(i ? 0x3a7ad8 : 0xe85a4a);
        const bool up = sin(t * 10 + i) > 0;
        f.rect(mx, my, mx + 3, my + 1, c); f.line(mx - 1, my + 1, mx - 5, my + 3, c);
        f.put(mx + 3, my - 1, color(0xf2c84a)); f.line(mx + 1, my, mx - 1, my + (up ? -4 : 3), c);
    }
    const double sw = sin(t * 1.4) * .6, vx = 26 + sin(sw) * 16, vy = s.vine_top + cos(sw) * 16;
    f.line(26, s.vine_top, vx, vy, color(0x3a5a32)); ellipse(f, vx, vy + 2, 1.6, 2, color(0x5a3a28));
    f.put(vx, vy, color(0x5a3a28)); f.line(vx, vy + 3, vx + 3, vy + 5, color(0x5a3a28));
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, false, grid);
    return true;
}
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_tulip_fields_windmill = {
    "tulip-fields-windmill", sizeof(State), tulip::reset, tulip::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_desert_oasis_palms = {
    "desert-oasis-palms", sizeof(State), oasis::reset, oasis::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_rainforest_river_canoe = {
    "rainforest-river-canoe", sizeof(river::RiverState), river::reset, river::render
};
