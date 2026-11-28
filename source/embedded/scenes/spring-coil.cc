/* Native port of library/pieces/spring-coil.js (Studio original).
 * Source SHA-256: 147beb4f4a7d336d7b4e3e82235f88f33801562b3e916b6daf2bd8aca22445bf
 * kit.js SHA-256: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Tone defaults: library/runtime/canvas.js, paintTone; no piece overrides.
 * A steel coil spring hanging from a beam, bouncing a weight as it turns.
 * Retains 641 x 12 tube samples, flat-lit weight triangles, and float32
 * depth storage. BK7258 uses float hot loops and one tangent normalization
 * per frame; other platforms retain the reference double comparisons.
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
constexpr int W = 50, H = 34;
constexpr float TAU = 6.283185307179586476925286766559f;
constexpr char RAMP[] = ".:-=+*#%@";
struct Vec { float x, y, z; };
struct State {
    iscreen_scene_cell_t cells[W * H];
    float depth[W * H];
    float ring_cos[12], ring_sin[12], coil_cos[641], coil_sin[641];
    uint32_t palette[20];
};
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
Vec sub(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(Vec v) {
    float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!l) l = 1;
    return {v.x / l, v.y / l, v.z / l};
}
struct View {
    float ca, sa, ct, st;
    Vec operator()(float x, float y, float z) const {
        const float x1 = x * ca + z * sa, z1 = -x * sa + z * ca;
        return {x1, y * ct - z1 * st, y * st + z1 * ct};
    }
};
Vec project(Vec v) {
    const float k = 6 / (v.z + 6);
    return {W / 2.0f + v.x * k * 15, H / 2.0f - v.y * k * 15 * 0.5f, k};
}
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
        const float t = i / float(n - 1) * (count - 1);
        const int j = int(std::fmin(float(count - 2), std::floor(t)));
        const float f = t - j;
        out[i] = 0;
        for (int b = 0; b <= 16; b += 8) {
            const int a = (stops[j] >> b) & 255, z = (stops[j + 1] >> b) & 255;
            out[i] |= uint32_t(std::floor(a + (z - a) * f + 0.5f)) << b;
        }
    }
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    std::memset(&s, 0, sizeof(s));
    for (int j = 0; j < 12; ++j) { s.ring_cos[j] = std::cos(j / 12.0f * TAU); s.ring_sin[j] = std::sin(j / 12.0f * TAU); }
    for (int i = 0; i <= 640; ++i) { s.coil_cos[i] = std::cos(i / 640.0f * (5 * TAU)); s.coil_sin[i] = std::sin(i / 640.0f * (5 * TAU)); }
    const uint32_t steel[] = {0x0b1016, 0x26323f, 0x566a80, 0xa7bccf, 0xf2f8ff};
    const uint32_t brass[] = {0x1a1410, 0x4a3a2a, 0x8f7558, 0xd8c3a0};
    gradient(s.palette, 12, steel, 5); gradient(s.palette + 12, 8, brass, 4);
}
float light_of(Vec n, float amb, float spec, int pw) {
    constexpr Vec light = {-0.7209739727f, 0.5507440070f, -0.4205681508f};
    const float d = n.x * light.x + n.y * light.y + n.z * light.z;
    const float rz = 2 * d * n.z - light.z;
    const float r2 = rz * rz, r4 = r2 * r2, r8 = r4 * r4, r16 = r8 * r8;
    const float s = d > 0 && rz < 0 ? (pw == 16 ? r16 : r16 * r8 * r4 * r2) : 0;
    return std::fmin(1.0f, amb + std::fmax(0.0f, d) * (1 - amb) * 0.78f + s * spec * 0.6f);
}
void put(State &s, int x, int y, uint32_t ch, uint32_t rgb) {
    if (x >= 0 && x < W && y >= 0 && y < H) s.cells[x + y * W] = {rgb, iscreen_scene_ink(ch)};
}
void set_z(State &s, Vec p, uint32_t ch, uint32_t rgb) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y));
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    const int i = x + y * W;
    if (p.z <= s.depth[i]) return;
    s.depth[i] = float(p.z);
    put(s, x, y, ch, rgb);
}
void triangle(State &s, Vec a, Vec b, Vec c, uint32_t ch, uint32_t rgb) {
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::abs(area) < 1e-6f) return;
    const int x0 = int(std::fmax(0.0f, std::floor(std::fmin(a.x, std::fmin(b.x, c.x)))));
    const int x1 = int(std::fmin(float(W - 1), std::ceil(std::fmax(a.x, std::fmax(b.x, c.x)))));
    const int y0 = int(std::fmax(0.0f, std::floor(std::fmin(a.y, std::fmin(b.y, c.y)))));
    const int y1 = int(std::fmin(float(H - 1), std::ceil(std::fmax(a.y, std::fmax(b.y, c.y)))));
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const float px = x + 0.5f, py = y + 0.5f;
        const float w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
        const float w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area;
        const float w2 = 1 - w0 - w1;
        if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) continue;
        set_z(s, {float(x), float(y), w0 * a.z + w1 * b.z + w2 * c.z}, ch, rgb);
    }
}
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const float t = time_us / 1000000.0f, length = 2.35f + std::sin(t * 2.2f) * 0.5f, bottom = 1.5f - length;
    const View view = {std::cos(t * 0.5f), std::sin(t * 0.5f), std::cos(0.24f), std::sin(0.24f)};
    for (int i = 0; i < W * H; ++i) { s.cells[i] = {ISCREEN_SCENE_EMPTY, 0}; s.depth[i] = -INFINITY; }
    // Helix tangent length depends on extension, never on the coil angle.
    const float pitch = -length / (5 * TAU);
    const float inv_tangent = 1.0f / std::sqrt(0.85f * 0.85f + pitch * pitch);
    for (int i = 0; i <= 640; ++i) {
        const float ca = s.coil_cos[i], sa = s.coil_sin[i], y = 1.5f - length * i / 640;
        const Vec tangent = {-sa * (0.85f * inv_tangent), pitch * inv_tangent, ca * (0.85f * inv_tangent)};
        const Vec radial = {ca, 0, sa}, bin = cross(tangent, radial);
        for (int j = 0; j < 12; ++j) {
            const float cb = s.ring_cos[j], sb = s.ring_sin[j];
            const float nx = radial.x * cb + bin.x * sb, ny = radial.y * cb + bin.y * sb, nz = radial.z * cb + bin.z * sb;
            const Vec n = view(nx, ny, nz);
            if (n.z > 0.3f) continue;
            const Vec pnt = project(view(ca * 0.85f + nx * 0.15f, y + ny * 0.15f, sa * 0.85f + nz * 0.15f));
            const float l = light_of(n, 0.2f, 1, 30);
            set_z(s, pnt, RAMP[int(std::fmin(8.0f, std::floor((0.1f + l * 0.9f) * 9)))],
                  s.palette[int(std::fmin(11.0f, std::floor((0.08f + l * 0.92f) * 12)))]);
        }
    }
    const int beam = int(std::fmax(1.0f, std::floor(project(view(0, 1.5f, 0)).y - (0.85f * view.st + 0.15f + 0.12f) * 15 * 0.55f) - 1));
    for (int x = 4; x < W - 4; ++x) put(s, x, beam, 0x2580, s.palette[15]);
    for (int x = 6; x < W - 6; x += 3) put(s, x, beam - 1, 0x2571, s.palette[13]);
    const Vec center = view(0, bottom - 0.34f, 0);
    constexpr int box[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    constexpr int faces[6][4] = {{0,1,2,3},{4,5,6,7},{0,1,5,4},{2,3,7,6},{1,2,6,5},{0,3,7,4}};
    Vec vertices[8];
    for (int i = 0; i < 8; ++i) vertices[i] = view(box[i][0] * 0.6f, box[i][1] * 0.32f, box[i][2] * 0.6f);
    for (const auto &face : faces) {
        Vec n = unit(cross(sub(vertices[face[1]], vertices[face[0]]), sub(vertices[face[2]], vertices[face[0]])));
        Vec c = {0, 0, 0}, projected[4];
        for (int j = 0; j < 4; ++j) {
            const Vec v = vertices[face[j]];
            c.x += v.x; c.y += v.y; c.z += v.z;
            projected[j] = project({v.x + center.x, v.y + center.y, v.z + center.z});
        }
        if (n.x * c.x + n.y * c.y + n.z * c.z < 0) n = {-n.x, -n.y, -n.z};
        const float l = light_of(n, 0.2f, 0.6f, 16);
        const uint32_t ch = RAMP[int(std::fmin(8.0f, std::floor((0.15f + l * 0.85f) * 9)))];
        const uint32_t rgb = s.palette[12 + int(std::fmin(7.0f, std::floor((0.15f + l * 0.85f) * 8)))];
        triangle(s, projected[0], projected[1], projected[2], ch, rgb);
        triangle(s, projected[0], projected[2], projected[3], ch, rgb);
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_spring_coil = {"spring-coil", sizeof(State), reset, render};

#else
namespace {
constexpr int W = 50, H = 34;
constexpr double TAU = 6.283185307179586476925286766559;
constexpr char RAMP[] = ".:-=+*#%@";
struct Vec { double x, y, z; };
struct State {
    iscreen_scene_cell_t cells[W * H];
    float depth[W * H];
    double ring_cos[12], ring_sin[12], coil_cos[641], coil_sin[641];
    uint32_t palette[20];
};
const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
Vec sub(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec unit(Vec v) {
    double l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (!l) l = 1;
    return {v.x / l, v.y / l, v.z / l};
}
struct View {
    double ca, sa, ct, st;
    Vec operator()(double x, double y, double z) const {
        const double x1 = x * ca + z * sa, z1 = -x * sa + z * ca;
        return {x1, y * ct - z1 * st, y * st + z1 * ct};
    }
};
Vec project(Vec v) {
    const double k = 6 / (v.z + 6);
    return {W / 2.0 + v.x * k * 15, H / 2.0 - v.y * k * 15 * 0.5, k};
}
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
        const double t = i / double(n - 1) * (count - 1);
        const int j = int(std::fmin(count - 2, std::floor(t)));
        const double f = t - j;
        out[i] = 0;
        for (int b = 0; b <= 16; b += 8) {
            const int a = (stops[j] >> b) & 255, z = (stops[j + 1] >> b) & 255;
            out[i] |= uint32_t(std::floor(a + (z - a) * f + 0.5)) << b;
        }
    }
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    std::memset(&s, 0, sizeof(s));
    for (int j = 0; j < 12; ++j) { s.ring_cos[j] = std::cos(j / 12.0 * TAU); s.ring_sin[j] = std::sin(j / 12.0 * TAU); }
    for (int i = 0; i <= 640; ++i) { s.coil_cos[i] = std::cos(i / 640.0 * (5 * TAU)); s.coil_sin[i] = std::sin(i / 640.0 * (5 * TAU)); }
    const uint32_t steel[] = {0x0b1016, 0x26323f, 0x566a80, 0xa7bccf, 0xf2f8ff};
    const uint32_t brass[] = {0x1a1410, 0x4a3a2a, 0x8f7558, 0xd8c3a0};
    gradient(s.palette, 12, steel, 5); gradient(s.palette + 12, 8, brass, 4);
}
double light_of(Vec n, double amb, double spec, double pw) {
    const Vec light = unit({-0.72, 0.55, -0.42});
    const double d = n.x * light.x + n.y * light.y + n.z * light.z;
    const double rz = 2 * d * n.z - light.z;
    const double s = d > 0 && rz < 0 ? std::pow(-rz, pw) : 0;
    return std::fmin(1, amb + std::fmax(0, d) * (1 - amb) * 0.78 + s * spec * 0.6);
}
void put(State &s, int x, int y, uint32_t ch, uint32_t rgb) {
    if (x >= 0 && x < W && y >= 0 && y < H) s.cells[x + y * W] = {rgb, iscreen_scene_ink(ch)};
}
void set_z(State &s, Vec p, uint32_t ch, uint32_t rgb) {
    const int x = int(std::floor(p.x)), y = int(std::floor(p.y));
    if (x < 0 || x >= W || y < 0 || y >= H) return;
    const int i = x + y * W;
    if (p.z <= s.depth[i]) return;
    s.depth[i] = float(p.z);
    put(s, x, y, ch, rgb);
}
void triangle(State &s, Vec a, Vec b, Vec c, uint32_t ch, uint32_t rgb) {
    const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::abs(area) < 1e-6) return;
    const int x0 = int(std::fmax(0, std::floor(std::fmin(a.x, std::fmin(b.x, c.x)))));
    const int x1 = int(std::fmin(W - 1, std::ceil(std::fmax(a.x, std::fmax(b.x, c.x)))));
    const int y0 = int(std::fmax(0, std::floor(std::fmin(a.y, std::fmin(b.y, c.y)))));
    const int y1 = int(std::fmin(H - 1, std::ceil(std::fmax(a.y, std::fmax(b.y, c.y)))));
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const double px = x + 0.5, py = y + 0.5;
        const double w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area;
        const double w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area;
        const double w2 = 1 - w0 - w1;
        if (w0 < -0.02 || w1 < -0.02 || w2 < -0.02) continue;
        set_z(s, {double(x), double(y), w0 * a.z + w1 * b.z + w2 * c.z}, ch, rgb);
    }
}
bool render(void *p, uint32_t time_us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const double t = time_us / 1000000.0, length = 2.35 + std::sin(t * 2.2) * 0.5, bottom = 1.5 - length;
    const View view = {std::cos(t * 0.5), std::sin(t * 0.5), std::cos(0.24), std::sin(0.24)};
    for (int i = 0; i < W * H; ++i) { s.cells[i] = {ISCREEN_SCENE_EMPTY, 0}; s.depth[i] = -INFINITY; }
    for (int i = 0; i <= 640; ++i) {
        const double ca = s.coil_cos[i], sa = s.coil_sin[i], y = 1.5 - length * i / 640;
        const Vec tangent = unit({-sa * 0.85, -length / (5 * TAU), ca * 0.85});
        const Vec radial = {ca, 0, sa}, bin = cross(tangent, radial);
        for (int j = 0; j < 12; ++j) {
            const double cb = s.ring_cos[j], sb = s.ring_sin[j];
            const double nx = radial.x * cb + bin.x * sb, ny = radial.y * cb + bin.y * sb, nz = radial.z * cb + bin.z * sb;
            const Vec n = view(nx, ny, nz);
            if (n.z > 0.3) continue;
            const Vec pnt = project(view(ca * 0.85 + nx * 0.15, y + ny * 0.15, sa * 0.85 + nz * 0.15));
            const double l = light_of(n, 0.2, 1, 30);
            set_z(s, pnt, RAMP[int(std::fmin(8, std::floor((0.1 + l * 0.9) * 9)))],
                  s.palette[int(std::fmin(11, std::floor((0.08 + l * 0.92) * 12)))]);
        }
    }
    const int beam = int(std::fmax(1, std::floor(project(view(0, 1.5, 0)).y - (0.85 * view.st + 0.15 + 0.12) * 15 * 0.55) - 1));
    for (int x = 4; x < W - 4; ++x) put(s, x, beam, 0x2580, s.palette[15]);
    for (int x = 6; x < W - 6; x += 3) put(s, x, beam - 1, 0x2571, s.palette[13]);
    const Vec center = view(0, bottom - 0.34, 0);
    constexpr int box[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    constexpr int faces[6][4] = {{0,1,2,3},{4,5,6,7},{0,1,5,4},{2,3,7,6},{1,2,6,5},{0,3,7,4}};
    Vec vertices[8];
    for (int i = 0; i < 8; ++i) vertices[i] = view(box[i][0] * 0.6, box[i][1] * 0.32, box[i][2] * 0.6);
    for (const auto &face : faces) {
        Vec n = unit(cross(sub(vertices[face[1]], vertices[face[0]]), sub(vertices[face[2]], vertices[face[0]])));
        Vec c = {0, 0, 0}, projected[4];
        for (int j = 0; j < 4; ++j) {
            const Vec v = vertices[face[j]];
            c.x += v.x; c.y += v.y; c.z += v.z;
            projected[j] = project({v.x + center.x, v.y + center.y, v.z + center.z});
        }
        if (n.x * c.x + n.y * c.y + n.z * c.z < 0) n = {-n.x, -n.y, -n.z};
        const double l = light_of(n, 0.2, 0.6, 16);
        const uint32_t ch = RAMP[int(std::fmin(8, std::floor((0.15 + l * 0.85) * 9)))];
        const uint32_t rgb = s.palette[12 + int(std::fmin(7, std::floor((0.15 + l * 0.85) * 8)))];
        triangle(s, projected[0], projected[1], projected[2], ch, rgb);
        triangle(s, projected[0], projected[2], projected[3], ch, rgb);
    }
    iscreen_scene_halftone(s.cells, &tone, grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_spring_coil = {"spring-coil", sizeof(State), reset, render};

#endif
