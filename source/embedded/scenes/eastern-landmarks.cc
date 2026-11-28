/* Native ports of Studio fuji-dawn-lake, sea-torii-sunset,
 * autumn-pagoda-maples, cherry-blossom-river and taj-mahal-sunset.
 * Immutable paintings only are baked; geometry and real-time motion stay live.
 * Caller-owned state, C++11, no allocation.
 *
 * MIT License
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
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
struct PaintedState { Painting f; uint8_t layer[N]; };
void sun(PaintedState &s, int cx, int cy, int radius, double rim, uint32_t inner, uint32_t outer)
{
    for (int y = cy - radius; y <= cy + radius; ++y)
        for (int x = cx - radius; x <= cx + radius; ++x) {
            const double d = hypot(x - cx, y - cy);
            if (d < radius) s.f.add(x, y, color(d < radius - rim ? inner : outer), 1, s.layer, 0);
        }
}

namespace fuji {
#include "fuji-dawn-lake.inc"
struct State : PaintedState {
    double reed_x[20], reed_height[20], reed_base[20];
    float mist_gain[16];
};
double shore(double x) { return 101 + 2 * sin(x / 17) + 1.5 * fbm(x / 6, 7, 3, 2) - clamp((x - 150) / 40) * 6; }
void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    for (int y = 0; y < 16; ++y)
        s.mist_gain[y] = float(.55 * sin(y / 16.0 * PI));
    for (int i = 0; i < 20; ++i) {
        s.reed_x[i] = 150 + i * 2.1 + sin(i * 7.1) * 1.5;
        s.reed_height[i] = 5 + ((i * 37) % 9) + clamp((i - 6) / 14.0) * 6;
        s.reed_base[i] = shore(s.reed_x[i]) + 1;
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    if (!p || !grid) return false;
    State &s = *static_cast<State *>(p);
    Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    const Color dark = color(0x2a2440), ink = color(0x110f22), white = color(0xfff2ea);
    f.begin(); sun(s, 150, 50, 7, 1.5, 0xfff8e0, 0xffeab0);
    const float drift = float(t * .05);
    const Color mist = color(0xf0c0c8);
    for (int y = 51; y < 66; ++y) {
        const float fy = y * (1.f / 3.5f);
        for (int x = 0; x < W; ++x) {
            const int cell = y * W + x;
            if (s.layer[cell] > 2) continue;
            const float noise = fbm3_fast(x * (1.f / 26.f) - drift, fy, 7);
            const float strength = fminf(1.f, fmaxf(0.f, (noise - .45f) * 2.4f));
            const float alpha = strength * s.mist_gain[y - 50];
            if (alpha > .03f) f.add_cell(cell, mist, alpha);
        }
    }
    const double ct = fmod(t + 8, 34) / 34, cx = lerp(W + 30, -30, ct), cy = 9 + sin(ct * 5) * 2;
    const int cranes[][2] = {{0,0},{11,4},{21,-2}};
    for (int k = 0; k < 3; ++k) {
        const int x = roundjs(cx + cranes[k][0]), y = roundjs(cy + cranes[k][1] + sin(t * .9 + k) * .8);
        const int tip = roundjs(-5 * sin(t * 3.2 + k * 1.3));
        for (int j = -2; j <= 3; ++j) f.add(x + j, y, white, 1);
        for (int j = 3; j <= 6; ++j) f.add(x - j, y - (j > 5), white, 1);
        f.add(x - 7, y - 1, color(0xffd48a), 1);
        f.add(x + 4, y + 1, dark, 1); f.add(x + 5, y + 1, dark, .8);
        for (int j = 0; j <= 4; ++j) f.add(x + j * .5, y + roundjs(tip * j / 4.0), j > 2 ? dark : white, 1);
        f.add(x - 1, y + roundjs(tip / 3.0), white, 1);
    }
    for (int i = 0; i < 30; ++i) {
        const double u = ((i * 73) % 97) / 97.0, ph = ((i * 41) % 53) / 53.0;
        const double q = fmod(ph + t * .035, 1), len = 3 + 22 * q, x0 = u * (W + 30) - 15 + sin(t * .2 + u * 9) * 4;
        const int y = roundjs(68 + 36 * pow(q, 1.5));
        const Color c = color(fabs(x0 - 150) < 14 + q * 10 ? 0xffd48a : 0x8a6c98);
        for (int x = roundjs(x0 - len / 2); x < x0 + len / 2; ++x) {
            f.add(x, y, c, .6, s.layer, 3); f.add(x, y + 1, color(0x1f2348), .45, s.layer, 3);
        }
    }
    const int bx = roundjs(lerp(-24, W + 24, fmod(t + 30, 70) / 70)), by = 86;
    for (int j = 1; j < 14; ++j) {
        f.add(bx - 12 - j * 1.6, by + 1 + j / 3, color(0x8a6c98), .7 - j * .04, s.layer, 3);
        f.add(bx - 12 - j * 1.6, by - j / 4, color(0x8a6c98), .5 - j * .03, s.layer, 3);
    }
    for (int x = -11; x <= 11; ++x) {
        f.add(bx + x, by, ink, 1);
        if (abs(x) < 10) f.add(bx + x, by + 1, ink, 1);
        if (abs(x) < 8) f.add(bx + x, by + 2, ink, 1);
        f.add(bx + x, by + 4, ink, .45, s.layer, 3);
    }
    f.add(bx - 12, by - 1, ink, 1); f.add(bx + 12, by - 1, ink, 1); f.add(bx - 13, by - 2, ink, 1);
    for (int x = -6; x <= -1; ++x) for (int y = 1; y <= 3; ++y) f.add(bx + x, by - y, ink, 1);
    for (int j = 1; j <= 7; ++j) { f.add(bx + 3, by - j, ink, 1); if (j < 5) f.add(bx + 4, by - j, ink, 1); }
    for (int x = 1; x <= 6; ++x) f.add(bx + x, by - 8, ink, 1);
    f.add(bx + 3, by - 9, ink, 1); f.add(bx + 4, by - 9, ink, 1);
    const double lean = sin(t * .8) * 2;
    for (int j = 0; j < 16; ++j) f.add(bx + 5 + lean * (j / 12.0) - j * .35, by - 4 + j, ink, .9);
    for (int j = 1; j <= 6; ++j) f.add(bx + 2, by + 3 + j, ink, .35, s.layer, 3);
    for (int i = 0; i < 20; ++i) {
        const double x = s.reed_x[i], h = s.reed_height[i], base = s.reed_base[i];
        const double sway = sin(t * 1.1 + i * .61) * 1.6 + sin(t * .37 + x * .1) * 1.2;
        for (int j = 0; j < h; ++j) { const double q = j / h; f.add(x + sway * q * q, base - j, q > .8 ? dark : ink, 1); }
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true, grid);
    return true;
}
}

namespace torii {
#include "sea-torii-sunset.inc"
struct State : PaintedState { uint8_t shore[W]; };
void add(State &s, int x, int y, Color c, float alpha, int limit) {
    if (x >= 0 && x < W && y >= 0 && y < H && alpha > 0 && s.layer[y * W + x] <= limit)
        s.f.add_cell(y * W + x, c, alpha > 1 ? 1 : alpha);
}
void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    if (!s.f.valid_background) return;
    s.f.begin(); sun(s, 96, 51, 9, 2, 0xfff6d8, 0xffe6a0);
    for (int i = 0; i < N; ++i) if (s.f.touched[i / 32] & (UINT32_C(1) << (i % 32)))
        memcpy(s.f.background + i * 3, s.f.rgb + i * 3, 3 * sizeof(float));
    for (int x = 0; x < W; ++x) {
        s.shore[x] = H;
        for (int y = 80; y < H; ++y) if (s.layer[y * W + x] == 4) { s.shore[x] = uint8_t(y); break; }
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    if (!p || !grid) return false;
    State &s = *static_cast<State *>(p); Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin();
    for (int i = 0; i < 11; ++i) {
        const double q = fmod(i / 11.0 + t * .045, 1), seed = i * 3.7, yb = 59 + 50 * pow(q, 1.7);
        const double amp = .3 + q * 2.2; const int thick = q > .55 ? 2 : 1;
        const float frequency = float(.16 - q * .1), phase = float(seed + t * .4);
        const float inverse_scale = float(1 / (4 + q * 10));
        const float crest_alpha = float(.55 + q * .35), trough_alpha = float(.45 + q * .3);
        const float inverse_glow = float(1 / (10 + q * 30));
        const float ds = sinf(frequency), dc = cosf(frequency);
        float sn = sinf(phase), cs = cosf(phase);
        const float base_y = float(yb), amplitude = float(amp);
        for (int x = 0; x < W; ++x) {
            const float yy = base_y + sn * amplitude;
            const float next = sn * dc + cs * ds;
            cs = cs * dc - sn * ds; sn = next;
            int y = int(yy + .5f);
            // Only a rounding boundary needs the original software-double sine.
            if (fabsf(yy + .5f - y) < .002f || fabsf(yy + .5f - y - 1) < .002f)
                y = roundjs(yb + sin(x * (.16 - q * .1) + seed + t * .4) * amp);
            if (noise_fast(x * inverse_scale, float(seed), 7) < .3f) continue;
            const float glow = fmaxf(0, 1.0f - abs(x - 96) * inverse_glow);
            const Color c = {255, float(200 + 30.0f * glow), float(154 + 6.0f * glow)};
            for (int k = 0; k < thick; ++k) add(s, x, y - k, c, crest_alpha, 2);
            add(s, x, y + 1, color(0x74385a), trough_alpha, 2);
            if (q > .6) add(s, x, y + 2, color(0x74385a), .4f, 2);
        }
    }
    const int posts[] = {76,116};
    for (int px : posts) for (int k = 0; k < 2; ++k) {
        const double q = fmod(t * .5 + k * .5, 1), r = 4 + q * 9;
        for (int x = roundjs(px - r); x <= px + r; ++x) f.add(x, 89 + roundjs(q * 2), color(0xffe8d0), (1 - q) * .8, s.layer, 2);
    }
    for (int x = 0; x < W; ++x) {
        const int y = s.shore[x];
        if (y == H || s.layer[(y - 1) * W + x] == 4) continue;
        const double surf = .5 + .5 * sin(t * .9 + x * .05);
        if (surf > .45) add(s, x, y - 1, color(0xf8c8b0), float(surf * .7), 2);
    }
    const double q = fmod(t + 1, 26) / 26, gx = lerp(W + 20, -50, q), gy = 22 + sin(q * 7) * 3;
    for (int i = 0; i < 6; ++i) {
        const double ph = i * 1.1, beat = sin(t * 7 + ph);
        const int x = roundjs(gx + i * 7 + (i % 2) * 3), y = roundjs(gy + (i % 3) * 3 - i + sin(t * 1.5 + ph));
        const int up = beat > .3 ? -1 : beat < -.3 ? 1 : 0;
        f.add(x, y, color(0x24101c), 1, s.layer, 0);
        f.add(x - 1, y + (up < 0 ? up : 0), color(0x24101c), 1, s.layer, 0);
        f.add(x + 1, y + (up < 0 ? up : 0), color(0x24101c), 1, s.layer, 0);
        f.add(x - 2, y + up, color(0x24101c), 1, s.layer, 0); f.add(x + 2, y + up, color(0x24101c), 1, s.layer, 0);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true, grid);
    return true;
}
}

namespace pagoda {
#include "autumn-pagoda-maples.inc"
struct BranchCell { double x, y; uint32_t rgb; };
struct State : PaintedState { BranchCell branch[1400]; unsigned count; };
void reset(void *p)
{
    State &s = *static_cast<State *>(p);
    s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.layer);
    s.count = 0;
    const int twigs[][4] = {{-2,4,30,12},{14,8,26,20},{30,12,46,9},{24,11,38,22}};
    for (const auto &a : twigs) for (double k = 0; k <= 1; k += .03)
        s.branch[s.count++] = {lerp(a[0], a[2], k), lerp(a[1], a[3], k), 0x2a1418};
    const int clumps[][4] = {{8,9,7,4},{26,18,8,5},{40,10,8,4},{36,22,6,4},{18,3,8,3},{48,6,5,3}};
    for (int k = 0; k < 6; ++k) {
        const auto &a = clumps[k];
        for (int y = a[1] - a[3] - 1; y <= a[1] + a[3] + 1; ++y)
            for (int x = a[0] - a[2] - 1; x <= a[0] + a[2] + 1; ++x) {
                const double n = fbm(x / 2.2, y / 2.2, 2, 50 + k), d = hypot((x - a[0]) / double(a[2]), (y - a[1]) / double(a[3])) + (n - .5) * .9;
                if (d < 1 && n > .36) s.branch[s.count++] = {double(x), double(y), uint32_t(n > .62 ? 0xd84a24 : n > .5 ? 0xb8341e : 0x8a2418)};
            }
    }
}
bool render(void *p, uint32_t us, uint8_t *grid)
{
    if (!p || !grid) return false;
    State &s = *static_cast<State *>(p); Painting &f = s.f;
    if (!f.valid_background) return false;
    const double t = us / 1000000.0;
    f.begin(); sun(s, 60, 50, 7, 1.5, 0xfffaea, 0xfff0c8);
    for (int i = 0; i < 18; ++i) {
        const double q = fmod(((i * 31) % 47) / 47.0 + t * .04, 1), len = 4 + 14 * q, x0 = ((i * 59) % 83) / 83.0 * (W + 20) - 10;
        const int y = roundjs(88 + 19 * q);
        for (int x = roundjs(x0 - len / 2); x < x0 + len / 2; ++x) {
            f.add(x, y, color(0xe0b090), .5, s.layer, 3); f.add(x, y + 1, color(0x261e2e), .4, s.layer, 3);
        }
    }
    const int eaves[] = {68,56,45,35,26}; const double widths[] = {11,9.5,8,6.8,5.6};
    for (int i = 0; i < 5; ++i) {
        const double flicker = .8 + .2 * sin(t * 4.1 + i * 1.9) * sin(t * 1.3 + i);
        const int w = int(fmax(2, roundjs(widths[i] * .5)));
        for (int x = 128 - w + 2; x <= 128 + w; ++x) f.add(x, eaves[i] + 3, mix(color(0xf0a838), color(0xffd070), flicker), .95);
    }
    for (int i = 0; i < 3; ++i) {
        const int x = 34 + i * 26, y = roundjs(85 - 11 * sin(PI * (x - 22) / 76)) - 7;
        const double flicker = .82 + .18 * sin(t * 3.7 + i * 2.3);
        f.add(x, y - 1, color(0x2a1418), 1);
        for (int yy = y; yy < y + 3; ++yy) for (int xx = x - 1; xx <= x + 1; ++xx) f.add(xx, yy, mix(color(0xf0a838), color(0xffd070), flicker), 1);
        for (int yy = 86 + (86 - y) - 2; yy < 86 + (86 - y) + 1; ++yy) f.add(x, yy, color(0xf0a838), .5, s.layer, 3);
    }
    const double sw = sin(t * .9) * 1.4 + sin(t * 2.3) * .4;
    for (unsigned i = 0; i < s.count; ++i) {
        const BranchCell &b = s.branch[i]; const double k = clamp(b.x / 50);
        f.add(b.x + sw * k, b.y + sw * k * .4, color(b.rgb), 1);
    }
    const uint32_t reds[] = {0xffb050,0xff8a3a,0xf06a2a,0xd84a24,0xb8341e};
    for (int i = 0; i < 46; ++i) {
        const double ph = ((i * 37) % 101) / 101.0, speed = .035 + ((i * 13) % 7) * .006, freq = .7 + (i % 4) * .25;
        const double q = fmod(ph + t * speed, 1), y = -4 + q * (H + 8), x = ((i * 97) % 211) - 10 + sin(t * freq + ph * 9) * (3 + i % 5) + q * 16;
        const double flip = sin(t * freq * 2.4 + ph * 7); const Color c = color(reds[i % 5]);
        f.add(x, y, c, 1);
        if (flip > .2) f.add(x + 1, y, c, 1); else if (flip < -.2) f.add(x, y + 1, c, 1);
    }
    f.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, true, grid);
    return true;
}
}
}
namespace {
namespace textland {
constexpr int C = 96, MAX = C * 40;
struct Random {
    uint32_t a;
    double next() {
        a += UINT32_C(0x6d2b79f5); uint32_t t = a;
        t = (t ^ (t >> 15)) * (t | 1U);
        t ^= t + (t ^ (t >> 7)) * (t | 61U);
        return (t ^ (t >> 14)) / 4294967296.0;
    }
};
struct Grid {
    iscreen_scene_cell_t cells[MAX];
    uint32_t pal[62];
    int rows;
    void put(double xx, double yy, uint32_t glyph, uint32_t rgb) {
        const int x = int(floor(xx)), y = int(floor(yy));
        if (x >= 0 && x < C && y >= 0 && y < rows) cells[x + y * C] = {rgb, iscreen_scene_ink(glyph)};
    }
    void finish(uint8_t *out) {
        const iscreen_scene_tone_t tone = {C, unsigned(rows), false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
    uint32_t group(int start, int n, double v) const { return pal[start + (v <= 0 ? 0 : v >= 1 ? n - 1 : int(floor(v * n)))]; }
    void gradient(int start, int n, const uint32_t *stops, int count) {
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / (n - 1) * (count - 1);
            const int k = int(fmin(count - 2, floor(t))); uint32_t rgb = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                const double a = (stops[k] >> shift) & 255, b = (stops[k + 1] >> shift) & 255;
                rgb |= uint32_t(roundjs(lerp(a, b, t - k))) << shift;
            }
            pal[start + i] = rgb;
        }
    }
};
uint32_t shade(double v) { const uint32_t sh[] = {0x2591,0x2592,0x2593,0x2588}; return sh[v <= 0 ? 0 : v >= 1 ? 3 : int(floor(v * 4))]; }

namespace cherry {
struct Tree { double x,y,rad,s; };
struct Falling { double x,y,sp,ph; int c; };
struct Floating { double u,p,ph; };
struct State { Grid g; Tree trees[18]; Falling falling[70]; Floating floating[40];
    uint8_t water[C * 36]; iscreen_scene_cell_t base[C * 36];
    float hill[C], river_scale[36];
};
inline float unit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline uint32_t shade_fast(float v) { const uint32_t sh[] = {0x2591,0x2592,0x2593,0x2588}; return sh[v <= 0 ? 0 : v >= 1 ? 3 : int(v * 4)]; }
inline uint32_t group_fast(const Grid &g, int start, int n, float v) { return g.pal[start + (v <= 0 ? 0 : v >= 1 ? n - 1 : int(v * n))]; }
inline void cell(Grid &g, int x, int y, uint32_t glyph, uint32_t rgb) { g.cells[x + y * C] = {rgb, iscreen_scene_ink(glyph)}; }
double cxAt(double y) { return 48 + (y - 12) * .6 + sin((y - 12) * .12) * 3; }
double hwAt(double y) { return .8 + (y - 12) * 1.25; }
void reset(void *p) {
    State &s = *static_cast<State *>(p); Grid &g = s.g; g.rows = 36;
    const uint32_t sky[] = {0x8fb8e8,0xbcd4f0,0xf2d6e4,0xffe8ee}, blossom[] = {0x7a2c50,0xc25486,0xee8cb4,0xffc4dc,0xfff2f8};
    const uint32_t grass[] = {0x2e5a2a,0x4f8a3a,0x86b850,0xb8d878}, water[] = {0x1e4a78,0x3a72a8,0x6aa0d0,0xa8cff0};
    g.gradient(0,8,sky,4); g.pal[8]=0x9fb4cc; g.pal[9]=0xb8c6d8;
    g.gradient(10,12,blossom,5); g.pal[22]=0x2a1418; g.pal[23]=0x4a2a2a;
    g.gradient(24,8,grass,4); g.gradient(32,8,water,4);
    g.pal[40]=0xb0607e; g.pal[41]=0xe094b4; g.pal[42]=0xff9cc4; g.pal[43]=0xffd6e6; g.pal[44]=0xffffff;
    Random r = {31}; int at = 0;
    for (int k = 0; k < 9; ++k) {
        const double y = 13 + pow(k / 8.0, 1.6) * 21, rad = 1.8 + (y - 12) * .75;
        for (int side = -1; side <= 1; side += 2) s.trees[at++] = {cxAt(y) + side * (hwAt(y) + 2 + rad * .5), y, rad, r.next() * 9};
    }
    memset(s.water, 0, sizeof s.water);
    for (int y = 13; y < 36; ++y) for (int x = 0; x < C; ++x) if (fabs(x - cxAt(y)) < hwAt(y)) s.water[x + y * C] = 1;
    for (auto &a : s.falling) { a.x=r.next()*C; a.y=r.next()*36; a.sp=1.5+r.next()*2; a.ph=r.next()*2*PI; a.c=int(floor(r.next()*3)); }
    for (auto &a : s.floating) { a.u=r.next()*2-1; a.p=r.next(); a.ph=r.next()*2*PI; }
    (void)shade(0); // Retain the shared helper without changing other scene code.
    memset(s.base, 0, sizeof s.base);
    for (int x=0;x<C;++x) s.hill[x] = float(10-2.5*fbm(x*.05,3,3,4));
    for (int y=0;y<36;++y) for (int x=0;x<C;++x) {
        const int i=x+y*C;
        s.river_scale[y]=float(.12/(.3+(y-12)/24.0));
        if (y<=12) {
            const double hill=10-2.5*fbm(x*.05,3,3,4);
            if(y>=hill) s.base[i]={g.group(8,2,y>hill+1?1:0),iscreen_scene_ink(0x2593)};
        } else {
            const double d=(y-12)/24.0;
            if(s.water[i]) {
                if(hwAt(y)-fabs(x-cxAt(y))<1.2+d*3) s.water[i]=2;
            } else {
                const double n=fbm(x*.15,y*.4,3,5),v=clamp(.25+d*.4+(n-.5)*.7);
                s.base[i]={g.group(24,8,v),iscreen_scene_ink(n>.6?0x2593:0x2588)};
                if(n>.68&&(x*7+y*3)%5==0) s.base[i]={g.pal[42],iscreen_scene_ink(0x2593)};
            }
        }
    }
}
bool render(void *p, uint32_t us, uint8_t *out) {
    if (!p || !out) return false;
    State &s = *static_cast<State *>(p); Grid &g = s.g; const double t = us / 1000000.0;
    memcpy(g.cells,s.base,sizeof s.base);
    const float time=float(t);
    for(int y=0;y<=12;++y) for(int x=0;x<C;++x) {
        if(y>=s.hill[x]) continue;
        const float v=unit(y/12.0f+(fbm3_fast(x*.04f-time*.04f,y*.25f,1)-.5f)*.4f);
        cell(g,x,y,v>.4f?0x2588:0x2593,group_fast(g,0,8,v));
    }
    for(int y=13;y<36;++y) {
        const float d=(y-12)/24.0f, yy=float(y*.5-t*1.4);
        for(int x=0;x<C;++x) {
            const int i=x+y*C;
            if(!s.water[i]) continue;
            const float flow=fbm3_fast(x*s.river_scale[y],yy,7);
            if(s.water[i]==2&&flow>.38f) cell(g,x,y,flow>.55f?0x2593:0x2592,g.pal[flow>.55f?41:40]);
            else {const float v=unit(.2f+d*.35f+(flow-.5f)*.9f);cell(g,x,y,flow>.62f?0x2248:shade_fast(.6f+v*.4f),group_fast(g,32,8,v));}
        }
    }
    for(const auto &a:s.trees) {
        const double h=a.rad*.55;
        for(int j=0;j<h+1;++j) for(int w=0;w<fmax(1,a.rad*.12);++w) g.put(a.x+sin(a.s)*j*.15+w,a.y-j,0x2588,g.group(22,2,j%2));
        const double cy=a.y-h-a.rad*.35;
        const float inverse_x=float(1/(a.rad*1.25)),inverse_y=float(1/(a.rad*.55));
        const float scale_x=float(.35/sqrt(a.rad)),scale_y=float(.7/sqrt(a.rad));
        const float tx=float(a.x),ty=float(cy);
        const int x0=int(fmax(0,floor(a.x-a.rad*1.3))),x1=int(fmin(C-1,ceil(a.x+a.rad*1.3)));
        for(int y=int(floor(cy-a.rad*.6));y<=ceil(cy+a.rad*.45);++y) {
            if(y<0||y>=36) continue;
            const float dy=(y-ty)*inverse_y;
            const float sway=float(sin(t*1.2+a.s+y*.3)*.08);
            const float yy=float(y)*scale_y+float(t*.05),phase=float(a.s)+sway;
            for(int x=x0;x<=x1;++x) {
                if(x<0||x>=C)continue;
                const float dx=(x-tx)*inverse_x;
                const float n=fbm3_fast(x*scale_x+phase,yy,21),dd=sqrtf(dx*dx+dy*dy)-(n-.5f)*.9f;
                if(dd>1)continue;
                const float lit=unit(.35f+(n-.5f)*1.4f-dy*.3f+(1-dd)*.15f);
                cell(g,x,y,shade_fast(.55f+lit*.5f),group_fast(g,10,12,lit));
            }
        }
    }
    for(const auto &a:s.floating) {
        const double q=fmod(t*.06+a.p,1),y=13+q*q*23,x=cxAt(y)+a.u*hwAt(y)*.85+sin(t+a.ph)*.6;
        const int i=int(floor(x))+int(floor(y))*C;
        if(i>=0&&i<C*36&&s.water[i])g.put(x,y,q>.4?0x2588:0x2593,g.pal[44]);
    }
    for(const auto &a:s.falling) {
        const double y=fmod(a.y+t*a.sp,36),x=fmod(fmod(a.x+t*2.5+sin(t*1.7+a.ph)*2,C)+C,C);
        g.put(x,y,a.c==0?0x2588:0x2593,g.pal[a.c==0?42:44]);
    }
    g.finish(out);return true;
}
}

namespace taj {
struct Bird { double x,y,sp,ph; };
struct State { Grid g; uint32_t glyph[C*27]; float value[C*27]; uint8_t kind[C*27]; Bird birds[6];
    iscreen_scene_cell_t base[C*40]; float sky[C*27]; uint8_t pool_lo[13],pool_hi[13]; uint16_t cypress[384],cypress_count; uint8_t cypress_color[384];
};
inline void cell(Grid &g,int i,uint32_t ch,uint32_t rgb) { g.cells[i]={rgb,iscreen_scene_ink(ch)}; }
inline float unit(float v) { return v<0?0:v>1?1:v; }
inline uint32_t group_fast(const Grid &g,int start,int n,float v) { return g.pal[start+(v<=0?0:v>=1?n-1:int(v*n))]; }
inline float streak_fast(float x,float y) {
    return (8*noise_fast(x,y,2)+4*noise_fast(x*2,y*2,19)+2*noise_fast(x*4,y*4,36)+noise_fast(x*8,y*8,53))*(1.0f/15);
}
double light(double x,double half) {return clamp(.55+((x-48)/half)*.35);}
void put(State &s,double xx,double yy,uint32_t ch,double v,int kind=0) {
    const int x=roundjs(xx),y=roundjs(yy);if(x<0||x>=C||y<0||y>=27)return;
    const int i=x+y*C;s.glyph[i]=ch;s.value[i]=float(v);s.kind[i]=uint8_t(kind);
}
void reset(void *p) {
    State &s=*static_cast<State *>(p);Grid &g=s.g;g.rows=40;
    const uint32_t sky[]={0x2a2058,0x5a2e70,0xa8406e,0xe8705a,0xffaa5a,0xffe0a0},marble[]={0x5a4a6a,0x8a7090,0xc8a0a8,0xf0c8b0,0xfff0e0};
    const uint32_t lawn[]={0x14281a,0x24442a,0x3a5e34},pool[]={0x2a2a58,0x5a3a70,0xc06a70,0xffb070};
    g.gradient(0,14,sky,6);g.pal[14]=0xffd080;g.pal[15]=0xfff4d8;g.gradient(16,10,marble,5);
    g.pal[26]=0x2a1e34;g.pal[27]=0x4a3450;g.pal[28]=0x0c1a14;g.pal[29]=0x1a3020;
    g.gradient(30,4,lawn,3);g.pal[34]=0x8a7070;g.pal[35]=0xb89488;g.gradient(36,6,pool,4);g.pal[42]=0x1a1020;
    memset(s.glyph,0,sizeof s.glyph);memset(s.value,0,sizeof s.value);memset(s.kind,0,sizeof s.kind);
    for(int y=24;y<27;++y)for(int x=16;x<=80;++x)put(s,x,y,y==24?0x2580:0x2588,.45+(x-16)/64.0*.35);
    for(int y=14;y<24;++y)for(int x=31;x<=65;++x)if(!((x<34||x>62)&&y<16))put(s,x,y,0x2588,light(x,18)-((x<34||x>62)?.12:0));
    for(int y=12;y<24;++y)for(int x=41;x<=55;++x)put(s,x,y,0x2588,light(x,18)+.06);
    for(int y=15;y<24;++y) {const double hw=y<18?(y-15)*1.4+.5:4.5;for(double x=48-hw;x<=48+hw;++x)put(s,x,y,y==15?0x2584:0x2588,0,1);}
    const int axes[]={35,59},levels[]={15,19};
    for(int ax:axes)for(int ay:levels)for(int y=ay;y<ay+4;++y){const double hw=y==ay?.5:1.6;for(double x=ax-hw;x<=ax+hw+.5;++x)put(s,x,y,y==ay?0x2584:0x2588,0,1);}
    for(int y=10;y<12;++y)for(int x=40;x<=56;++x)put(s,x,y,0x2588,light(x,9)-.05);
    for(int y=0;y<10;++y) {
        const double q=(y+.5)/10,hw=q<.18?q/.18*2.2:q<.75?2.2+sin(((q-.18)/.57)*PI*.5)*8:10.2-(q-.75)*10;
        for(double x=48-hw;x<=48+hw;++x){const double nx=(x-48)/(hw+.01);put(s,x,y+1,0x2588,clamp(.5+nx*.38+(1-fabs(nx))*.15-(1-q)*.05));}
    }
    put(s,48,0,0x2502,.9);
    const int kiosks[]={36,60};
    for(int x:kiosks){
        for(int y=11;y<14;++y)for(int xx=x-2;xx<=x+2;++xx)put(s,xx,y,(xx-x)%2?0x2588:0x258c,light(xx,20));
        put(s,x-1,10,0x2584,.6);put(s,x,10,0x2588,.75);put(s,x+1,10,0x2584,.8);put(s,x,9,0x25b2,.8);
    }
    const int minarets[]={20,76,27,69};
    for(int mx:minarets){
        const bool near=mx==20||mx==76;const int top=near?8:10;
        for(int y=top;y<24;++y){const bool balcony=y==top+4||y==top+9||y==top+13;const int w=balcony?2:1;
            for(int x=mx-w;x<=mx+w;++x)put(s,x,y,balcony?0x2580:0x2588,light(x,40)+(balcony?.1:0)-(near?0:.08));}
        put(s,mx-1,top-1,0x2584,.6);put(s,mx,top-1,0x2588,.75);put(s,mx+1,top-1,0x2584,.8);put(s,mx,top-2,0x25b2,.8);
    }
    Random r={3};for(auto &a:s.birds){a.x=r.next()*120;a.y=2+r.next()*8;a.sp=1.5+r.next()*2;a.ph=r.next()*2*PI;}
    memset(s.base,0,sizeof s.base);
    memset(g.cells,0,sizeof g.cells);
    for(int y=0;y<27;++y)for(int x=0;x<C;++x) {
        const int i=x+y*C;const double d=hypot((x-82)/2.0,y-21);
        s.sky[i]=float(pow(y/27.0,1.1)*.85+exp(-d/10)*.4);
        if(d<3.5) { cell(g,i,0x2588,g.group(14,2,d<2.2?1:0));s.base[i]=g.cells[i]; }
    }
    for(int y=27;y<40;++y) {
        const double d=(y-27)/13.0,hw=2+d*9,pw=hw+2+d*3;
        s.pool_lo[y-27]=C;s.pool_hi[y-27]=0;
        for(int x=0;x<C;++x) {
            const double dx=fabs(x-48.0);const int i=x+y*C;
            if(dx<hw) { if(s.pool_lo[y-27]==C)s.pool_lo[y-27]=uint8_t(x);s.pool_hi[y-27]=uint8_t(x+1);continue; }
            if(dx<pw)cell(g,i,0x2588,g.group(34,2,dx<hw+1?1:0));
            else cell(g,i,noise(x*.3,y,4)>.6?0x2593:0x2588,g.group(30,4,clamp(.2+d*.5+noise(x*.2,y*.6,8)*.3)));
            s.base[i]=g.cells[i];
        }
    }

    s.cypress_count=0;
    for(int k=0;k<6;++k){const double y=29+k*2,off=5+k*2.6,h=2+k*.6;
        for(int side=-1;side<=1;side+=2){const double x=48+side*(off+3);
            for(int j=0;j<h*2;++j){const int w=int(fmax(0,floor((1-fabs(j-h*.7)/(h*1.3))*h*.45)));
                for(int i=-w;i<=w;++i){
                    const int xx=int(floor(x+i)),yy=int(floor(y-j));
                    if(xx>=0&&xx<C&&yy>=0&&yy<40) {
                        s.cypress[s.cypress_count]=uint16_t(xx+yy*C);
                        s.cypress_color[s.cypress_count++]=uint8_t(i>0?29:28);
                    }
                }}}
    }

}
bool render(void *p,uint32_t us,uint8_t *out) {
    if(!p||!out)return false;
    State &s=*static_cast<State *>(p);Grid &g=s.g;const double t=us/1000000.0;
    memcpy(g.cells,s.base,sizeof s.base);
    const float time=float(t);
    for(int y=0;y<27;++y)for(int x=0;x<C;++x){
        const int i=x+y*C;
        if(s.glyph[i]||s.base[i].ink)continue;
        const float streak=streak_fast(x*.025f-time*.04f,y*.5f);
        const float v=unit(s.sky[i]+(streak-.5f)*.45f),scaled=v*14;
        // Resolve only threshold-adjacent cells using Studio's double expression.
        if(fabsf(streak-.6f)<.00002f||(v>0&&v<1&&fabsf(scaled-roundf(scaled))<.0003f)) {
            const double n=fbm(x*.025-t*.04,y*.5,4,2),dist=hypot((x-82)/2.0,y-21);
            const double exact=clamp(pow(y/27.0,1.1)*.85+exp(-dist/10)*.4+(n-.5)*.45);
            cell(g,i,n>.6?0x2593:0x2588,g.group(0,14,exact));
        } else cell(g,i,streak>.6f?0x2593:0x2588,group_fast(g,0,14,v));
    }
    const double glow=.04*sin(t*.5);
    for(int i=0;i<C*27;++i)if(s.glyph[i])g.put(i%C,i/C,s.glyph[i],s.kind[i]?g.group(26,2,s.value[i]>.5?1:0):g.group(16,10,clamp(s.value[i]+glow)));
    for(int y=27;y<40;++y){
        const double d=(y-27)/13.0;
        const int sy=roundjs(26-(y-27)*2.1),wob=roundjs(sin(y*1.7+t*2.5)*.7*(.4+d));
        const float yy=float(y*1.4-t*1.5),base=float(.75-d*.6);
        for(int x=s.pool_lo[y-27];x<s.pool_hi[y-27];++x){
            const int i=x+wob+sy*C;const float rip=noise_fast(x*.3f,yy,6);
            const bool reflected=sy>=0&&i>=0&&i<C*27&&s.glyph[i];
            const float v=unit(base+(rip-.5f)*.4f),scaled=v*6;
            if(fabsf(rip-.25f)<.00002f||fabsf(rip-.55f)<.00002f||fabsf(rip-.6f)<.00002f||
               (v>0&&v<1&&fabsf(scaled-roundf(scaled))<.0003f)) {
                const double n=noise(x*.3,y*1.4-t*1.5,6);
                if(reflected&&n>.25)cell(g,x+y*C,n>.6?0x2593:0x2592,s.kind[i]?g.pal[26]:g.group(16,10,clamp(s.value[i]-.15)));
                else cell(g,x+y*C,n>.55?0x2593:0x2588,g.group(36,6,clamp(.75-d*.6+(n-.5)*.4)));
            }else if(reflected&&rip>.25f)cell(g,x+y*C,rip>.6f?0x2593:0x2592,s.kind[i]?g.pal[26]:g.group(16,10,clamp(s.value[i]-.15)));
            else cell(g,x+y*C,rip>.55f?0x2593:0x2588,group_fast(g,36,6,v));
        }
    }
    for(unsigned k=0;k<s.cypress_count;++k)cell(g,s.cypress[k],0x2588,g.pal[s.cypress_color[k]]);
    for(const auto &a:s.birds){const double x=fmod(a.x+t*a.sp,120)-10,y=a.y+sin(t*.8+a.ph);const uint32_t ch=sin(t*8+a.ph)>0?'v':'-';g.put(x,y,ch,g.pal[42]);g.put(x+1,y,ch,g.pal[42]);}
    g.finish(out);return true;
}
}
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_cherry_blossom_river = {
    "cherry-blossom-river", sizeof(textland::cherry::State), textland::cherry::reset, textland::cherry::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_taj_mahal_sunset = {
    "taj-mahal-sunset", sizeof(textland::taj::State), textland::taj::reset, textland::taj::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_fuji_dawn_lake = {
    "fuji-dawn-lake", sizeof(fuji::State), fuji::reset, fuji::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_sea_torii_sunset = {
    "sea-torii-sunset", sizeof(torii::State), torii::reset, torii::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_autumn_pagoda_maples = {
    "autumn-pagoda-maples", sizeof(pagoda::State), pagoda::reset, pagoda::render
};
