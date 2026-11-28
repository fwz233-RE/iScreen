/* Native ports of ASCII Magic's Rising Smoke and Magnetic Field Lines.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com).
 * MIT; full notice in source/host/ascii_magic/LICENSE.
 */
#include "iscreen_scene.h"
#include <cmath>
#include <cstring>

namespace {
constexpr double tau = 6.28318530717958647692;
inline float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline uint32_t hash(int x, int y, int seed)
{
    uint32_t h = uint32_t(x) * 374761393U + uint32_t(y) * 668265263U + uint32_t(seed) * 2147483647U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return h ^ (h >> 16);
}
float noise(float x, float y, int seed)
{
    const int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float u = x - ix, v = y - iy;
    u *= u * (3 - 2 * u); v *= v * (3 - 2 * v);
    constexpr float scale = 1.0f / 4294967296.0f;
    const float a = hash(ix, iy, seed) * scale, b = hash(ix + 1, iy, seed) * scale;
    const float c = hash(ix, iy + 1, seed) * scale, d = hash(ix + 1, iy + 1, seed) * scale;
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}
float fbm(float x, float y, int octaves, int seed)
{
    float value = 0, amp = .5f, norm = 0;
    for (int i = 0; i < octaves; ++i) {
        value += amp * noise(x, y, seed + i * 17); norm += amp;
        amp *= .5f; x *= 2; y *= 2;
    }
    return value / norm;
}
template<int W, int H>
void put(iscreen_scene_cell_t *cells, double x, double y, uint32_t glyph, uint32_t rgb)
{
    const int ix = (int)std::floor(x), iy = (int)std::floor(y);
    if (ix >= 0 && iy >= 0 && ix < W && iy < H) cells[iy * W + ix] = {rgb, iscreen_scene_ink(glyph)};
}

namespace smoke {
constexpr int W = 72, H = 40;
constexpr iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
constexpr uint32_t bg[] = {0x06060c,0x090913,0x0d0d1a,0x121222,0x16162a,0x1b1932,0x201d38,0x26203e};
constexpr uint32_t plume[] = {0x2a2a3e,0x36364d,0x43435b,0x50506a,0x605e7b,0x6f6d8b,0x807d9a,
    0x908daa,0xa19db9,0xb1adc8,0xc2bed6,0xd0cce2,0xdedaec,0xece8f6};
struct State { iscreen_scene_cell_t base[W * H], cells[W * H]; };
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const float v = clamp(.2f + .55f * std::exp(-std::hypot((x - 42) / 2.0f, float(y - 31)) / 18) +
                              (fbm(x * .05f, y * .08f, 2, 3) - .5f) * .2f);
        put<W,H>(s.base, x, y, v > .55f ? 0x2592 : 0x2591, bg[(int)std::fmin(7.0f, std::floor(v * 8))]);
    }
    for (int k = 0; k < 7; ++k) put<W,H>(s.base, 42 - k * 1.4, 32 + k * .55, k ? 0x2571 : 0x25aa, k % 2 ? 0x6a4224 : 0x3a2414);
    put<W,H>(s.base,41,31,0x2591,0xc8501a); put<W,H>(s.base,43,31,0x2591,0xc8501a);
    put<W,H>(s.base,42,30,0x2591,0x4a1a0a);
    for (int x = 20; x <= 40; ++x) put<W,H>(s.base,x,36,0x2584,0x7a7a8a);
    for (int x = 21; x <= 39; ++x) put<W,H>(s.base,x,37,0x2580,0x4a4a58);
    for (int y = 38; y < H; ++y) for (int x = 0; x < W; ++x) put<W,H>(s.base,x,y,0x2593,bg[y == 38 ? 4 : 2]);
}
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0;
    std::memcpy(s.cells, s.base, sizeof(s.cells));
    constexpr uint32_t glyphs[] = {0x20,0x2591,0x2592,0x2593,0x2588};
    for (int y = 0; y < 31; ++y) {
        const float h = (31 - y) / 31.0f, rise = (float)(h * 9 - t * 1.6);
        const float turb = clamp((h - .12f) * 1.6f);
        const float sway = (fbm(rise * .35f, (float)(t * .15), 3, 1) - .5f) * 26 * turb + (float)std::sin(h * 5 - t * .9) * 3 * turb;
        const float width = .7f + h * 9 * (.4f + turb);
        const float shift = std::sin(rise) * .3f;
        for (int x = 0; x < W; ++x) {
            float dx = x + .5f - (42 + sway);
            dx += (noise(x * .12f, rise * .9f, 7) - .5f) * 10 * turb;
            const float z = dx / width;
            // Skip the expensive exponential and four-octave noise outside the plume.
            if (z * z > 3.218876f) continue;
            const float core = std::exp(-z * z);
            const float wisps = fbm(x * .15f + shift, rise * 1.2f, 4, 2);
            const float d = core * (.45f + .9f * wisps) * (1 - h * .55f) * (1 - turb * .25f * (1 - wisps));
            if (d < .12f) continue;
            const float v = clamp(d);
            put<W,H>(s.cells,x,y,glyphs[(int)std::fmin(4.0f,1 + std::floor(v * 4))],plume[(int)std::fmin(13.0f,std::floor(v * 15))]);
        }
    }
    // These static ornaments are above the moving plume in the source draw order.
    put<W,H>(s.cells,42,30,0x2591,0x4a1a0a);
    put<W,H>(s.cells,42,31,0x25cf,.6 + .4 * std::sin(t * 2.3) > .7 ? 0xfff0c0 : 0xffa040);
    iscreen_scene_halftone(s.cells,&tone,grid);
    return true;
}
}

namespace magnet {
constexpr int W = 96, H = 34;
constexpr iscreen_scene_tone_t tone = {W,H,false,0,0,0,-1,0,0};
constexpr uint32_t filings[] = {0x161c2a,0x222e44,0x32445e,0x4a6280,0x6a88a6,0x98b4cc};
constexpr uint32_t lines[] = {0x2a5a7a,0x3a8ab0,0x5ac0e0,0xa8ecff};
constexpr uint32_t dirs[] = {0x2500,0x2571,0x2502,0x2572};
struct State {
    iscreen_scene_cell_t cells[W * H];
    float qx[4], qy[4], seed_x[14], seed_y[14];
    float direction_ink[4], dot_ink, pulse_ink, line_ink;
};
void reset(void *memory)
{
    State &s = *static_cast<State *>(memory);
    for (int i = 0; i < 14; ++i) {
        const double angle = i / 14.0 * tau + .11;
        s.seed_x[i] = float(std::cos(angle) * 1.4);
        s.seed_y[i] = float(std::sin(angle) * 1.4);
    }
    for (int i = 0; i < 4; ++i) s.direction_ink[i] = iscreen_scene_ink(dirs[i]);
    s.dot_ink = iscreen_scene_ink(0xb7);
    s.pulse_ink = iscreen_scene_ink(0x25cf);
    s.line_ink = iscreen_scene_ink(0x2022);
}
void field(const State &s, float x, float y, float &fx, float &fy)
{
    fx = fy = 0;
    for (int k = 0; k < 4; ++k) {
        const float dx = x - s.qx[k], dy = y - s.qy[k];
        const float squared = dx * dx + dy * dy + .6f;
        const float weight = (k & 1 ? -1.0f : 1.0f) / squared;
        fx += dx * weight;
        fy += dy * weight;
    }
}
// Compare squared magnitudes to precomputed brightness boundaries.
int level(float strength, const float *edges, int count)
{
    int n = 0;
    while (n < count && strength >= edges[n]) ++n;
    return n;
}
bool render(void *memory, uint32_t us, uint8_t *grid)
{
    State &s = *static_cast<State *>(memory);
    const double t = us / 1000000.0, phase = t / 24 * tau;
    const double angles[] = {std::sin(phase) * .25, tau / 2 + phase};
    double ux[2], uy[2];
    for (int m = 0; m < 2; ++m) {
        ux[m] = std::cos(angles[m]); uy[m] = std::sin(angles[m]);
        const double cx = m ? 67.2 : 28.8;
        s.qx[m * 2] = (float)(cx + ux[m] * 7); s.qy[m * 2] = (float)(34 + uy[m] * 6.3);
        s.qx[m * 2 + 1] = (float)(cx - ux[m] * 7); s.qy[m * 2 + 1] = (float)(34 - uy[m] * 6.3);
    }
    static const auto squared_edge = [](double exponent, double gain) {
        const double magnitude = std::expm1(exponent) / gain;
        return float(magnitude * magnitude);
    };
    static const float fil_edges[] = {squared_edge(2.2 / 6, 9), squared_edge(2.2 * 2 / 6, 9),
        squared_edge(2.2 * 3 / 6, 9), squared_edge(2.2 * 4 / 6, 9), squared_edge(2.2 * 5 / 6, 9)};
    static const float line_edges[] = {squared_edge(.4, 6), squared_edge(.8, 6), squared_edge(1.2, 6)};
    static const float faint = squared_edge(.08 * 2.2, 9);
    constexpr float diagonal = .4142135623730950488f;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        float fx, fy;
        field(s, x + .5f, y * 2 + 1, fx, fy);
        const float strength = fx * fx + fy * fy, ax = std::fabs(fx), ay = std::fabs(fy);
        const int direction = ay < ax * diagonal ? 0 : ax < ay * diagonal ? 2 : fx * fy < 0 ? 1 : 3;
        const bool dotted = strength < faint || (x + y * 3) % 4 == 0;
        s.cells[y * W + x] = {strength < faint ? 0x06080eU : filings[level(strength, fil_edges, 5)],
                              dotted ? s.dot_ink : s.direction_ink[direction]};
    }
    const double flow = std::fmod(t * 8, 14);
    int first_pulse = int(std::ceil(flow));
    // Keep the original boundary rounding when a pulse lies nearly on an integer.
    if (std::fmod(std::fmod(first_pulse - 1 - flow, 14) + 14, 14) < 1) --first_pulse;
    first_pulse = (first_pulse + 14) % 14;
    for (int m = 0; m < 2; ++m) for (int seed = 0; seed < 14; ++seed) {
        float x = s.qx[m * 2] + s.seed_x[seed], y = s.qy[m * 2] + s.seed_y[seed];
        float fx, fy;
        field(s, x, y, fx, fy);
        int next_pulse = first_pulse;
        for (int k = 0; k < 360; ++k) {
            const float length = std::sqrt(fx * fx + fy * fy);
            const float step = .7f / (length > 0 ? length : 1e-6f);
            x += fx * step;
            y += fy * step;
            if (x < -4 || y < -4 || x > W + 4 || y > H * 2 + 4) break;
            field(s, x, y, fx, fy);
            const bool pulse = k == next_pulse;
            if (pulse) next_pulse += 14;
            if (x >= 0 && x < W && y >= 0 && y < H * 2) {
                auto &cell = s.cells[int(y * .5f) * W + int(x)];
                if (pulse) cell = {m ? 0xfff0a0U : 0xffffffU, s.pulse_ink};
                else if (!(k & 1)) cell = {lines[level(fx * fx + fy * fy, line_edges, 3)], s.line_ink};
            }
            const float dx1 = x - s.qx[1], dy1 = y - s.qy[1], dx3 = x - s.qx[3], dy3 = y - s.qy[3];
            if (dx1 * dx1 + dy1 * dy1 < 1.44f || dx3 * dx3 + dy3 * dy3 < 1.44f) break;
        }
    }
    for (int m = 0; m < 2; ++m) {
        const double cx = m ? 67.2 : 28.8;
        for (int y = 11; y <= 23; ++y) for (int x = (int)std::floor(cx - 12); x <= cx + 12; ++x) {
            const double dx = x + .5 - cx, dy = y * 2 + 1 - 34;
            const double along = dx * ux[m] + dy * uy[m], across = -dx * uy[m] + dy * ux[m];
            if (std::fabs(along) > 7.6 || std::fabs(across) > 2.6) continue;
            const bool edge = std::fabs(across) > 1.6;
            put<W,H>(s.cells,x,y,0x2588,along > 0 ? (edge ? 0xa01e24 : 0xe03a3a) : (edge ? 0x1e3a9a : 0x3a6ae0));
        }
        put<W,H>(s.cells,cx + ux[m] * 3.85,(34 + uy[m] * 3.85) / 2,'N',0xffd0d0);
        put<W,H>(s.cells,cx - ux[m] * 3.85,(34 - uy[m] * 3.85) / 2,'S',0xd0e0ff);
    }
    iscreen_scene_halftone(s.cells,&tone,grid);
    return true;
}
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_fluid_smoke = {"fluid-smoke",sizeof(smoke::State),smoke::reset,smoke::render};
extern "C" const iscreen_scene_program_t iscreen_scene_magnet_field_lines = {"magnet-field-lines",sizeof(magnet::State),magnet::reset,magnet::render};
