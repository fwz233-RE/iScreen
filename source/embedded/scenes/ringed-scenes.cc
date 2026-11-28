/*
 * Native ports of Studio library/pieces/{ringed-planet,ring-shadow-closeup}.js
 * and the required library/lib/kit.js helpers. Original palette, seeds, source
 * grids, continuous time, depth rules and all procedural animation retained.
 * Immutable view geometry is prepared at reset; rendering uses float arithmetic,
 * caller-owned bounded state, no allocation and no stored animation frames.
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

namespace ringed {
constexpr float TAU = 6.2831853071795864769f;
constexpr uint32_t SHADE[] = {0x2591, 0x2592, 0x2593, 0x2588};
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int index(float v, int last) { const int i = int(v); return i < last ? i : last; }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) * (1.0f / 4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(x) - (x < int(x)), iy = int(y) - (y < int(y));
    float u = x - ix, v = y - iy;
    u *= u * (3 - 2 * u); v *= v * (3 - 2 * v);
    const float a = hash(ix, iy, seed), b = hash(ix + 1, iy, seed);
    const float c = hash(ix, iy + 1, seed), d = hash(ix + 1, iy + 1, seed);
    const float top = a + (b - a) * u, bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}
float fbm3(float x, float y, int seed) {
    return (4 * noise(x, y, seed) + 2 * noise(x * 2, y * 2, seed + 17) +
            noise(x * 4, y * 4, seed + 34)) * (1.0f / 7.0f);
}
float fbm4(float x, float y, int seed) {
    return (8 * noise(x, y, seed) + 4 * noise(x * 2, y * 2, seed + 17) +
            2 * noise(x * 4, y * 4, seed + 34) + noise(x * 8, y * 8, seed + 51)) * (1.0f / 15.0f);
}
struct Random {
    uint32_t a;
    // Reset only: retain the exact JS PRNG and floor at cell boundaries.
    double next() {
        a += 0x6d2b79f5u;
        uint32_t t = (a ^ (a >> 15)) * (a | 1u);
        t ^= t + (t ^ (t >> 7)) * (t | 61u);
        return double(t ^ (t >> 14)) / 4294967296.0;
    }
};
// Reset only: double preserves JS gradient rounding at half-integers.
template<size_t N> void gradient(uint32_t *out, int count, const uint32_t (&stops)[N]) {
    for (int i = 0; i < count; ++i) {
        const double t = double(i) / (count - 1) * (N - 1);
        const int j = int(t) < int(N - 2) ? int(t) : int(N - 2);
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            out[i] |= uint32_t(std::floor(a + (b - a) * (t - j) + .5)) << shift;
        }
    }
}
struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator*(float b) const { return {x * b, y * b, z * b}; }
};
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec a) { return std::sqrt(dot(a, a)); }
iscreen_scene_cell_t cell(uint32_t rgb, uint32_t ch) { return {rgb, iscreen_scene_ink(ch)}; }
template<int W> void finish(const iscreen_scene_cell_t *cells, uint8_t *out) {
    static const iscreen_scene_tone_t tone = {W, 38, false, 0, 0, 0, -1, 0, 0};
    iscreen_scene_halftone(cells, &tone, out);
}

namespace planet {
constexpr int W = 100, H = 38, COUNT = W * H;
struct Star { uint16_t at; float phase, brightness; };
struct Globe { uint16_t at; float nx, ny, lon, k; };
struct State {
    iscreen_scene_cell_t cells[COUNT], background[COUNT];
    float depth[COUNT], fixed_depth[COUNT];
    Globe globe[500];
    unsigned int globe_count;
    Star stars[110];
    uint32_t pal[52];
    float cr, sr;
};
void put(State &s, int x, int y, float z, uint32_t ch, uint32_t rgb) {
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    const int i = x + y * W;
    if (z <= s.depth[i]) return;
    s.depth[i] = z; s.cells[i] = cell(rgb, ch);
}
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr); std::memset(&s, 0, sizeof s);
    const uint32_t bg[] = {0x03040c,0x0a1030,0x17194a,0x2b2160};
    const uint32_t body[] = {0x1a0f08,0x4a2c14,0x8a5a2a,0xc08a4a,0xe2b878,0xf5ddb0,0xfff6e2};
    const uint32_t band[] = {0x2a140a,0x6e3a1a,0xb0602c,0xd88a4c,0xf0b880};
    const uint32_t ring[] = {0x2a2418,0x5c4e34,0x9c8a62,0xcfc098,0xf4ead0};
    const uint32_t moon[] = {0x2a2a30,0x6a6a74,0xb4b4bc,0xf0f0f4};
    gradient(s.pal,8,bg); s.pal[8]=0x9aaeff; s.pal[9]=0xffffff;
    gradient(s.pal+10,16,body); gradient(s.pal+26,10,band);
    gradient(s.pal+36,10,ring); gradient(s.pal+46,6,moon);
    s.cr=std::cos(-.22f); s.sr=std::sin(-.22f);
    Random random{5};
    for (auto &star:s.stars) {
        const int x=int(random.next()*W), y=int(random.next()*H);
        star.at=uint16_t(x+y*W); star.phase=float(random.next()*6.283185307179586);
        star.brightness=float(random.next());
    }
    float profile[200];
    for (int i=0;i<200;++i) {
        const float f=float(i)/199;
        float d=.55f+.45f*noise(f*26,.5f,9)+.2f*std::sin(f*90);
        if (f>.52f&&f<.58f) d*=.08f;
        if (f>.86f&&f<.88f) d*=.3f;
        if (f<.06f) d*=f/.06f;
        profile[i]=clamp(d);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const int i=x+y*W;
        const float dx=x+.5f-W/2,dy=(y+.5f-H/2)*2;
        const float u=dx*s.cr+dy*s.sr,w=-dx*s.sr+dy*s.cr;
        const float v=clamp(fbm4(x*.04f,y*.09f,21)*1.1f-.2f+std::exp(-std::sqrt(dx*dx+dy*dy)/30)*.25f);
        s.background[i]=cell(s.pal[index(v*8,7)],v>.45f?SHADE[1]:SHADE[0]);
        s.fixed_depth[i]=-1e9f;
        const float q=(u*u+w*w)/(17.5f*17.5f);
        const float nz=q<1?std::sqrt(1-q):0;
        const float rz=w/.36f,rd=std::sqrt(u*u+rz*rz);
        if (rd>17.5f*1.3f&&rd<17.5f*2.25f) {
            const float f=(rd-17.5f*1.3f)/(17.5f*(2.25f-1.3f)),dens=profile[int(f*199)];
            if (dens>.12f) {
                float lit=.2f+.8f*dens*(.8f+.2f*std::sin(rd*1.7f));
                if (rz<0&&std::abs(u-rz*.25f)<17.5f*.95f&&u>-17.5f*.4f) lit*=.3f;
                s.background[i]=cell(s.pal[36+index(lit*10,9)],SHADE[index(dens*4,3)]);
                s.fixed_depth[i]=rz*2;
            }
        }
        // A fixed foreground ring completely hides this cloud cell at every time.
        if (q<1&&nz*17.5f>s.fixed_depth[i]) {
            const float nx=u/17.5f,ny=w/17.5f;
            float k=clamp(clamp(nx*-.62f+ny*-.42f+nz*.66f)*1.05f+.04f);
            if (std::abs(ny+.1f+nx*.05f)<.06f) k*=.35f;
            s.globe[s.globe_count++]={uint16_t(i),nx,ny,std::atan2(nx,nz),k};
            s.fixed_depth[i]=nz*17.5f;
        }
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    std::memcpy(s.cells,s.background,sizeof s.cells);
    std::memcpy(s.depth,s.fixed_depth,sizeof s.depth);
    const float turn=t*.25f,spot_x=std::sin(turn)*.1f-.25f;
    for (unsigned int j=0;j<s.globe_count;++j) {
        const Globe &g=s.globe[j]; const float lon=g.lon+turn,k=g.k;
        const float swirl=fbm3(std::cos(lon)*2+g.ny*.5f,g.ny*9+std::sin(lon)*.8f,4);
        const float band=.5f+.5f*std::sin(g.ny*13+(swirl-.5f)*4);
        const float dx=(g.nx-spot_x)*2,dy=(g.ny-.32f)*5;
        const bool spot=dx*dx+dy*dy<.36f;
        const int co=band>.55f&&!spot?26+index(k*10,9):spot?26+index(float(int(k*6)+2),9):10+index(k*16,15);
        s.cells[g.at]=cell(s.pal[co],k>.4f?SHADE[3]:k>.2f?SHADE[2]:k>.08f?SHADE[1]:SHADE[0]);
    }
    for (const Star &star:s.stars) {
        if (s.depth[star.at]>-1e9f) continue;
        const float b=star.brightness,tw=.5f+.5f*std::sin(t*(1+b*2)+star.phase);
        s.cells[star.at]=cell(s.pal[b>.55f?9:8],b>.8f&&tw>.6f?'+':tw>.4f?0xb7:'.');
    }
    struct Moon { float a,sp,ph,inc,rad; };
    static constexpr Moon moons[]={{46,.21f,1.2f,0,2.4f},{33,.37f,4,5.5f,1.6f}};
    for (const Moon &m:moons) {
        const float a=m.ph+t*m.sp,ca=std::cos(a),mu=ca*m.a,mz=std::sin(a)*m.a;
        const float mw=mz*.36f-m.inc*ca,mx=W/2+mu*s.cr-mw*s.sr,my=H/2+(mu*s.sr+mw*s.cr)/2;
        const float ry=m.rad/2;
        for (int y=int(std::floor(my-ry-1));y<=my+ry+1;++y)
            for (int x=int(std::floor(mx-m.rad-1));x<=mx+m.rad+1;++x) {
                const float nx=(x+.5f-mx)/m.rad,ny=(y+.5f-my)/(ry>.8f?ry:.8f),q=nx*nx+ny*ny;
                if (q>1) continue;
                const float lum=clamp(nx*-.62f+ny*-.42f+std::sqrt(1-q)*.66f);
                put(s,x,y,mz*2,lum>.4f?SHADE[3]:SHADE[2],s.pal[46+index(float(1+int(lum*5)),5)]);
            }
        put(s,int(std::floor(mx)),int(std::floor(my)),mz*2,SHADE[3],s.pal[50]);
    }
    finish<W>(s.cells,out); return true;
}
}

namespace closeup {
constexpr int W=104,H=38,COUNT=W*H;
constexpr float MR=.09f;
struct Geometry {
    Vec p;
    float lat,lon3,drift,band_phase,band_fine;
    float rz,ring_radius,ring_angle,ring_speed,ring_profile;
};
struct State {
    iscreen_scene_cell_t cells[COUNT],background[COUNT];
    Geometry geometry[COUNT];
    float profile[400];
    Vec normal,u,w;
    uint32_t pal[44];
};
float density(const State &s,Vec q,float t) {
    const float r=length(q);
    if (r<1.28f||r>2.35f) return 0;
    const float f=(r-1.28f)/(2.35f-1.28f);
    const float a=std::atan2(dot(q,s.w),dot(q,s.u));
    const float clump=.85f+.15f*noise((a+t*.25f/(r*std::sqrt(r)))*18,r*30,5);
    return s.profile[int(f*399)]*clump;
}
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); std::memset(&s,0,sizeof s);
    const uint32_t bg[]={0x010104,0x05060e,0x0a0c1a};
    const uint32_t body[]={0x120a04,0x3a2410,0x6e4a24,0xa87a44,0xd4aa70,0xecd2a0,0xfff2d8};
    const uint32_t ring[]={0x141210,0x3a3428,0x6e6450,0xa8987a,0xd6c8a8,0xf6eedc};
    const uint32_t moon[]={0x1a1a1e,0x5a5a64,0xb8b8c4,0xf4f4fa};
    gradient(s.pal,4,bg); s.pal[4]=0x8a90b0; s.pal[5]=0xe0e4ff;
    gradient(s.pal+6,18,body); gradient(s.pal+24,14,ring); gradient(s.pal+38,6,moon);
    const float ct=std::cos(.46f),st=std::sin(.46f),cr=std::cos(-.24f),sr=std::sin(-.24f);
    s.normal={-sr*ct,cr*ct,-st}; s.normal=s.normal*(1/length(s.normal));
    s.u={cr,sr,0}; s.w={-s.normal.z*sr,s.normal.z*cr,s.normal.x*sr-s.normal.y*cr};
    for (int i=0;i<400;++i) {
        const float f=float(i)/399;
        float d=.55f+.35f*noise(f*40,.5f,3)+.15f*std::sin(f*160);
        if (f>.5f&&f<.56f) d*=.06f;
        if (f>.83f&&f<.85f) d*=.2f;
        if (f<.04f) d*=f/.04f;
        if (f>.97f) d*=(1-f)/.03f;
        s.profile[i]=clamp(d);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const int i=x+y*W;
        s.background[i]=cell(s.pal[index((1-float(y)/H)*2+float(x)/W*2,3)],SHADE[0]);
        Geometry &g=s.geometry[i];
        const float px=(x+.5f-36)/29,py=-(y+.5f-25)*2/29,p2=px*px+py*py;
        g.p={px,py,p2<1?-std::sqrt(1-p2):INFINITY};
        if (p2<1) {
            g.lat=dot(g.p,s.normal);
            g.lon3=std::atan2(dot(g.p,s.w),dot(g.p,s.u))*3;
            g.drift=.05f*std::sin(g.lat*9);
            g.band_phase=g.lat*26; g.band_fine=.12f*std::sin(g.lat*61);
        }
        g.rz=-(px*s.normal.x+py*s.normal.y)/s.normal.z;
        const Vec q={px,py,g.rz}; const float r=length(q);
        // Only ring intersections in front of the globe can affect the output.
        if (g.rz<g.p.z&&r>=1.28f&&r<=2.35f) {
            g.ring_radius=r;
            g.ring_angle=std::atan2(dot(q,s.w),dot(q,s.u));
            g.ring_speed=.25f/(r*std::sqrt(r));
            g.ring_profile=s.profile[int((r-1.28f)/(2.35f-1.28f)*399)];
        }
    }
    Random random{9};
    for (int i=0;i<90;++i) {
        const int x=int(random.next()*W),y=int(random.next()*H);
        const int co=random.next()<.25?5:4;
        s.background[x+y*W]=cell(s.pal[co],0xb7);
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    const float sa=.35f+.6f*std::sin(t*(TAU/16));
    Vec light={std::cos(sa)*.8f,.3f,-.5f-.3f*std::sin(sa)}; light=light*(1/length(light));
    const float den=dot(light,s.normal),inv_den=std::abs(den)>1e-3f?1/den:0;
    const float ma=t*(TAU/8)+1;
    const Vec moon=(s.u*std::cos(ma)+s.w*std::sin(ma))*2.7f;
    const float ring_lam=.35f+.65f*std::abs(den)*1.6f;
    std::memcpy(s.cells,s.background,sizeof s.cells);
    for (int i=0;i<COUNT;++i) {
        const Geometry &g=s.geometry[i]; const Vec p=g.p;
        const bool globe=std::isfinite(p.z);
        uint32_t ch=SHADE[0],co=0;
        if (globe) {
            float lam=std::fmax(0.0f,dot(p,light));
            const float march=-g.lat*inv_den;
            if (march>0) lam*=1-.85f*density(s,p+light*march,t);
            const Vec mdv={p.x-moon.x,p.y-moon.y,p.z-moon.z};
            const float md=dot(mdv,light);
            if (md<0&&dot(mdv,mdv)-md*md<MR*MR) lam*=.1f;
            const float band=.5f+.28f*std::sin(g.band_phase+2*fbm3(g.lon3+t*g.drift,g.lat*8,2))+g.band_fine;
            const float v=clamp((.1f+lam*.9f)*(.6f+band*.6f));
            ch=SHADE[index(.6f+v*3.6f,3)]; co=s.pal[6+index(v*18,17)];
            s.cells[i]=cell(co,ch);
        }
        if (g.ring_radius>0) {
            const float dens=g.ring_profile*(.85f+.15f*noise((g.ring_angle+t*g.ring_speed)*18,g.ring_radius*30,5));
            if (dens>.04f) {
                const Vec q={p.x,p.y,g.rz}; const float b=dot(q,light);
                float lam=ring_lam;
                if (b<0&&b*b-(g.ring_radius*g.ring_radius-1)>0) lam*=.06f;
                const float v=clamp(dens*lam);
                const uint32_t prev=ch;
                ch=SHADE[index(dens*4.2f,3)]; co=s.pal[24+index(v*14,13)];
                if (dens<.3f&&globe) ch=prev==SHADE[3]?SHADE[2]:prev;
                s.cells[i]=cell(co,ch);
            }
        }
        const float mx=p.x-moon.x,my=p.y-moon.y,m2=mx*mx+my*my;
        // Studio intentionally tests against globe depth, even after drawing rings.
        if (m2<MR*MR&&moon.z<p.z) {
            const float mz=-std::sqrt(std::fmax(0.0f,MR*MR-m2));
            const float v=clamp(.15f+((mx*light.x+my*light.y+mz*light.z)/MR)*.85f);
            s.cells[i]=cell(s.pal[38+index(v*6,5)],SHADE[3]);
        }
    }
    finish<W>(s.cells,out); return true;
}
}
}

extern "C" {
extern const iscreen_scene_program_t iscreen_scene_ringed_planet = {
    "ringed-planet",sizeof(ringed::planet::State),ringed::planet::reset,ringed::planet::render};
extern const iscreen_scene_program_t iscreen_scene_ring_shadow_closeup = {
    "ring-shadow-closeup",sizeof(ringed::closeup::State),ringed::closeup::reset,ringed::closeup::render};
}
