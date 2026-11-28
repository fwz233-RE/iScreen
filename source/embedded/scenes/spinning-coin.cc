/* Native port of library/pieces/spinning-coin.js (Studio original).
 * Source SHA-256: f2fc8e6613e50e85c6f7d3e247a84f35fe7ca1402d030426f8bcc52527efe480
 * kit.js SHA-256: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Tone defaults: library/runtime/canvas.js, paintTone; no piece overrides.
 * A gold coin with a raised star spinning on its edge above its own shadow.
 * All 12,840 original samples and their order are retained. BK7258 caches
 * invariant geometry at reset and uses float transforms and lighting. Other
 * platforms retain the reference double geometry and depth comparisons.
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

// T5AI is the TuyaOpen BK7258 platform; host replay can select the same path.
#if defined(__has_include)
#if __has_include("tuya_kconfig.h")
#include "tuya_kconfig.h"
#endif
#endif
#if (defined(ENABLE_T5AI_OS_SERVICE) && ENABLE_T5AI_OS_SERVICE) || (defined(CONFIG_SOC_BK7258) && CONFIG_SOC_BK7258)
namespace {
constexpr int W = 56, H = 30;
constexpr double TAU = 6.283185307179586476925286766559;
struct Vec { float x, y, z; };
struct Sample { Vec object, normal; float factor; };
struct State {
    iscreen_scene_cell_t cells[W * H];
    float depth[W * H];
    double face_cos[150], face_sin[150], edge_cos[260], edge_sin[260];
    uint32_t gold[16];
    Sample geometry[12840];
};
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    std::memset(&s, 0, sizeof(s));
    for (int i = 0; i < 150; ++i) { s.face_cos[i] = std::cos(i / 150.0 * TAU); s.face_sin[i] = std::sin(i / 150.0 * TAU); }
    for (int i = 0; i < 260; ++i) { s.edge_cos[i] = std::cos(i / 260.0 * TAU); s.edge_sin[i] = std::sin(i / 260.0 * TAU); }
    int index = 0;
    for (int side = -1; side <= 1; side += 2) {
        float star_radius[150];
        for (int j = 0; j < 150; ++j) {
            const double angle = std::atan2(side * s.face_sin[j], s.face_cos[j]) + TAU / 4;
            const double k = std::fmod(std::fmod(angle / TAU * 5, 1) + 1, 1);
            star_radius[j] = float(0.28 + 0.34 * std::abs(k - 0.5) * 2);
        }
        for (int i = 0; i <= 34; ++i) {
            const float radius = float(i / 34.0);
            const bool rim = radius > 0.84f, groove = radius > 0.78f && !rim;
            const float star_normal = 1.0f / std::sqrt(1.0f + (radius * .9f) * (radius * .9f));
            const float groove_normal = 1.0f / std::sqrt(1.0f + (radius * .5f) * (radius * .5f));
            for (int j = 0; j < 150; ++j) {
                const float x = float(s.face_cos[j]) * radius, y = float(s.face_sin[j]) * radius;
                const bool star = radius < star_radius[j];
                const float z = side * (.16f + (rim ? .05f : star ? .045f : groove ? -.02f : 0.0f));
                const float normal = groove ? groove_normal : star ? star_normal : 1.0f;
                const float slope = groove ? -.5f : star ? .9f : 0.0f;
                s.geometry[index++] = {{x, y, z}, {x * slope * normal, y * slope * normal, side * normal},
                                       star || rim ? 1.0f : .7f};
            }
        }
    }
    for (int j = 0; j < 260; ++j) for (int k = 0; k < 9; ++k) {
        const double z = -0.16 - 0.05 + k / 8.0 * (0.16 + 0.05) * 2;
        const double ridge = (j & 1) ? 1 : 0.86;
        s.geometry[index++] = {{float(s.edge_cos[j]), float(s.edge_sin[j]), float(z)}, {float(s.edge_cos[j] * ridge), float(s.edge_sin[j] * ridge), 0}, 1};
    }
    const uint32_t stops[] = {0x1a0e02, 0x4a2c06, 0x8a5a10, 0xc8901c, 0xf0c040, 0xffe48a, 0xfff8dc, 0xffffff};
    for (int i = 0; i < 16; ++i) {
        const float t = i / 15.0f * 7;
        const int j = int(std::fmin(6.0f, std::floor(t)));
        const float f = t - j;
        for (int b = 0; b <= 16; b += 8) {
            const int a = (stops[j] >> b) & 255, z = (stops[j + 1] >> b) & 255;
            s.gold[i] |= uint32_t(std::floor(a + (z - a) * f + 0.5f)) << b;
        }
    }
}
void put(State &s, int x, int y, uint32_t ch, uint32_t rgb) {
    s.cells[x + y * W] = {rgb, iscreen_scene_ink(ch)};
}
Vec app(const float *m, Vec v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
}
void sample(State &s, const float *m, float bob, Vec object, Vec normal, float factor) {
    const Vec n = app(m, normal);
    if (n.z > 0) return;
    const Vec p = app(m, object);
    const float k = 6 / (p.z + 6);
    const int x = int(std::floor(W / 2.0f + p.x * k * 21));
    const int y = int(std::floor(H / 2.0f - 2 + bob - p.y * k * 21 * 0.5f));
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    const int i = x + y * W;
    if (k <= s.depth[i]) return;
    constexpr Vec light = {-0.5498625515f, 0.6198450581f, -0.5598600525f};
    const float d = n.x * light.x + n.y * light.y + n.z * light.z;
    const float rz = 2 * d * n.z - light.z;
    const float r2 = rz * rz, r4 = r2 * r2, r8 = r4 * r4;
    const float spec = d > 0 && rz < 0 ? r8 * r8 * r2 : 0;
    const float l = std::fmin(1.0f, 0.18f + std::fmax(0.0f, d) * (1 - 0.18f) * 0.88f + spec * 0.95f) * factor;
    const uint32_t ch = l < 0.2f ? 0x2591 : l < 0.42f ? 0x2592 : l < 0.68f ? 0x2593 : 0x2588;
    s.depth[i] = float(k);
    put(s, x, y, ch, s.gold[int(std::fmin(15.0f, std::floor((0.08f + l * 0.92f) * 16)))]);
}
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const float t = time_us / 1000000.0f, spin = t * 1.9f + 0.6f, bob = std::sin(t * 1.2f) * 0.6f;
    for (int i = 0; i < W * H; ++i) { s.cells[i] = {ISCREEN_SCENE_EMPTY, 0}; s.depth[i] = -INFINITY; }
    for (int y = H - 7; y < H; ++y) for (int x = 0; x < W; ++x) put(s, x, y, 0x2591, 0x16141c);
    const float w = std::fmax(0.12f, std::abs(std::cos(spin))) * 15 + 3;
    for (int y = H - 6; y < H - 1; ++y) for (int x = 0; x < W; ++x) {
        const float d = std::hypot((x + 0.5f - W / 2.0f) / w, (y + 0.5f - (H - 3.5f)) / 1.8f);
        if (d < 1) put(s, x, y, d < 0.6f ? 0x2593 : 0x2592, 0x0c0b10);
    }
    const float a = std::cos(0.12f), b = std::sin(0.12f), c = std::cos(spin), d = std::sin(spin);
    const float e = std::cos(0.06f * std::sin(t)), f = std::sin(0.06f * std::sin(t));
    const float m[] = {e * c, e * d * b - f * a, e * d * a + f * b,
                        f * c, f * d * b + e * a, f * d * a - e * b, -d, c * b, c * a};
    for (const Sample &v : s.geometry) sample(s, m, bob, v.object, v.normal, v.factor);

    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_spinning_coin = {"spinning-coin", sizeof(State), reset, render};

#else
namespace {
constexpr int W = 56, H = 30;
constexpr double TAU = 6.283185307179586476925286766559;
struct Vec { double x, y, z; };
struct State {
    iscreen_scene_cell_t cells[W * H];
    float depth[W * H];
    double face_cos[150], face_sin[150], edge_cos[260], edge_sin[260];
    uint32_t gold[16];
};
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
Vec unit(Vec n) {
    const double l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    return {n.x / l, n.y / l, n.z / l};
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    std::memset(&s, 0, sizeof(s));
    for (int i = 0; i < 150; ++i) { s.face_cos[i] = std::cos(i / 150.0 * TAU); s.face_sin[i] = std::sin(i / 150.0 * TAU); }
    for (int i = 0; i < 260; ++i) { s.edge_cos[i] = std::cos(i / 260.0 * TAU); s.edge_sin[i] = std::sin(i / 260.0 * TAU); }
    const uint32_t stops[] = {0x1a0e02, 0x4a2c06, 0x8a5a10, 0xc8901c, 0xf0c040, 0xffe48a, 0xfff8dc, 0xffffff};
    for (int i = 0; i < 16; ++i) {
        const double t = i / 15.0 * 7;
        const int j = int(std::fmin(6, std::floor(t)));
        const double f = t - j;
        for (int b = 0; b <= 16; b += 8) {
            const int a = (stops[j] >> b) & 255, z = (stops[j + 1] >> b) & 255;
            s.gold[i] |= uint32_t(std::floor(a + (z - a) * f + 0.5)) << b;
        }
    }
}
void put(State &s, int x, int y, uint32_t ch, uint32_t rgb) {
    s.cells[x + y * W] = {rgb, iscreen_scene_ink(ch)};
}
Vec app(const double *m, Vec v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
}
void sample(State &s, const double *m, double bob, Vec object, Vec normal, double factor) {
    const Vec p = app(m, object), n = app(m, normal);
    const double k = 6 / (p.z + 6);
    if (n.z > 0) return;
    const int x = int(std::floor(W / 2.0 + p.x * k * 21));
    const int y = int(std::floor(H / 2.0 - 2 + bob - p.y * k * 21 * 0.5));
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    const int i = x + y * W;
    if (k <= s.depth[i]) return;
    const Vec light = unit({-0.55, 0.62, -0.56});
    const double d = n.x * light.x + n.y * light.y + n.z * light.z;
    const double rz = 2 * d * n.z - light.z;
    const double spec = d > 0 && rz < 0 ? std::pow(-rz, 18) : 0;
    const double l = std::fmin(1, 0.18 + std::fmax(0, d) * (1 - 0.18) * 0.88 + spec * 0.95) * factor;
    const uint32_t ch = l < 0.2 ? 0x2591 : l < 0.42 ? 0x2592 : l < 0.68 ? 0x2593 : 0x2588;
    s.depth[i] = float(k);
    put(s, x, y, ch, s.gold[int(std::fmin(15, std::floor((0.08 + l * 0.92) * 16)))]);
}
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const double t = time_us / 1000000.0, spin = t * 1.9 + 0.6, bob = std::sin(t * 1.2) * 0.6;
    for (int i = 0; i < W * H; ++i) { s.cells[i] = {ISCREEN_SCENE_EMPTY, 0}; s.depth[i] = -INFINITY; }
    for (int y = H - 7; y < H; ++y) for (int x = 0; x < W; ++x) put(s, x, y, 0x2591, 0x16141c);
    const double w = std::fmax(0.12, std::abs(std::cos(spin))) * 15 + 3;
    for (int y = H - 6; y < H - 1; ++y) for (int x = 0; x < W; ++x) {
        const double d = std::hypot((x + 0.5 - W / 2.0) / w, (y + 0.5 - (H - 3.5)) / 1.8);
        if (d < 1) put(s, x, y, d < 0.6 ? 0x2593 : 0x2592, 0x0c0b10);
    }
    const double a = std::cos(0.12), b = std::sin(0.12), c = std::cos(spin), d = std::sin(spin);
    const double e = std::cos(0.06 * std::sin(t)), f = std::sin(0.06 * std::sin(t));
    const double m[] = {e * c, e * d * b - f * a, e * d * a + f * b,
                        f * c, f * d * b + e * a, f * d * a - e * b, -d, c * b, c * a};
    for (int side = -1; side <= 1; side += 2) for (int i = 0; i <= 34; ++i) for (int j = 0; j < 150; ++j) {
        const double r = i / 34.0, x = s.face_cos[j] * r, y = s.face_sin[j] * r;
        const double angle = std::atan2(side * y, x) + TAU / 4;
        const double k = std::fmod(std::fmod(angle / TAU * 5, 1) + 1, 1);
        const bool rim = r > 0.84, star = std::hypot(x, y) < 0.28 + 0.34 * std::abs(k - 0.5) * 2;
        const bool groove = r > 0.78 && r <= 0.84;
        const double z = side * (0.16 + (rim ? 0.05 : star ? 0.045 : groove ? -0.02 : 0));
        Vec n = {0, 0, double(side)};
        if (star) n = unit({x * 0.9, y * 0.9, double(side)});
        if (groove) n = unit({-x * 0.5, -y * 0.5, double(side)});
        sample(s, m, bob, {x, y, z}, n, star || rim ? 1 : 0.7);
    }
    for (int j = 0; j < 260; ++j) for (int k = 0; k < 9; ++k) {
        const double z = -0.16 - 0.05 + k / 8.0 * (0.16 + 0.05) * 2;
        const double ridge = (j & 1) ? 1 : 0.86;
        sample(s, m, bob, {s.edge_cos[j], s.edge_sin[j], z}, {s.edge_cos[j] * ridge, s.edge_sin[j] * ridge, 0}, 1);
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_spinning_coin = {"spinning-coin", sizeof(State), reset, render};

#endif
