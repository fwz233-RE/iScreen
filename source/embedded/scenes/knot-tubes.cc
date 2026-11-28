/* Native ports of library/pieces/{torus-knot,trefoil-tube}.js.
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
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr double TAU = 6.28318530717958647692;
constexpr char RAMP[] = ".:-=+*#%@";
constexpr uint32_t BLOCKS[] = {0x2591, 0x2592, 0x2593, 0x2588};

template<typename T> struct Vec {
    T x, y, z;
    Vec operator+(const Vec &b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(const Vec &b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(T k) const { return {x * k, y * k, z * k}; }
    T dot(const Vec &b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(const Vec &b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    Vec unit() const { return *this * (T(1) / std::sqrt(dot(*this))); }
};

using DoubleVec = Vec<double>;
using FloatVec = Vec<float>;

struct View {
    FloatVec x, y, z;
    FloatVec apply(const FloatVec &p) const { return {x.dot(p), y.dot(p), z.dot(p)}; }
};

View rotation(double ax, double ay, double az)
{
    const float a = float(std::cos(ax)), b = float(std::sin(ax));
    const float c = float(std::cos(ay)), d = float(std::sin(ay));
    const float e = float(std::cos(az)), f = float(std::sin(az));
    return {{e * c, e * d * b - f * a, e * d * a + f * b},
            {f * c, f * d * b + e * a, f * d * a - e * b}, {-d, c * b, c * a}};
}

View knot_rotation(double t)
{
    const double a = t * 0.45, b = 1.2 + std::sin(t * 0.3) * 0.25;
    const float ca = float(std::cos(a)), sa = float(std::sin(a));
    const float cb = float(std::cos(b)), sb = float(std::sin(b));
    // Torus Knot applies its y rotation first, then its x rotation.
    return {{ca, 0, sa}, {sa * sb, cb, -ca * sb}, {-sa * cb, sb, ca * cb}};
}

FloatVec narrow(const DoubleVec &v) { return {float(v.x), float(v.y), float(v.z)}; }

// Keep these indirect calls on the scalar/explicit-output ABI. GCC 10's
// Cortex-M33 backend can miscompile calls returning a multi-double aggregate.
void knot(double s, DoubleVec &out)
{
    const double r = 2 + std::cos(3 * s);
    out = {r * std::cos(2 * s) / 3, std::sin(3 * s) / 3 * 1.1, r * std::sin(2 * s) / 3};
}

void trefoil(double s, DoubleVec &out)
{
    out = {std::sin(s) + 2 * std::sin(2 * s), std::cos(s) - 2 * std::cos(2 * s), -std::sin(3 * s)};
}

void gradient(uint32_t *colors, int count, const uint32_t *stops, int stop_count)
{
    for (int i = 0; i < count; ++i) {
        const double t = double(i) / (count - 1) * (stop_count - 1);
        const int j = std::min(stop_count - 2, int(t));
        colors[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int left = (stops[j] >> shift) & 255, right = (stops[j + 1] >> shift) & 255;
            colors[i] |= uint32_t(left + (right - left) * (t - j) + 0.5) << shift;
        }
    }
}

struct Section {
    FloatVec center, normal, binormal;
};

struct Angle {
    float cos, sin;
};

template<bool Candy> struct Tube {
    static constexpr int COLS = Candy ? 72 : 64;
    static constexpr int ROWS = Candy ? 34 : 32;
    static constexpr int SECTIONS = Candy ? 420 : 1100;
    static constexpr int RING_SAMPLES = Candy ? 40 : 22;
    struct State {
        Section sections[SECTIONS];
        Angle ring[RING_SAMPLES];
        iscreen_scene_cell_t cells[COLS * ROWS];
        float depth[COLS * ROWS];
        uint32_t palette[24];
        float coverage[9];
    };

    static void reset(void *ptr)
    {
        State &s = *static_cast<State *>(ptr);
        const uint32_t red[] = {0x1a0408, 0x5a0c1a, 0xc0203a, 0xff6a7a, 0xffd0d6, 0xffffff};
        const uint32_t cream[] = {0x14100a, 0x4a3a26, 0xa08a64, 0xe8dcc0, 0xfffaf0, 0xffffff};
        const uint32_t glow[] = {0x14051f, 0x4a0f5e, 0xa8237a, 0xff5c7a, 0xffb36b, 0xfff4d6};
        if (Candy) {
            gradient(s.palette, 12, red, 6);
            gradient(s.palette + 12, 12, cream, 6);
            for (int i = 0; i < 4; ++i) s.coverage[i] = iscreen_scene_ink(BLOCKS[i]);
        } else {
            gradient(s.palette, 14, glow, 6);
            for (int i = 0; i < 9; ++i) s.coverage[i] = iscreen_scene_ink(RAMP[i]);
        }
        for (int j = 0; j < RING_SAMPLES; ++j) {
            const double angle = double(j) / RING_SAMPLES * TAU;
            s.ring[j] = {float(std::cos(angle)), float(std::sin(angle))};
        }
        DoubleVec transported{};
        const auto curve = Candy ? trefoil : knot;
        for (int i = 0; i < SECTIONS; ++i) {
            const double t = double(i) / SECTIONS * TAU;
            DoubleVec center, ahead, behind;
            curve(t, center);
            curve(t + 0.001, ahead);
            curve(t - 0.001, behind);
            const DoubleVec tangent = (ahead - behind).unit();
            if (Candy) {
                if (i == 0) transported = tangent.cross({0, 0, 1}).unit();
                transported = (transported - tangent * transported.dot(tangent)).unit();
            } else {
                transported = tangent.cross({0, 1, 0}).unit();
            }
            s.sections[i] = {narrow(center * (Candy ? 0.33 : 1)), narrow(transported),
                             narrow(tangent.cross(transported))};
        }
    }

    static bool render(void *ptr, uint32_t time_us, uint8_t *grid)
    {
        State &s = *static_cast<State *>(ptr);
        const double t = time_us / 1000000.0;
        const View view = Candy ? rotation(0.5 + 0.25 * std::sin(t * 0.33), t * 0.45, t * 0.12)
                                : knot_rotation(t);
        constexpr float radius = Candy ? 0.62f * 0.33f : 0.18f;
        constexpr float scale = Candy ? 26.0f : 24.0f;
        const FloatVec light = (Candy ? FloatVec{-0.55f, 0.62f, -0.56f} : FloatVec{-0.72f, 0.55f, -0.42f}).unit();
        const float background_ink = Candy ? iscreen_scene_ink(0xb7) : 0.0f;
        for (int y = 0; y < ROWS; ++y) for (int x = 0; x < COLS; ++x) {
            const int index = x + y * COLS;
            s.cells[index] = Candy && (((x >> 1) + y) % 4 == 0) ? iscreen_scene_cell_t{0x0c0a10, background_ink}
                                                               : iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0};
            s.depth[index] = -std::numeric_limits<float>::infinity();
        }
        for (int i = 0; i < SECTIONS; ++i) {
            const Section &section = s.sections[i];
            const FloatVec center = view.apply(section.center);
            const FloatVec normal = view.apply(section.normal), binormal = view.apply(section.binormal);
            const double along = Candy ? double(i) / SECTIONS : 0;
            for (int j = 0; j < RING_SAMPLES; ++j) {
                const Angle &angle = s.ring[j];
                const FloatVec n = normal * angle.cos + binormal * angle.sin;
                if (n.z > (Candy ? 0.3f : 0.35f)) continue;
                const FloatVec p = center + n * radius;
                const float z = 5.0f / (p.z + 5.0f);
                const float x = COLS * 0.5f + p.x * z * scale;
                const float y = ROWS * 0.5f - p.y * z * scale * 0.5f;
                if (x < 0 || x >= COLS || y < 0 || y >= ROWS) continue;
                const int index = int(x) + int(y) * COLS;
                if (z <= s.depth[index]) continue;
                s.depth[index] = z;
                const float d = n.dot(light), rz = 2 * d * n.z - light.z;
                float specular = 0;
                if (d > 0 && rz < 0) {
                    const float p2 = rz * rz, p4 = p2 * p2, p8 = p4 * p4, p16 = p8 * p8;
                    specular = Candy ? p16 * p8 * p4 * p2 * 0.75f : p16 * p8 * 0.48f;
                }
                constexpr float ambient = Candy ? 0.14f : 0.22f;
                const float l = std::min(1.0f, ambient + std::max(0.0f, d) * (1 - ambient) *
                                         (Candy ? 0.88f : 0.78f) + specular);
                if (Candy) {
                    const int stripe = int(((along + double(j) / RING_SAMPLES * 0.08) - t * 0.05) * 24 + 1000) & 1;
                    const int color = stripe * 12 + std::min(11, int((0.05f + l * 0.95f) * 12));
                    const int shade = l < 0.2f ? 0 : l < 0.42f ? 1 : l < 0.68f ? 2 : 3;
                    s.cells[index] = {s.palette[color], s.coverage[shade]};
                } else {
                    const float shade = 0.1f + l * 0.9f;
                    s.cells[index] = {s.palette[std::min(13, int(shade * 14))], s.coverage[std::min(8, int(shade * 9))]};
                }
            }
        }
        static const iscreen_scene_tone_t tone = {COLS, ROWS, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(s.cells, &tone, grid);
        return true;
    }
};
}

extern "C" const iscreen_scene_program_t iscreen_scene_torus_knot = {
    "torus-knot", sizeof(Tube<false>::State), Tube<false>::reset, Tube<false>::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_trefoil_tube = {
    "trefoil-tube", sizeof(Tube<true>::State), Tube<true>::reset, Tube<true>::render
};
