/* Native port of Studio library/pieces/earth-rotating.js.
 * Duration: 18000 ms (main_cycle); time is continuous, without loop wrapping.
 * Static geometry/background are cached at reset, hot noise uses the T5AI
 * single-precision FPU. All storage belongs to the caller; no allocation.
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

namespace earth_native_collection {
constexpr int W = 96, H = 40, N = W * H;
constexpr double TAU = 6.28318530717958647692;
constexpr uint32_t LIGHT = 0x2591, MEDIUM = 0x2592, DARK = 0x2593, FULL = 0x2588;
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) * (1.0f / 4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x - ix, v = y - iy;
    u *= u * (3 - 2 * u); v *= v * (3 - 2 * v);
    return lerp(lerp(hash(ix, iy, seed), hash(ix + 1, iy, seed), u),
                lerp(hash(ix, iy + 1, seed), hash(ix + 1, iy + 1, seed), u), v);
}
float fbm(float x, float y, int octaves, int seed) {
    float sum = 0, amp = .5f, norm = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(x, y, seed + i * 17);
        norm += amp; amp *= .5f; x *= 2; y *= 2;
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
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / (n - 1) * (count - 1);
        const int j = int(std::fmin(double(count - 2), std::floor(t)));
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            out[i] |= uint32_t(std::floor(a + (b - a) * (t - j) + .5)) << shift;
        }
    }
}
int index(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
struct Star { int cell; double phase, brightness; };
struct Surface { float ax, ay, nz, lum; uint16_t cell; };
struct State {
    iscreen_scene_cell_t cells[N];
    uint8_t base_color[N], base_medium[N];
    Surface surface[1900];
    Star stars[140];
    uint32_t pal[53];
    uint16_t glyph[N];
    int count;
};
void put(State &s, int cell, uint32_t glyph, int color) {
    s.cells[cell] = {s.pal[color], iscreen_scene_ink(glyph)};
    s.glyph[cell] = uint16_t(glyph);
}
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr);
    std::memset(&s, 0, sizeof(s));
    const uint32_t bg[] = {0x020308,0x060a1c,0x0c1230,0x141a40};
    const uint32_t sea[] = {0x041030,0x0a2a6a,0x1450a8,0x2a7ad0,0x62a8ec};
    const uint32_t land[] = {0x0c2a10,0x1e5a22,0x3a8a34,0x6aac48,0xa8c870};
    const uint32_t sand[] = {0x4a3418,0x9a7840,0xd8b878,0xf0dca8};
    const uint32_t cloud[] = {0x6a7890,0xb8c4d4,0xffffff};
    const uint32_t atmo[] = {0x0a2a6a,0x2a6ad8,0x7ab8ff};
    gradient(s.pal,6,bg,4); s.pal[6]=0x8090d0; s.pal[7]=0xffffff;
    gradient(s.pal+8,8,sea,5); gradient(s.pal+16,8,land,5);
    gradient(s.pal+24,5,sand,4);
    s.pal[29]=0xa8b8cc; s.pal[30]=0xe4ecf6; s.pal[31]=0xffffff;
    gradient(s.pal+32,4,cloud,3);
    s.pal[36]=0x070c1e; s.pal[37]=0x0e1a3a; s.pal[38]=0x16261c;
    s.pal[39]=0xc08a30; s.pal[40]=0xffd270;
    s.pal[41]=0x5a2a1a; s.pal[42]=0xc8642a;
    gradient(s.pal+43,4,atmo,3);
    Random r{23};
    for (Star &star : s.stars) {
        const int x=int(r.next()*W), y=int(r.next()*H);
        star.cell=x+y*W; star.phase=r.next()*TAU; star.brightness=r.next();
    }
    const double len=std::sqrt(.78*.78+.25*.25+.58*.58);
    const double lx=-.78/len, ly=-.25/len, lz=.58/len;
    const double ct=std::cos(.41), st=std::sin(.41);
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const int i=x+y*W;
        const double dx=x+.5-W/2, dy=(y+.5-H/2)*2, d=std::hypot(dx,dy)/34;
        if (d<1) {
            const double nx=dx/34, ny=dy/34, nz=std::sqrt(1-d*d);
            s.surface[s.count++]={float(nx*ct+ny*st),float(-nx*st+ny*ct),float(nz),
                                  float(nx*lx+ny*ly+nz*lz),uint16_t(i)};
        }
        const float v=clamp(fbm(x*.04f,y*.09f,3,12)*.8f-.1f);
        s.base_color[i]=uint8_t(index(v*6,5)); s.base_medium[i]=v>.45f;
        if (d>=1) {
            const double glow=d<1.09?(1.09-d)/.09:0;
            const double lit=std::fmax(0.0,std::fmin(1.0,.4+(dx*lx+dy*ly)/(34*d)*.8));
            if (glow>0 && lit>.15) {
                s.base_color[i]=uint8_t(43+int(std::fmin(3.0,std::floor(glow*lit*4))));
                s.base_medium[i]=glow>.5;
            }
        }
    }
}
bool render(void *ptr, uint32_t us, uint8_t *out) {
    State &s=*static_cast<State *>(ptr);
    const double t=double(us)/1000000;
    const float cs=float(std::cos(t*.35)), ss=float(std::sin(t*.35));
    for (int i=0;i<N;++i) put(s,i,s.base_medium[i]?MEDIUM:LIGHT,s.base_color[i]);
    for (int j=0;j<s.count;++j) {
        const Surface &p=s.surface[j];
        const float bx=p.ax*cs+p.nz*ss, bz=-p.ax*ss+p.nz*cs, by=p.ay;
        const float h=.5f*(fbm(bx*1.3f+bz*.6f+5,by*1.6f+2,4,1)+
                            fbm(bz*1.3f-bx*.6f+9,by*1.6f-bx*.4f,4,2));
        const bool land=h>.53f;
        const float lat=std::fabs(by);
        const bool ice=lat>.86f || (lat>.74f && land);
        if (p.lum<-.06f) {
            if (land && !ice && fbm(bx*9,by*9+bz*9,2,7)>.6f)
                put(s,p.cell,p.lum<-.25f?0x2022:0xb7,39+(h>.6f));
            else put(s,p.cell,land?MEDIUM:LIGHT,land?38:37);
            continue;
        }
        const float shade=clamp(p.lum*1.15f+.12f);
        if (p.lum<.08f) { put(s,p.cell,MEDIUM,41+(p.lum>.01f)); continue; }
        const float cloud=clamp((fbm(bx*2.2f-bz*.7f+float(t*.04),by*3.2f+bz*.9f,3,4)-.55f)*4);
        if (cloud>.35f) put(s,p.cell,cloud>.75f?FULL:DARK,32+index(shade*cloud*4.4f,3));
        else if (ice) put(s,p.cell,FULL,29+index(shade*3,2));
        else if (land && lat<.5f && fbm(bx*2+3,bz*2+by,2,3)>.55f)
            put(s,p.cell,FULL,24+index(shade*5,4));
        else if (land) put(s,p.cell,FULL,16+index(shade*(.6f+h)*7,7));
        else {
            const float spec=std::pow(clamp(p.lum),10.0f);
            put(s,p.cell,spec>.5f?DARK:FULL,8+index(shade*6+spec*3,7));
        }
    }
    for (const Star &star:s.stars) {
        if (s.glyph[star.cell]!=LIGHT) continue;
        const double tw=.5+.5*std::sin(t*(1+star.brightness*2)+star.phase);
        put(s,star.cell,star.brightness>.85 && tw>.5?'+':tw>.35?0xb7:'.',6+(star.brightness>.5));
    }
    static const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0};
    iscreen_scene_halftone(s.cells,&tone,out);
    return true;
}
static_assert(sizeof(State)<=88*1024,"earth caller-owned state budget");
}
extern "C" const iscreen_scene_program_t iscreen_scene_earth_rotating = {
    "earth-rotating",sizeof(earth_native_collection::State),
    earth_native_collection::reset,earth_native_collection::render};
