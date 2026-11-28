/*
 * Native ports of Studio library/pieces/{comet,eclipse,starfield-warp}.js
 * Source SHA-256 (in the same order):
 * comet: 5b8e0cbfd40fc0f54ab86534d9e3510c79dc07a3009dd3d72b9f3e9f153a1081
 * eclipse: 5fa202ba4154e73cf1d19c5bfa651c40cb5bb1046fbcdd4e1d35e1ed715c015f
 * starfield-warp: d2794f7c0a55b4f9afae32b0692d7a51d22ed7e3df69f35c6d46e0a937f40ee5
 * kit.js: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Includes required library/lib/kit.js helpers. Source grids, palettes, seeds,
 * periods, layer order and procedural detail are retained. Hot arithmetic is
 * float for the T5AI FPU; static Float32Array fields retain float storage.
 * No runtime allocation, JavaScript, or stored animation frames.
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

namespace orbital {
constexpr float PI = 3.14159265358979323846f, TAU = 2 * PI;
constexpr uint32_t SHADE[] = {0x2591, 0x2592, 0x2593, 0x2588};
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
float smooth(float v) { return v * v * (3 - 2 * v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
int index(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
int roundjs(float v) { return int(std::floor(v + 0.5f)); }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) * (1.0f / 4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    const float u = smooth(x - ix), v = smooth(y - iy);
    return lerp(lerp(hash(ix, iy, seed), hash(ix + 1, iy, seed), u),
                lerp(hash(ix, iy + 1, seed), hash(ix + 1, iy + 1, seed), u), v);
}
float fbm(float x, float y, int octaves = 4, int seed = 0) {
    float sum = 0, amp = 0.5f, norm = 0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(x, y, seed + i * 17);
        norm += amp; amp *= 0.5f; x *= 2; y *= 2;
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
struct Star { int x, y; float phase, brightness; };
void stars(Star *out, int n, int w, int h, Random &r, bool brightness = true) {
    for (int i = 0; i < n; ++i) {
        out[i].x = int(r.next() * w); out[i].y = int(r.next() * h);
        out[i].phase = float(r.next() * 6.283185307179586);
        out[i].brightness = brightness ? float(r.next()) : 0;
    }
}
// Gradient rounding uses JS's double arithmetic and Math.round at reset only.
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / (n - 1) * (count - 1);
        const int j = int(std::fmin(double(count - 2), std::floor(t)));
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            out[i] |= uint32_t(std::floor(a + (b - a) * (t - j) + 0.5)) << shift;
        }
    }
}
template<int W, int H> struct Grid {
    iscreen_scene_cell_t cells[W * H];
    void put(float xx, float yy, uint32_t glyph, uint32_t rgb) {
        const int x = int(std::floor(xx)), y = int(std::floor(yy));
        if (x >= 0 && y >= 0 && x < W && y < H) cells[x + y * W] = {rgb, iscreen_scene_ink(glyph)};
    }
    void line(float ax, float ay, float bx, float by, uint32_t glyph, uint32_t rgb) {
        int x = roundjs(ax), y = roundjs(ay);
        const int endx = roundjs(bx), endy = roundjs(by);
        const int dx = std::abs(endx - x), dy = -std::abs(endy - y);
        const int sx = x < endx ? 1 : -1, sy = y < endy ? 1 : -1;
        int error = dx + dy;
        for (int n = 0; n < 4000; ++n) {
            put(float(x), float(y), glyph, rgb);
            if (x == endx && y == endy) break;
            const int e2 = error * 2;
            if (e2 >= dy) { error += dy; x += sx; }
            if (e2 <= dx) { error += dx; y += sy; }
        }
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
};

namespace comet {
constexpr int W = 100, H = 36;
struct State {
    Grid<W, H> g;
    iscreen_scene_cell_t sky[W * H];
    Star stars[170];
    int hills[W], trees[14][2];
    uint32_t pal[49];
};
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr);
    std::memset(&s, 0, sizeof(s));
    const uint32_t sky[] = {0x03050f,0x081030,0x101c4a,0x1c2a62,0x2c3a74};
    const uint32_t milk[] = {0x1c2050,0x383c78,0x6066a0};
    const uint32_t dust[] = {0x2a2a44,0x6a5a5a,0xb0906a,0xe8c890,0xfff0c8,0xffffff};
    const uint32_t ion[] = {0x10285a,0x2050a8,0x4a8ae0,0x8ac8ff,0xd8f0ff};
    gradient(s.pal,10,sky,5); gradient(s.pal+10,4,milk,3);
    s.pal[14]=0x8a98d8; s.pal[15]=0xffffff;
    gradient(s.pal+16,12,dust,6); gradient(s.pal+28,8,ion,5);
    s.pal[36]=0x04050a; s.pal[37]=0x0a0d18; s.pal[38]=0x151c30;
    Random r{53}; orbital::stars(s.stars,170,W,H,r);
    for (int x=0;x<W;++x) s.hills[x]=roundjs(H-3-4*fbm(x*.045f,1,3,3));
    for (auto &tree:s.trees) { tree[0]=int(r.next()*W); tree[1]=2+int(r.next()*3); }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float base=fbm(x*.04f,y*.1f,3,2), band=(y-6-x*.18f)/5;
        const float milkv=std::exp(-band*band)*fbm(x*.09f,y*.2f,4,7);
        const float v=clamp(base*.55f+float(y)/H*.35f-.05f);
        s.g.put(x,y,v>.45f?0x2592:0x2591,s.pal[index(v*10,9)]);
        if (milkv>.32f) s.g.put(x,y,milkv>.5f?0x2592:0x2591,s.pal[10+index((milkv-.3f)*8,3)]);
    }
    std::memcpy(s.sky,s.g.cells,sizeof(s.sky));
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    std::memcpy(s.g.cells,s.sky,sizeof(s.sky));
    const float f=std::fmod(t,16.0f)/16, hx=W+6-f*(W+82), hy=21-f*6-std::sin(f*PI)*3;
    for (const Star &star:s.stars) {
        const float b=star.brightness, tw=.5f+.5f*std::sin(t*(1+b*3)+star.phase);
        if (tw>.25f) s.g.put(star.x,star.y,b>.88f&&tw>.6f?'+':b>.5f?0xb7:'.',s.pal[b>.6f?15:14]);
    }
    const int x0=int(std::fmax(0.0f,std::floor(hx-6)));
    for (int y=0;y<H;++y) for (int x=x0;x<W;++x) {
        const float dx=x+.5f-hx, dy=(y+.5f-hy)*2;
        const float along=dx*.94f-dy*.34f, p=dx*.34f+dy*.94f;
        const float coma=std::exp(-std::hypot(dx,dy)/3.2f)*1.8f;
        float dust=0,ion=0;
        if (along>-1) {
            const float sp=std::fmax(0.0f,along), pc=p-.006f*sp*sp, w=1.8f+sp*.26f;
            const float streak=fbm(sp*.05f-t*.4f,pc/w*2.5f,3,4), q=pc/w;
            dust=std::exp(-q*q)*std::exp(-sp/42)*(.6f+.9f*streak);
            const float wi=.9f+sp*.06f, knot=fbm(sp*.12f-t*1.6f,p*.6f,2,9), qi=(p+1.2f)/wi;
            ion=std::exp(-qi*qi)*std::exp(-sp/40)*(.4f+.9f*knot);
        }
        const float intensity=std::fmax(coma,dust);
        if (intensity>.1f&&intensity>=ion*.8f) s.g.put(x,y,SHADE[index(intensity*4,3)],s.pal[16+index(intensity*11,11)]);
        else if (ion>.14f) s.g.put(x,y,SHADE[index(ion*3.6f,3)],s.pal[28+index(ion*9,7)]);
    }
    if (hx>-2&&hx<W+2) s.g.put(hx,hy,0x25cf,s.pal[27]);
    for (int x=0;x<W;++x) for (int y=s.hills[x];y<H;++y)
        s.g.put(x,y,y==s.hills[x]?0x2584:0x2588,s.pal[y==s.hills[x]?38:37]);
    for (const auto &tree:s.trees) for (int k=0;k<=tree[1];++k) {
        const int y=s.hills[tree[0]]-k;
        s.g.put(tree[0],y,k==tree[1]?0x25b2:0x2588,s.pal[36]);
        if (k<tree[1]-1) { s.g.put(tree[0]-1,y,0x259f,s.pal[36]); s.g.put(tree[0]+1,y,0x2599,s.pal[36]); }
    }
    s.g.finish(out); return true;
}
}

namespace eclipse {
constexpr int W=96,H=38;
struct Geometry { float radius, glow, radial, halo, ray_x, ray_y; };
struct State {
    Grid<W,H> g;
    Geometry geometry[W*H];
    Star stars[70];
    int land[W];
    uint32_t pal[50];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); std::memset(&s,0,sizeof(s));
    const uint32_t sky[]={0x03050e,0x0a1230,0x16285a,0x24488a,0x3a6ab8,0x5a8ad8,0x86b0ee};
    const uint32_t hor[]={0x1a1a3a,0x6a3a4a,0xc86a3a,0xf0a050};
    const uint32_t sun[]={0xffb040,0xffd878,0xfff0c0,0xffffff};
    const uint32_t corona[]={0x1a2048,0x4a5a98,0x9aa8d8,0xdfe6ff,0xffffff};
    gradient(s.pal,14,sky,7); gradient(s.pal+14,6,hor,4);
    gradient(s.pal+20,6,sun,4); gradient(s.pal+26,10,corona,5);
    const uint32_t rest[]={0xc8304a,0xff6a7a,0x020204,0x08080e,0x020308,0x060914,0x0c1222,0xc0caff};
    std::memcpy(s.pal+36,rest,sizeof(rest));
    Random r{61}; orbital::stars(s.stars,70,W,28,r,false);
    for (int x=0;x<W;++x) s.land[x]=roundjs(H-3-7*fbm(x*.07f,2,3,8));
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float dx=x+.5f-W/2,dy=(y+.5f-15)*2;
        const float rs=std::hypot(dx,dy);
        s.geometry[x+y*W]={rs,std::exp(-rs/22),std::pow(12/rs,2.6f),
                          std::exp(-(rs-12)/1.6f)*.5f,dx/rs*3.2f+7,dy/rs*3.2f};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    const float u=1-2*(std::fmod(t,16.0f)/16), off=34*(u<0?-1:u>0?1:0)*std::pow(std::abs(u),1.7f);
    const float mx=W/2+off,my=15+off*.06f,cover=clamp(1-std::abs(off)/25.4f);
    const float dark=std::pow(smooth(clamp((cover-.45f)/.55f)),1.4f);
    const bool total=std::abs(off)<1.4f;
    const float corona=smooth(clamp((cover-.9f)/.1f))*(total?1.0f:.4f);
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const Geometry &g=s.geometry[x+y*W];
        const float rs=g.radius;
        const float moon_dx=x+.5f-mx,moon_dy=(y+.5f-my)*2;
        const float rm2=moon_dx*moon_dx+moon_dy*moon_dy;
        const bool outside_moon=rm2>=13.4f*13.4f;
        const float day=clamp(.62f+float(y)/H*.35f-dark*.68f+g.glow*.25f*(1-dark));
        const float n=fbm(x*.05f+t*.03f,y*.15f,3,4),v=clamp(day+(n-.5f)*.12f);
        s.g.put(x,y,v>.32f?0x2593:v>.16f?0x2592:0x2591,s.pal[index(v*14,13)]);
        if (dark>.4f&&y>H-12) {
            const float hz=clamp(float(y-(H-12))/9)*dark;
            if (hz>.25f) s.g.put(x,y,hz>.6f?0x2593:0x2592,s.pal[14+index(hz*6,5)]);
        }
        if (rs>12*.95f&&outside_moon&&corona*(g.radial*2.81f+g.halo)>.1f) {
            const float str=fbm(g.ray_x,g.ray_y+t*.05f,3,11),ray=std::pow(str,1.6f)*2.2f;
            const float intensity=corona*(g.radial*(.6f+ray)+g.halo);
            if (intensity>.1f) s.g.put(x,y,SHADE[index(intensity*4,3)],s.pal[26+index(intensity*10,9)]);
        }
        if (rs<12&&outside_moon) {
            const float limb=std::sqrt(1-(rs/12)*(rs/12)),sun=clamp(.35f+limb*.7f);
            s.g.put(x,y,0x2588,s.pal[20+index(std::floor(sun*6)+(cover>.92f&&rm2<14.6f*14.6f?2:0),5)]);
        }
        if (!outside_moon&&(rs<12.3f||dark>.5f)) {
            s.g.put(x,y,0x2588,s.pal[rm2>12.4f*12.4f?39:38]);
            if (total&&rs>11.4f&&rs<13.2f&&rm2>12.1f*12.1f&&
                fbm((x+.5f-W/2)/rs*5,(y+.5f-15)*2/rs*5,2,13)>.6f)
                s.g.put(x,y,0x2593,s.pal[37]);
        }
    }
    if (cover>.94f&&!total) {
        const float a=std::atan2(15-my,W/2-mx),fx=W/2+std::cos(a)*12,fy=15+std::sin(a)*6;
        for (int k=-6;k<=6;++k) {
            const float b=1-std::abs(k)/7.0f;
            s.g.put(fx+k,fy,b>.6f?0x2588:0x2500,s.pal[20+index(b*6,5)]);
            if (std::abs(k)<3) s.g.put(fx,fy+k,0x2502,s.pal[24]);
        }
        s.g.put(fx,fy,0x25cf,s.pal[25]);
    }
    if (dark>.55f) for (const Star &star:s.stars) {
        if (std::sin(t*1.5f+star.phase)<0||s.g.cells[star.x+star.y*W].ink==iscreen_scene_ink(0x2588)) continue;
        if (std::hypot(float(star.x-W/2),float((star.y-15)*2))<28.8f) continue;
        s.g.put(star.x,star.y,0xb7,s.pal[43]);
    }
    for (int x=0;x<W;++x) for (int y=s.land[x];y<H;++y)
        s.g.put(x,y,y==s.land[x]?0x2584:0x2588,s.pal[40+(y==s.land[x]?2-roundjs(dark):roundjs(1-dark))]);
    s.g.finish(out); return true;
}
}

namespace warp {
constexpr int W=96,H=36;
struct Star { float x,y,z,speed; };
struct Geometry { float d,nx,ny,glow; };
struct State { Grid<W,H> g; Star stars[420]; Geometry geometry[W*H]; uint32_t pal[22]; };
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); std::memset(&s,0,sizeof(s));
    const uint32_t bg[]={0x03030c,0x0a0a26,0x16124a,0x2a1a6a,0x40248a,0x5a3aa8};
    const uint32_t star[]={0x2a3a8a,0x4a6ad0,0x8aa8ff,0xc8d8ff,0xffffff};
    const uint32_t core[]={0x8a6ad8,0xc8b8ff,0xffffff};
    gradient(s.pal,10,bg,6); gradient(s.pal+10,8,star,5); gradient(s.pal+18,4,core,3);
    Random r{41};
    for (Star &star:s.stars) {
        const double a=r.next()*6.283185307179586,d=.08+std::sqrt(r.next())*1.2;
        star.x=float(std::cos(a)*d); star.y=float(std::sin(a)*d);
        star.z=float(r.next()); star.speed=float(.7+r.next()*.6);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float dx=(x+.5f-W/2)/W,dy=(y+.5f-H/2)*2/W,rad=std::hypot(dx,dy),d=rad+.02f;
        s.geometry[x+y*W]={d,dx/rad*3+10,dy/rad*3+.5f/d,std::exp(-d*9)*.9f};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const Geometry &p=s.geometry[x+y*W];
        const float n=fbm(p.nx,p.ny-t*2.2f,3,5),v=clamp(.12f+n*.7f*clamp(p.d*3.2f)+p.glow);
        if (p.d<.06f) s.g.put(x,y,0x2588,s.pal[18+index((.06f-p.d)*60,3)]);
        else s.g.put(x,y,v>.62f?0x2593:v>.36f?0x2592:0x2591,s.pal[index(v*10,9)]);
    }
    constexpr uint32_t glyph[]={0x2500,0x2572,0x2502,0x2571};
    for (const Star &star:s.stars) {
        const float phase=star.z-t*.32f*star.speed;
        const float z=.05f+(phase-std::floor(phase))*1.4f,zback=z+.05f+.1f*(1-z/1.45f);
        const float x1=W/2+star.x/z*(W*.22f),y1=H/2+star.y/z*(W*.22f)*.5f;
        const float x0=W/2+star.x/zback*(W*.22f),y0=H/2+star.y/zback*(W*.22f)*.5f;
        if (x1<-20||x1>W+20||y1<-20||y1>H+20) continue;
        const float b=clamp(1.3f-z*.85f); const uint32_t col=s.pal[10+index(b*8,7)];
        const int orientation=roundjs((std::atan2((y1-y0)*2,x1-x0)+PI)/PI*4)%4;
        if (b>.35f) s.g.line(x0,y0,x1,y1,glyph[orientation],col);
        s.g.put(x1,y1,b>.85f?0x25cf:b>.55f?0x2022:0xb7,col);
    }
    s.g.finish(out); return true;
}
}
// Caller-owned storage only, bounded independently of elapsed time.
static_assert(sizeof(comet::State)<=72*1024,"comet state budget");
static_assert(sizeof(eclipse::State)<=128*1024,"eclipse state budget with cached corona geometry");
static_assert(sizeof(warp::State)<=96*1024,"warp state budget");
}
extern "C" const iscreen_scene_program_t iscreen_scene_comet = {
    "comet",sizeof(orbital::comet::State),orbital::comet::reset,orbital::comet::render};
extern "C" const iscreen_scene_program_t iscreen_scene_eclipse = {
    "eclipse",sizeof(orbital::eclipse::State),orbital::eclipse::reset,orbital::eclipse::render};
extern "C" const iscreen_scene_program_t iscreen_scene_starfield_warp = {
    "starfield-warp",sizeof(orbital::warp::State),orbital::warp::reset,orbital::warp::render};
