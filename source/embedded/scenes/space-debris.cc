/*
 * Native ports of Studio library/pieces/{meteor-shower,asteroid-belt}.js.
 * Source SHA-256:
 * meteor-shower: 8eb6630552fb6761de07d6c19a8dd59d39d51548f78e5e23359edb39a11722af
 * asteroid-belt: 641587e4de352d5302daf43f05743ac5b5826fed3e494d3f18ddc2bd89ca0309
 * kit.js: 9be4b34a3dfe3537e9a22ab812329885c979676e7f7a35099dc80bb137cee245
 * Seeded schedules, palettes, source grids and layer order are preserved.
 * Static procedural backgrounds are computed at reset; no stored frame data,
 * allocation or mutable global caches. Time and seeded parameters use double;
 * hot noise and rock raster arithmetic use float for the T5AI FPU.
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

namespace space_debris {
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
// JS's positive modulo, retaining the full timestamp before raster conversion.
double wrap(double v, double span) { return std::fmod(std::fmod(v, span) + span, span); }
int roundjs(double v) { return int(std::floor(v + .5)); }
int index(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
template<int W, int H> struct Grid {
    iscreen_scene_cell_t cells[W * H];
    // Keep the actual glyph for source tests (hill occlusion / star eligibility).
    uint16_t glyph[W * H];
    void put(int x, int y, uint32_t ch, uint32_t rgb) {
        if (x < 0 || y < 0 || x >= W || y >= H) return;
        const int i = x + y * W;
        cells[i] = {rgb, iscreen_scene_ink(ch)}; glyph[i] = uint16_t(ch);
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
};

namespace meteor {
constexpr int W = 104, H = 36, HOR = 25, LAKE = 27;
struct Meteor { double t0, dx, dy, d0, length, duration, brightness; };
struct State {
    Grid<W, H> g, base;
    Meteor meteors[26];
    uint32_t pal[33];
};
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr); std::memset(&s, 0, sizeof(s));
    const uint32_t sky[] = {0x02030c,0x060a22,0x0c1438,0x1a1c4c,0x33255a,0x5a3266,0x8a4a6a};
    const uint32_t milk[] = {0x141a40,0x2a3060,0x4a4c80,0x7a74a8};
    const uint32_t met[] = {0x2a3a7a,0x4a6ad0,0x8ab4ff,0xd0e4ff,0xffffff};
    const uint32_t hill[] = {0x020208,0x0a0a1e,0x141430};
    const uint32_t lake[] = {0x05060f,0x120f2e,0x2a1a44};
    gradient(s.pal,12,sky,7); gradient(s.pal+12,4,milk,4);
    s.pal[16]=0x7a84b4; s.pal[17]=0xc8d0f4; s.pal[18]=0xffffff;
    gradient(s.pal+19,8,met,5); gradient(s.pal+27,3,hill,3); gradient(s.pal+30,3,lake,3);
    float hills[W];
    for (int x=0;x<W;++x) {
        const float q=(x-24)/9.0f;
        hills[x]=HOR+1.5f-9*fbm(x*.045f,.5f,4,6)-6*std::exp(-q*q);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        uint32_t ch=LIGHT; int co;
        if (y<LAKE) {
            const float v=clamp(float(y)/(HOR+1)); co=index(v*12,11);
            if (v>.55f) ch=MEDIUM;
            const float q=(y-(x*.32f-4))/5.5f;
            const float band=std::exp(-q*q)*fbm(x*.08f,y*.2f,4,2);
            if (band>.36f) { ch=band>.45f?DARK:MEDIUM; co=12+index((band-.34f)*14,3); }
            if (y>=hills[x]) { ch=FULL; co=27+(y>hills[x]+3?0:1); }
        } else {
            // At depth 1/3, the JS expression yields exactly 2. Single
            // precision rounds just below 2 and changes the entire lake row.
            const double v=double(y-LAKE)/(H-LAKE);
            ch=v>.5?MEDIUM:LIGHT; co=30+int(std::fmin(2.0,std::floor((1-v)*3)));
        }
        s.base.put(x,y,ch,s.pal[co]);
    }
    Random r{21};
    for (int i=0;i<150;++i) {
        const int x=int(r.next()*W), y=int(r.next()*HOR);
        // The second random brightness draw is conditional in the original.
        const int b=r.next()<.12?2:r.next()<.4?1:0;
        if (y<hills[x]-1) s.base.put(x,y,b==2?'+':b?0x2022:0xb7,s.pal[16+b]);
    }
    for (int i=0;i<26;++i) {
        Meteor &m=s.meteors[i];
        m.t0=double(i)/26*8+r.next()*.4;
        const double dir=.35+r.next()*.9;
        m.dx=-std::cos(dir)*2; m.dy=std::sin(dir);
        m.d0=6+r.next()*26; m.length=14+r.next()*26;
        m.duration=.5+r.next()*.5; m.brightness=.6+r.next()*.4;
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const double t=double(us)/1000000;
    std::memcpy(&s.g,&s.base,sizeof(s.g));
    for (const Meteor &m:s.meteors) {
        const double age=wrap(t-m.t0,8);
        if (age>m.duration+.5) continue;
        const double p=std::fmin(1.0,age/m.duration), fade=age>m.duration?1-(age-m.duration)/.5:1;
        const double head=m.d0+p*m.length,tail=std::fmax(m.d0,head-18*(.4+p));
        // Double stepping preserves JS's inclusive endpoint and rounded trail cells.
        for (double at=tail;at<=head;at+=.35) {
            const int x=roundjs(86+m.dx*at),y=roundjs(-6+m.dy*at);
            if (x<0||x>=W||y<0||y>=HOR||s.base.glyph[x+y*W]==FULL) continue;
            const float v=clamp(float((at-tail)/std::fmax(.01,head-tail)*m.brightness*fade*(age>m.duration?.6:1)));
            if (v<.08f) continue;
            s.g.put(x,y,v>.8f?FULL:v>.55f?DARK:v>.3f?MEDIUM:LIGHT,s.pal[19+index(v*8,7)]);
            const int ry=LAKE+(LAKE-y)-2;
            if (ry>=LAKE&&ry<H&&v>.25f) s.g.put(x,ry,v>.6f?MEDIUM:LIGHT,s.pal[19+index(v*4,4)]);
        }
    }
    s.g.finish(out); return true;
}
}

namespace asteroid {
constexpr int W=100,H=36,SPAN=W+40;
struct Star { int x,y; double phase,brightness; };
struct Rock { double depth,x0,y,radius,spin,phase,bob; int seed; };
struct Dust { double x,y,speed; };
struct State {
    Grid<W,H> g,base;
    Star stars[140]; Rock rocks[20]; Dust dust[60];
    uint32_t pal[33];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); std::memset(&s,0,sizeof(s));
    const uint32_t bg[]={0x030308,0x0a0a1c,0x161430,0x261c40,0x3a2448};
    const uint32_t rock[]={0x141010,0x2e2620,0x4e4236,0x76644e,0xa08a6c,0xc8b494,0xece0c4};
    const uint32_t sun[]={0x4a2a20,0xa86a3a,0xf0b870,0xfff0d0};
    gradient(s.pal,8,bg,5); s.pal[8]=0x8a90c0; s.pal[9]=0xffffff;
    gradient(s.pal+10,14,rock,7);
    s.pal[24]=0x3a3440; s.pal[25]=0x5a5260; s.pal[26]=0x8a8090;
    gradient(s.pal+27,6,sun,4);
    Random r{83};
    for (Star &star:s.stars) {
        star.x=int(r.next()*W); star.y=int(r.next()*H);
        star.phase=r.next()*TAU; star.brightness=r.next();
    }
    for (int i=0;i<20;++i) {
        Rock &k=s.rocks[i];
        k.depth=.25+double(i)/19*.75+r.next()*.05;
        k.x0=r.next()*SPAN; k.y=3+r.next()*(H-6); k.radius=1.6+k.depth*k.depth*10;
        k.spin=(r.next()-.5)*1.6; k.phase=r.next()*TAU; k.seed=i*7+1; k.bob=r.next()*TAU;
    }
    // Stable insertion sort retains original draw order for any equal depths.
    for (int i=1;i<20;++i) {
        const Rock k=s.rocks[i]; int j=i;
        while (j>0&&s.rocks[j-1].depth>k.depth) { s.rocks[j]=s.rocks[j-1]; --j; }
        s.rocks[j]=k;
    }
    for (Dust &d:s.dust) { d.x=r.next()*SPAN; d.y=r.next()*H; d.speed=.1+r.next()*.2; }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float sd=std::hypot(float(x+3),float((y+2)*2)),glow=std::exp(-sd/12)*1.1f;
        const float v=clamp(fbm(x*.035f,y*.08f,4,40)*.9f-.12f+glow*.5f);
        if (sd<4) s.base.put(x,y,FULL,s.pal[27+5-index(sd*1.2f,5)]);
        else if (glow>.35f) s.base.put(x,y,glow>.55f?DARK:MEDIUM,s.pal[27+index(glow*6,5)]);
        else s.base.put(x,y,v>.5f?MEDIUM:LIGHT,s.pal[index(v*8,7)]);
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const double t=double(us)/1000000;
    std::memcpy(&s.g,&s.base,sizeof(s.g));
    for (const Star &star:s.stars) {
        if (s.g.glyph[star.x+star.y*W]!=LIGHT) continue;
        const double tw=.5+.5*std::sin(t*(1+star.brightness*2)+star.phase);
        s.g.put(star.x,star.y,star.brightness>.85&&tw>.5?'+':tw>.35?0xb7:'.',s.pal[8+(star.brightness>.5?1:0)]);
    }
    for (const Dust &d:s.dust)
        s.g.put(int(std::floor(wrap(d.x-t*d.speed*20,SPAN)-20)),int(std::floor(d.y)),
                d.speed>.2?0x2022:0xb7,s.pal[24+(d.speed>.22?2:1)]);
    // Normalized [-.75,-.35,.55], matching the original world-space light.
    const float length=std::sqrt(.75f*.75f+.35f*.35f+.55f*.55f);
    const float lightx=-.75f/length,lighty=-.35f/length,lightz=.55f/length;
    for (const Rock &k:s.rocks) {
        const float px=float(wrap(k.x0-t*k.depth*9,SPAN)-20);
        const float py=float(k.y+std::sin(t*.3+k.bob)*1.2*k.depth);
        const double a=k.phase+t*k.spin;
        const float ca=float(std::cos(a)),sa=float(std::sin(a)),radius=float(k.radius);
        const float ry=radius*.5f,dim=float(.45+.55*k.depth);
        // Off-grid samples cannot affect any other sample; clip before hot noise.
        const int ymin=int(std::fmax(0.0f,std::floor(py-ry*1.35f)));
        const int ymax=int(std::fmin(float(H-1),std::floor(py+ry*1.35f)));
        const int xmin=int(std::fmax(0.0f,std::floor(px-radius*1.35f)));
        const int xmax=int(std::fmin(float(W-1),std::floor(px+radius*1.35f)));
        for (int y=ymin;y<=ymax;++y) for (int x=xmin;x<=xmax;++x) {
            const float ux=(x+.5f-px)/radius,uy=(y+.5f-py)*2/radius;
            const float lx=ux*ca+uy*sa,ly=-ux*sa+uy*ca;
            const float r2=lx*lx+ly*ly;
            if (r2>1.42f*1.42f) continue; // upper bound of the lump radius
            const float inv_radius=r2>0?1.0f/std::sqrt(r2):0;
            const float cx=r2>0?lx*inv_radius:1.0f,cy=ly*inv_radius;
            // Normalize the rotated vector for sin/cos(atan2), then use the double-angle identity.
            const float lump=1+.6f*(noise(cx*1.5f+k.seed,cy*1.5f,k.seed)-.5f)+.12f*(cx*cx-cy*cy);
            const float q=r2/(lump*lump);
            if (q>=1) continue;
            const float nz=std::sqrt(1-q),nx=ux/lump,ny=uy/lump;
            const float crater=fbm(lx*2.4f+k.seed,ly*2.4f,3,k.seed),bump=(crater-.5f)*.9f;
            const float lum=clamp((nx*lightx+ny*lighty+nz*lightz)*.95f+bump*.6f+.05f);
            const float v=clamp(lum*dim);
            s.g.put(x,y,v>.5f?FULL:v>.3f?DARK:v>.12f?MEDIUM:LIGHT,s.pal[10+index(v*14,13)]);
        }
    }
    s.g.finish(out); return true;
}
}
static_assert(sizeof(meteor::State)<=80*1024,"meteor-shower caller-owned state budget");
static_assert(sizeof(asteroid::State)<=80*1024,"asteroid-belt caller-owned state budget");
}
extern "C" const iscreen_scene_program_t iscreen_scene_meteor_shower = {
    "meteor-shower",sizeof(space_debris::meteor::State),space_debris::meteor::reset,space_debris::meteor::render};
extern "C" const iscreen_scene_program_t iscreen_scene_asteroid_belt = {
    "asteroid-belt",sizeof(space_debris::asteroid::State),space_debris::asteroid::reset,space_debris::asteroid::render};
