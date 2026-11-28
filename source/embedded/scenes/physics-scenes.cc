/* Live native ports of the Studio library/pieces/{binary-stars,bouncing-balls,
 * newtons-cradle,orbital-gravity,pendulum-wave}.js and library/lib/kit.js.
 * Original grids, palettes, glyph coverage, drawing order and timing retained.
 * Per-cell shading and trail storage use float. Small bounce/orbit integrators
 * retain double to prevent chaotic trajectory drift; cradle coordinates and
 * discrete simulation clocks retain JS precision at cell/step boundaries.
 * All state is bounded and caller-owned. No frame or orbit dumps are embedded.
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
#include <cstdio>
#include <cstring>

namespace physics {
constexpr float TAU = 6.2831853071795864769f;
constexpr uint32_t FULL = 0x2588, DARK = 0x2593, MED = 0x2592, LIGHT = 0x2591;
constexpr uint32_t DOT = 0xb7, BULLET = 0x2022, UPPER = 0x2580, LOWER = 0x2584;
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int round_js(float v) { return int(std::floor(v + 0.5f)); }
int level(float v, int n) { int i = int(std::floor(v * n)); return i < 0 ? 0 : i >= n ? n - 1 : i; }
struct Vec { float x, y; };

// Grid::set floors coordinates. paintTone excludes spaces from its histogram.
template<int W, int H> struct Canvas {
    iscreen_scene_cell_t cells[W * H];
    template<typename X, typename Y> void set(X x, Y y, uint32_t ch, uint32_t rgb) {
        const int ix = int(std::floor(x)), iy = int(std::floor(y));
        if (ix >= 0 && ix < W && iy >= 0 && iy < H)
            cells[ix + iy * W] = {ch == ' ' ? ISCREEN_SCENE_EMPTY : rgb, iscreen_scene_ink(ch)};
    }
    void line(int x0, int x1, int y, uint32_t ch, uint32_t rgb) {
        for (int x = x0; x <= x1; ++x) set(float(x), float(y), ch, rgb);
    }
    void text(int x, int y, const char *str, uint32_t rgb) {
        // Decode UTF-8 so a Studio glyph occupies exactly one source cell.
        const unsigned char *p = reinterpret_cast<const unsigned char *>(str);
        while (*p) {
            uint32_t ch = *p++;
            if (ch >= 0xe0) { ch = ((ch & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
            else if (ch >= 0xc0) { ch = ((ch & 31) << 6) | (*p++ & 63); }
            set(float(x++), float(y), ch, rgb);
        }
    }
    void finish(uint8_t *grid) {
        const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, grid);
    }
};
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
        const float t = float(i) / (n - 1) * (count - 1);
        const int j = int(std::fmin(float(count - 2), std::floor(t)));
        const float f = t - j;
        uint32_t rgb = 0;
        for (int b = 0; b <= 16; b += 8) {
            const int a = (stops[j] >> b) & 255, z = (stops[j + 1] >> b) & 255;
            rgb |= uint32_t(round_js(a + (z - a) * f)) << b;
        }
        out[i] = rgb;
    }
}
template<size_t N> void gradient(uint32_t *out, int n, const uint32_t (&stops)[N]) {
    gradient(out, n, stops, int(N));
}
double random(uint32_t &seed) {
    uint32_t t = (seed += UINT32_C(0x6d2b79f5));
    t = (t ^ (t >> 15)) * (t | 1U);
    t ^= t + (t ^ (t >> 7)) * (t | 61U);
    return double(t ^ (t >> 14)) / 4294967296.0;
}
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393U + uint32_t(y) * 668265263U + uint32_t(seed) * 2147483647U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return float(h ^ (h >> 16)) * (1.0f / 4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x - ix, v = y - iy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed);
    const float c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}
float fbm(float x, float y) {
    return (0.5f * noise(x, y, 8) + 0.25f * noise(x * 2, y * 2, 25) +
            0.125f * noise(x * 4, y * 4, 42)) / 0.875f;
}

namespace binary {
struct Star { float x, y, z; };
struct State {
    Canvas<96, 34> g;
    iscreen_scene_cell_t background[96 * 34];
    uint32_t a[10], b[10];
};
constexpr uint32_t ta[] = {0x4a1e0a, 0x7a3a12, 0xb0601e, 0xe08a30};
constexpr uint32_t tb[] = {0x102a4a, 0x1a4a7a, 0x2a70b0, 0x5aa0e0};
void positions(float t, Star (&out)[2]) {
    // fmod deliberately retains JS's negative remainder for historical trails.
    const float m = std::fmod(t / 9, 1.0f) * TAU;
    float e = m;
    for (int i = 0; i < 8; ++i) e -= (e - 0.55f * std::sin(e) - m) / (1 - 0.55f * std::cos(e));
    const float x = std::cos(e) - 0.55f, y = std::sqrt(1 - 0.55f * 0.55f) * std::sin(e);
    constexpr float cr = 0.9393727128f, sr = 0.3428978075f;
    const float rx = x * cr - y * sr, ry = x * sr + y * cr;
    out[0] = {48 - 0.32f * rx * 40, 17 - 0.32f * ry * 12.4f, -0.32f * ry};
    out[1] = {48 + 0.68f * rx * 40, 17 + 0.68f * ry * 12.4f, 0.68f * ry};
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    const uint32_t a[] = {0x3a1206,0x7a2a0a,0xc0520e,0xf08a20,0xffc050,0xfff0b0,0xffffff};
    const uint32_t b[] = {0x081a3a,0x123a7a,0x2a6ac0,0x5aa8f0,0xa8dcff,0xf0faff,0xffffff};
    gradient(s.a, 10, a); gradient(s.b, 10, b);
    constexpr uint32_t sky[] = {0x04050c,0x080a18,0x0e1024,0x161834};
    for (int y = 0; y < 34; ++y) for (int x = 0; x < 96; ++x) {
        const float n = fbm(x * 0.05f, y * 0.1f), h = noise(x * 9.1f, y * 7.3f, 2);
        if (h > 0.975f) s.g.set(x,y,h > 0.992f ? BULLET : DOT,h > 0.99f ? 0xc8d0f0 : 0x5a6080);
        else s.g.set(x,y,n > 0.58f ? LIGHT : (x + y * 2) % 5 ? ' ' : DOT,sky[n > 0.58f ? 3 : n > 0.5f ? 2 : 1]);
    }
    std::memcpy(s.background, s.g.cells, sizeof(s.background));
}
void disc(State &s, Star c, float r, const uint32_t *palette) {
    for (int y = int(std::floor(c.y - r)); y <= c.y + r; ++y)
        for (int x = int(std::floor(c.x - r * 2)); x <= c.x + r * 2; ++x) {
            const float u = (x + 0.5f - c.x) / (r * 2), v = (y + 0.5f - c.y) / r, d = u*u + v*v;
            if (d > 1) continue;
            const float l = clamp(1 - d * 0.7f + (-u-v) * 0.15f);
            s.g.set(x,y,FULL,palette[5 + level(l,5)]);
        }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const float t = us * 0.000001f;
    std::memcpy(s.g.cells, s.background, sizeof(s.background));
    Star stars[2]; positions(t, stars);
    for (int y = 0; y < 34; ++y) for (int x = 0; x < 96; ++x) {
        const float ax = x + 0.5f-stars[0].x, ay = (y+0.5f-stars[0].y)*2;
        const float bx = x + 0.5f-stars[1].x, by = (y+0.5f-stars[1].y)*2;
        const float a = 16 / (ax*ax+ay*ay+4), b = 7 / (bx*bx+by*by+3);
        if (a+b < 0.06f) continue;
        const float v = clamp(std::sqrt(a+b)*0.6f);
        s.g.set(x,y,v > 0.55f ? DARK : v > 0.35f ? MED : v > 0.22f ? LIGHT : DOT,
                (a*1.1f > b ? s.a : s.b)[int(std::fmin(6.0f,std::floor(v*9)))]);
    }
    const float dark = iscreen_scene_ink(DARK), med = iscreen_scene_ink(MED);
    for (int k = 140; k >= 1; --k) {
        Star past[2]; positions(t - (float(k)/140)*9*0.85f,past);
        const int lv = int(std::fmin(3.0f,std::floor((1-float(k)/140)*4)));
        for (int i = 0; i < 2; ++i) {
            const int x = int(std::floor(past[i].x)), y = int(std::floor(past[i].y));
            if (x < 0 || x >= 96 || y < 0 || y >= 34) continue;
            const float ink = s.g.cells[x+y*96].ink;
            if (ink != dark && (i == 1 || ink != med)) s.g.set(x,y,k%2 ? DOT : BULLET,(i ? tb : ta)[lv]);
        }
    }
    s.g.set(48,17,'+',0x5a6478);
    if (stars[0].z < stars[1].z) { disc(s,stars[0],2.1f,s.a); disc(s,stars[1],1.3f,s.b); }
    else { disc(s,stars[1],1.3f,s.b); disc(s,stars[0],2.1f,s.a); }
    s.g.finish(grid); return true;
}
} // namespace binary

namespace bounce {
constexpr double DT = 1.0/120, RB = 3.4;
constexpr uint32_t hues[6][4] = {
    {0x5a0e14,0xb8202e,0xff4a5a,0xffb0b8}, {0x5a3404,0xc87a0a,0xffb02a,0xffe4a8},
    {0x0e4a1e,0x1e9a3e,0x5ae07a,0xc8ffd4}, {0x0a2a6a,0x1a5ad0,0x4a9aff,0xc0e0ff},
    {0x3a1a6a,0x7a3ad0,0xb07aff,0xe8d8ff}, {0x0a4a4a,0x14a0a0,0x3ae0d8,0xc8fff8}};
struct Ball { double x,y,vx,vy,e,sq; Vec trail[14]; int count,head; };
struct State { Canvas<80,30> g; Ball balls[6]; int n; uint32_t bg[6], floor[3]; };
void restart(State &s) {
    uint32_t seed = 101;
    for (int i = 0; i < 6; ++i) {
        Ball &b = s.balls[i];
        b.x = 8+i*12+random(seed)*4; b.y = 3+random(seed)*8;
        b.vx = (random(seed)-0.5)*55; b.vy = -8-random(seed)*22;
        b.e = 0.9+random(seed)*0.06; b.sq = 0; b.count = b.head = 0;
    }
    s.n = 0;
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    const uint32_t bg[] = {0x0a0c18,0x101830,0x182444,0x22325a}, f[] = {0x1a1e2a,0x2a3042,0x3a4258};
    gradient(s.bg,6,bg); gradient(s.floor,3,f); restart(s);
}
void step(State &s) {
    for (Ball &b : s.balls) {
        b.vy += 48*DT; b.x += b.vx*DT; b.y += b.vy*DT; b.sq *= 0.9;
        constexpr double floorY = 27-RB/2;
        if (b.y > floorY) {
            b.y = floorY;
            if (b.vy > 0) { b.sq = std::fmin(1.0,b.vy/50); b.vy = -b.vy*b.e; b.vx *= 0.985; }
        }
        if (b.x < RB+1) { b.x = RB+1; b.vx = std::fabs(b.vx)*b.e; }
        if (b.x > 80-RB-2) { b.x = 80-RB-2; b.vx = -std::fabs(b.vx)*b.e; }
        if (std::fabs(b.vy) < 2 && b.y > floorY-0.05) b.vy = 0;
    }
    for (int i = 0; i < 6; ++i) for (int j = i+1; j < 6; ++j) {
        Ball &a = s.balls[i], &b = s.balls[j];
        const double dx = b.x-a.x, dy = (b.y-a.y)*2, d2 = dx*dx+dy*dy;
        if (d2 <= 0 || d2 >= RB*RB*4) continue;
        const double d = std::sqrt(d2), nx = dx/d, ny = dy/d;
        const double rel = (b.vx-a.vx)*nx+(b.vy-a.vy)*2*ny;
        if (rel < 0) {
            const double imp = -rel*0.95;
            a.vx -= imp*nx; a.vy -= imp*ny/2; b.vx += imp*nx; b.vy += imp*ny/2;
        }
        const double push = (RB*2-d)/2;
        a.x -= nx*push; a.y -= ny*push/2; b.x += nx*push; b.y += ny*push/2;
    }
    if (++s.n%3 == 0) for (Ball &b : s.balls) {
        b.trail[b.head] = {float(b.x),float(b.y)}; b.head = (b.head+1)%14; if (b.count < 14) ++b.count;
    }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const int want = int(std::floor(std::fmod(double(us)/1000000.0,10.0)/(1.0/120)));
    if (want < s.n) restart(s);
    while (s.n < want) step(s);
    for (int y = 0; y < 30; ++y) for (int x = 0; x < 80; ++x) {
        if (y >= 27) s.g.set(x,y,y == 27 ? UPPER : (x+y)%4 == 0 ? 0x259a : FULL,s.floor[y == 27 ? 2 : 0]);
        else s.g.set(x,y,(x+y*3)%7 == 0 ? DOT : LIGHT,s.bg[level(0.2f+float(y)/27*0.5f,6)]);
    }
    s.g.line(1,78,0,0x2500,s.floor[1]); s.g.line(1,78,27,0x2500,s.floor[1]);
    for (int y = 1; y < 27; ++y) { s.g.set(0,y,0x2502,s.floor[1]); s.g.set(79,y,0x2502,s.floor[1]); }
    s.g.set(0,0,0x250c,s.floor[1]); s.g.set(79,0,0x2510,s.floor[1]);
    s.g.set(0,27,0x2514,s.floor[1]); s.g.set(79,27,0x2518,s.floor[1]);
    for (int i = 0; i < 6; ++i) {
        const Ball &b = s.balls[i];
        for (int k = 0; k < b.count-2; ++k) {
            const Vec v = b.trail[(b.head-b.count+k+14)%14];
            s.g.set(v.x,v.y,k > 8 ? BULLET : DOT,hues[i][k > 8 ? 1 : 0]);
        }
        const int sw = round_js(RB*(1.4f-clamp((27-b.y)/27)*0.8f));
        for (int k = -sw; k <= sw; ++k) { const int x = round_js(b.x+k); if (x > 0 && x < 79) s.g.set(x,26,LOWER,0x05060a); }
    }
    for (int i = 0; i < 6; ++i) {
        const Ball &b = s.balls[i];
        const float rx = RB*(1+b.sq*0.35f), ry = RB/2*(1-b.sq*0.35f), cy = b.y+(RB/2-ry);
        for (int y = int(std::floor(cy-ry-1)); y <= cy+ry+1; ++y)
            for (int x = int(std::floor(b.x-rx-1)); x <= b.x+rx+1; ++x) {
                const float nx = (x+0.5f-b.x)/rx, ny = (y+0.5f-cy)/std::fmax(0.7f,ry), q = nx*nx+ny*ny;
                if (q > 1) continue;
                const float l = clamp(-nx*0.5f-ny*0.5f+std::sqrt(1-q)*0.7f);
                s.g.set(x,y,FULL,hues[i][l > 0.85f ? 3 : l > 0.45f ? 2 : l > 0.15f ? 1 : 0]);
            }
    }
    s.g.finish(grid); return true;
}
} // namespace bounce

namespace cradle {
struct State { Canvas<92,32> g; uint32_t bg[6], chrome[12], wood[5]; };
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    const uint32_t bg[] = {0x06070c,0x0c0f1a,0x141a2a,0x1c2438};
    const uint32_t chrome[] = {0x14161e,0x2e3444,0x5a6478,0x8e98ae,0xc4ccdc,0xeef2f8,0xffffff};
    const uint32_t wood[] = {0x2a1608,0x5a3414,0x8a5a2a,0xb07a40};
    gradient(s.bg,6,bg); gradient(s.chrome,12,chrome); gradient(s.wood,5,wood);
}
void ball(State &s, float bx, float by) {
    for (int y = int(std::floor(by-3.5f)); y <= by+3.5f; ++y)
        for (int x = int(std::floor(bx-6)); x <= bx+6; ++x) {
            const float nx = (x+0.5f-bx)/5, ny = (y+0.5f-by)/2.5f, q = nx*nx+ny*ny;
            if (q > 1) continue;
            const float nz = std::sqrt(1-q), d = -nx*0.5f-ny*0.6f+nz*0.62f;
            const float a = clamp(d), a2 = a*a, a4 = a2*a2, a8 = a4*a4, spec = a8*a8*a2;
            const float env = 0.25f+0.35f*clamp(-ny)+0.25f*nz;
            const float v = clamp(env*0.8f+d*0.3f+spec*0.9f);
            s.g.set(x,y,v > 0.3f ? FULL : DARK,s.chrome[level(v,12)]);
        }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const float t = us*0.000001f;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 92; ++x) {
        const float dx = (x-46)/2.5f, dy = float(y-12);
        const float v = clamp(0.3f+0.6f*std::exp(-std::sqrt(dx*dx+dy*dy)/12));
        s.g.set(x,y,v > 0.5f ? MED : LIGHT,s.bg[level(v,6)]);
    }
    const double swing = std::sin((double(us)/1000000.0/1.5)*6.2831853071795864769);
    const bool two = int(std::floor(t/6+0.75f))%2 == 1;
    double th[5] = {};
    if (swing > 0) { th[4] = 0.5f*swing; if (two) th[3] = 0.5f*swing; }
    else { th[0] = 0.5f*swing; if (two) th[1] = 0.5f*swing; }
    for (int y = 22; y < 32; ++y) for (int x = 2; x < 90; ++x)
        s.g.set(x,y,y == 22 ? LOWER : FULL,s.wood[y == 22 ? 3 : y <= 25 ? 25-y : 0]);
    for (int y = 2; y < 22; ++y) { s.g.set(4,y,0x2551,0x8a92a4); s.g.set(87,y,0x2551,0x8a92a4); }
    s.g.line(4,87,2,0x2550,0xc8ced8); s.g.set(4,2,0x2554,0xc8ced8); s.g.set(87,2,0x2557,0xc8ced8);
    for (int i = 0; i < 5; ++i) {
        const float sx = 46+(i-2)*10+std::sin(th[i])*30;
        s.g.line(round_js(sx-4),round_js(sx-4)+7,23,UPPER,0x1e1208);
    }
    for (int i = 0; i < 5; ++i) {
        const double px = 46+(i-2)*10, bx = px+std::sin(th[i])*30, by = 2+std::cos(th[i])*15;
        const int n = int(std::ceil(by-2)); const double slope = (bx-px)/n;
        for (int j = 1; j <= n; ++j) s.g.set(px+(bx-px)*(double(j)/n),2+j,
            std::fabs(slope) < 0.35f ? 0x2502 : slope > 0 ? 0x2572 : 0x2571,j > n/2.0f ? 0x8a92a6 : 0x5a6274);
        s.g.set(px,2,0x252c,0xc8ced8); ball(s,bx,by+2.5f);
    }
    s.g.finish(grid); return true;
}
} // namespace cradle

namespace pendulum {
struct State { Canvas<90,32> g; uint32_t bob[16], bg[4]; };
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    const uint32_t bg[] = {0x0a0c16,0x10142a,0x161c38,0x1e2646};
    const uint32_t bob[] = {0xff5a6a,0xff9a3a,0xffd23a,0x7ee787,0x3ad0c8,0x58a6ff,0xa07aff,0xff6ad0};
    gradient(s.bg,4,bg); gradient(s.bob,16,bob);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    const float t = (us%36000000U)*0.000001f;
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 90; ++x) {
        const float v = float(y)/32*0.8f+((x*7+y*13)%5 == 0 ? 0.15f : 0);
        s.g.set(x,y,(x+y)%2 ? LIGHT : ' ',s.bg[level(v,4)]);
    }
    s.g.line(4,85,3,0x2550,0x8a92a4); s.g.set(3,3,0x2554,0x8a92a4); s.g.set(86,3,0x2557,0x8a92a4);
    for (int y = 4; y < 30; ++y) { s.g.set(3,y,0x2551,0x3a3f4e); s.g.set(86,y,0x2551,0x3a3f4e); }
    s.g.line(1,88,30,UPPER,0x3a3f4e);
    struct Bob { float sx,bx,by,out; int i; } bobs[15];
    for (int i = 0; i < 15; ++i) {
        const float f = float(24+i)/36, ratio = 24.0f/(24+i), len = 22*ratio*ratio;
        const float th = 0.5f*std::cos(TAU*f*t), sx = 10+i*5.0f, out = len*std::sin(th);
        bobs[i] = {sx,sx+out*0.12f*(sx-45)/45,3+len*std::cos(th)*0.7648421873f+out*0.6442176872f,out,i};
        s.g.line(round_js(sx+out*0.1f)-1,round_js(sx+out*0.1f)+1,29,0x2581,out > 0 ? 0x262c40 : 0x1c2030);
    }
    for (const Bob &b : bobs) {
        const int n = int(std::ceil(b.by-3));
        for (int j = 1; j < n; ++j) s.g.set(b.sx+(b.bx-b.sx)*j/n,3+j,0x2502,j > n-3 ? 0x6a7490 : 0x3e465e);
        s.g.set(b.sx,3,0x252c,0xd0d6e2);
    }
    // Stable insertion sort reproduces JS's far-to-near sort with bounded work.
    for (int i = 1; i < 15; ++i) {
        const Bob b = bobs[i]; int j = i;
        while (j > 0 && bobs[j-1].out > b.out) { bobs[j] = bobs[j-1]; --j; }
        bobs[j] = b;
    }
    for (const Bob &b : bobs) {
        const int x = round_js(b.bx)-2, y = round_js(b.by-0.5f);
        const uint32_t c = s.bob[int(std::floor(float(b.i)/14*15))];
        s.g.set(x,y,LOWER,c); s.g.line(x+1,x+2,y,FULL,c); s.g.set(x+3,y,LOWER,c);
        s.g.set(x,y+1,UPPER,c); s.g.line(x+1,x+2,y+1,FULL,c); s.g.set(x+3,y+1,UPPER,c);
        s.g.set(x+1,y,LOWER,0xffffff);
    }
    char label[32]; std::snprintf(label,sizeof(label),"t = %4.1fs / 36s",double(t));
    s.g.text(68,31,label,0x8b949e); s.g.text(2,31,"pendulum wave · 15 bobs",0x5a6478);
    s.g.finish(grid); return true;
}
} // namespace pendulum

namespace orbital {
constexpr double DT = 1.0/600;
constexpr int NS = 3796, HISTORY = 1145; // max displayed lag: floor(520*.55)*4 = 1144
struct DVec { double x, y; };
struct Dynamics { DVec p[3], v[3], a[3]; };
struct State {
    Canvas<96,32> g;
    Dynamics d;
    Vec history[HISTORY][3]; // live Verlet positions, never precomputed frame data
    int n, head, cycle;
    uint32_t field[8], line[3], body[3][6];
};
void acceleration(Dynamics &d) {
    for (DVec &a : d.a) a = {0,0};
    for (int i = 0; i < 3; ++i) for (int j = i+1; j < 3; ++j) {
        const double dx = d.p[j].x-d.p[i].x, dy = d.p[j].y-d.p[i].y, r2 = dx*dx+dy*dy;
        const double inv = 1/(r2*std::sqrt(r2));
        d.a[i].x += dx*inv; d.a[i].y += dy*inv; d.a[j].x -= dx*inv; d.a[j].y -= dy*inv;
    }
}
void initial(Dynamics &d) {
    d.p[0] = {0.97000436,-0.24308753}; d.p[1] = {-0.97000436,0.24308753}; d.p[2] = {0,0};
    d.v[0] = d.v[1] = {0.93240737/2,0.86473146/2}; d.v[2] = {-0.93240737,-0.86473146};
    acceleration(d);
}
void step(Dynamics &d) {
    for (int i = 0; i < 3; ++i) {
        d.v[i].x += d.a[i].x*(DT/2); d.v[i].y += d.a[i].y*(DT/2);
        d.p[i].x += d.v[i].x*DT; d.p[i].y += d.v[i].y*DT;
    }
    acceleration(d);
    for (int i = 0; i < 3; ++i) { d.v[i].x += d.a[i].x*(DT/2); d.v[i].y += d.a[i].y*(DT/2); }
}
void push(State &s) {
    s.head = (s.head+1)%HISTORY;
    for (int i = 0; i < 3; ++i) s.history[s.head][i] = {float(s.d.p[i].x),float(s.d.p[i].y)};
}
void restart(State &s) {
    // Seed negative-time trails from the tail of a live-integrated period.
    // JS wraps its Float32 table at NS, rather than at the analytic period.
    initial(s.d); s.head = -1;
    for (int n = 0; n < NS; ++n) { if (n >= NS-1144) push(s); step(s.d); }
    initial(s.d); push(s); s.n = 0;
}
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    const uint32_t field[] = {0x05060e,0x0a0e22,0x121a3a,0x1c2a56,0x2a3e74};
    const uint32_t line[] = {0x1e2a52,0x3a5294,0x6a8ad0};
    const uint32_t body[3][4] = {{0x5a1a0a,0xc8501a,0xffa040,0xfff0c0},
        {0x0a2a5a,0x1a6ad0,0x5ab8ff,0xe0f6ff},{0x3a0a4a,0x9a2ab0,0xe070ff,0xffe0ff}};
    gradient(s.field,8,field); gradient(s.line,3,line);
    for (int i = 0; i < 3; ++i) gradient(s.body[i],6,body[i]);
    restart(s); s.cycle = 0;
}
Vec screen(Vec p) { return {48+p.x*36,16-p.y*25.2f}; }
bool render(void *p, uint32_t us, uint8_t *grid) {
    State &s = *static_cast<State *>(p);
    // Keep only the frame clock in double: rounding float DT can select the
    // preceding step at exact frame boundaries (e.g. t=1s). Hot loops stay float.
    const double time = (double(us)/1000000.0)*0.75;
    const double local = std::fmod(time,6.32591398);
    const float lt = float(local);
    const int cycle = int(std::floor(time/6.32591398)), want = int(std::floor(local/(1.0/600)));
    if (cycle != s.cycle || want < s.n) { restart(s); s.cycle = cycle; }
    while (s.n < want) { step(s.d); push(s); ++s.n; }
    for (int y = 0; y < 32; ++y) for (int x = 0; x < 96; ++x) {
        const float wx = (x+0.5f-48)/36, wy = -(y+0.5f-16)/25.2f;
        float phi = 0;
        for (int i = 0; i < 3; ++i) {
            const float dx = wx-float(s.d.p[i].x), dy = wy-float(s.d.p[i].y);
            phi += 1/std::sqrt(dx*dx+dy*dy+0.004f);
        }
        const float lv = std::log(phi), c = std::fmod(lv*4,1.0f), v = clamp((lv-0.6f)*0.38f);
        if (c < 0.12f && v > 0.1f) s.g.set(x,y,DOT,s.line[level(v,3)]);
        else s.g.set(x,y,v > 0.62f ? DARK : v > 0.3f ? MED : LIGHT,s.field[level(v,8)]);
    }
    for (int i = 0; i < 3; ++i) for (int lag = 286; lag >= 1; --lag) {
        const float f = float(lag)/520;
        const Vec v = screen(s.history[(s.head-lag*4+HISTORY)%HISTORY][i]);
        s.g.set(v.x,v.y,f < 0.08f ? FULL : f < 0.2f ? DARK : f < 0.38f ? MED : LIGHT,
                s.body[i][4-int(std::floor(f*9)) < 0 ? 0 : 4-int(std::floor(f*9))]);
    }
    for (int i = 0; i < 3; ++i) {
        const Vec v = screen({float(s.d.p[i].x),float(s.d.p[i].y)}); const int x = round_js(v.x), y = round_js(v.y);
        s.g.set(x-2,y,0x2590,s.body[i][4]); s.g.line(x-1,x+1,y,FULL,s.body[i][4]); s.g.set(x+2,y,0x258c,s.body[i][4]);
        s.g.set(x-1,y-1,LOWER,s.body[i][3]); s.g.set(x,y-1,FULL,s.body[i][3]); s.g.set(x+1,y-1,LOWER,s.body[i][3]);
        s.g.set(x-1,y+1,UPPER,s.body[i][3]); s.g.set(x,y+1,FULL,s.body[i][3]); s.g.set(x+1,y+1,UPPER,s.body[i][3]);
        s.g.set(x,y,FULL,s.body[i][5]);
    }
    char label[64]; std::snprintf(label,sizeof(label),"figure-eight · T = 6.326 · t = %.2f",double(lt));
    s.g.text(2,31,label,0x5a6478); s.g.finish(grid); return true;
}
} // namespace orbital
} // namespace physics

extern "C" const iscreen_scene_program_t iscreen_scene_binary_stars =
    {"binary-stars", sizeof(physics::binary::State), physics::binary::reset, physics::binary::render};
extern "C" const iscreen_scene_program_t iscreen_scene_bouncing_balls =
    {"bouncing-balls", sizeof(physics::bounce::State), physics::bounce::reset, physics::bounce::render};
extern "C" const iscreen_scene_program_t iscreen_scene_newtons_cradle =
    {"newtons-cradle", sizeof(physics::cradle::State), physics::cradle::reset, physics::cradle::render};
extern "C" const iscreen_scene_program_t iscreen_scene_orbital_gravity =
    {"orbital-gravity", sizeof(physics::orbital::State), physics::orbital::reset, physics::orbital::render};
extern "C" const iscreen_scene_program_t iscreen_scene_pendulum_wave =
    {"pendulum-wave", sizeof(physics::pendulum::State), physics::pendulum::reset, physics::pendulum::render};
