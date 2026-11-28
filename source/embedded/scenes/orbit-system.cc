/*
 * Native ports of library/pieces/{orbiting-planets,satellite-orbit}.js.
 * Procedural surfaces and source time in seconds are evaluated live. Reset
 * caches only time-independent geometry, lighting, noise and orbit paths.
 * C++11; fixed caller-owned storage; no allocation or animation frame data.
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

namespace orbit_system {
constexpr double TAU = 6.28318530717958647692;
constexpr uint32_t LIGHT = 0x2591, MEDIUM = 0x2592, DARK = 0x2593, FULL = 0x2588;
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int index(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u + uint32_t(seed)*2147483647u;
    h = (h ^ (h >> 13))*1274126177u;
    return float(h ^ (h >> 16))*(1.0f/4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x-ix, v = y-iy;
    u = u*u*(3-2*u); v = v*v*(3-2*v);
    const float a = hash(ix,iy,seed), b = hash(ix+1,iy,seed);
    const float c = hash(ix,iy+1,seed), d = hash(ix+1,iy+1,seed);
    const float top = a+(b-a)*u, bottom = c+(d-c)*u;
    return top+(bottom-top)*v;
}
float fbm(float x, float y, int octaves = 4, int seed = 0) {
    float sum = 0, amp = .5f, norm = 0;
    for (int i=0; i<octaves; ++i) {
        sum += amp*noise(x,y,seed+i*17); norm += amp;
        amp *= .5f; x *= 2; y *= 2;
    }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() {
        a += 0x6d2b79f5u;
        uint32_t t = (a ^ (a >> 15))*(a | 1u);
        t ^= t + (t ^ (t >> 7))*(t | 61u);
        return double(t ^ (t >> 14))/4294967296.0;
    }
};
struct Star { int x,y; float phase,brightness; };
void stars(Star *out, int w, int h, Random &r) {
    for (int i=0; i<130; ++i) {
        out[i].x = int(r.next()*w); out[i].y = int(r.next()*h);
        out[i].phase = float(r.next()*TAU); out[i].brightness = float(r.next());
    }
}
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for (int i=0; i<n; ++i) {
        const double t = double(i)/(n-1)*(count-1);
        const int j = int(std::fmin(double(count-2),std::floor(t)));
        out[i] = 0;
        for (int shift=0; shift<=16; shift+=8) {
            const int a = (stops[j] >> shift)&255, b = (stops[j+1] >> shift)&255;
            out[i] |= uint32_t(std::floor(a+(b-a)*(t-j)+.5)) << shift;
        }
    }
}
template<int W,int H> struct Grid {
    iscreen_scene_cell_t cells[W*H];
    void put(double xx,double yy,uint32_t glyph,uint32_t rgb) {
        const int x = int(std::floor(xx)), y = int(std::floor(yy));
        if (x>=0 && x<W && y>=0 && y<H) cells[x+y*W] = {rgb,iscreen_scene_ink(glyph)};
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone = {W,H,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,out);
    }
};

namespace planets {
constexpr int W=110,H=38,N=W*H;
struct Planet { double a,r,e; bool earth,bands,ring; uint32_t colors[4]; };
const Planet PL[] = {
    {10.5,2,.2,false,false,false,{0x3f3f46,0x71717a,0xa1a1aa,0xe4e4e7}},
    {15,2.7,.03,false,false,false,{0x6b4a22,0xb98a4a,0xe2c48a,0xfbf0d2}},
    {20.5,3.1,.05,true,false,false,{0x0b2a5a,0x1e5bb8,0x3fa34d,0xd6eeff}},
    {26,2.4,.12,false,false,false,{0x5a1a0e,0xa8381c,0xdc6b3c,0xf8b48a}},
    {34,5,.05,false,true,false,{0x5b3a1e,0xa0652e,0xd9a066,0xf6e2bd}},
    {43,3.9,.06,false,true,true,{0x5e4b2a,0xa68b54,0xd8c08a,0xf6ebcc}},
    {50,3.1,.02,false,false,false,{0x0c1d5e,0x2546b0,0x4f7ee6,0xb6ceff}}
};
struct SunCell { uint16_t at; float distance,angle; };
struct State {
    Grid<W,H> g;
    iscreen_scene_cell_t sky[N];
    uint8_t orbit[N]; // 0 = transparent, 1/2 = rear/front source path
    Star stars[130];
    double phase[7],minor[7],period[7],ringx[120],ringy[120];
    SunCell sun[180];
    int sun_count;
    uint32_t pal[50];
};
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr); std::memset(&s,0,sizeof(s));
    const uint32_t bg[]={0x05061a,0x0e1542,0x1d2468,0x3a2c82,0x6c3c92};
    const uint32_t sun[]={0x9a2a07,0xe8590c,0xf99a1c,0xfcd34d,0xfff3c4};
    gradient(s.pal,10,bg,5); s.pal[10]=0x8fa3ff; s.pal[11]=0xffffff;
    gradient(s.pal+12,8,sun,5); s.pal[20]=0x2c3a78; s.pal[21]=0x4a60b4;
    for (int i=0;i<7;++i) std::memcpy(s.pal+22+i*4,PL[i].colors,sizeof(PL[i].colors));
    Random r{11}; orbit_system::stars(s.stars,W,H,r);
    for (int i=0;i<7;++i) {
        const Planet &p=PL[i]; s.phase[i]=r.next()*TAU;
        s.minor[i]=p.a*std::sqrt(1-p.e*p.e); s.period[i]=3.6*std::pow(p.a/10.5,1.5);
        const int n=int(std::floor(p.a*7+.5));
        for (int k=0;k<n;++k) {
            const double E=double(k)/n*TAU,X=p.a*(std::cos(E)-p.e),Z=s.minor[i]*std::sin(E);
            const double x=55+X,y=19+Z*.5*.62;
            if (std::hypot(x-55,(y-19)*2)<6.6) continue;
            const int ix=int(std::floor(x)),iy=int(std::floor(y));
            if (ix>=0&&ix<W&&iy>=0&&iy<H) s.orbit[ix+iy*W]=Z>0?2:1;
        }
    }
    for (int k=0;k<120;++k) {
        const double a=double(k)/120*TAU;
        s.ringx[k]=std::cos(a); s.ringy[k]=std::sin(a);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const double dx=x+.5-55,dy=(y+.5-19)*2,d=std::hypot(dx,dy);
        const float bgn=fbm(x*.035f,y*.08f,4,3);
        const float v=clamp(bgn*1.15f-.15f+float(std::exp(-d/16))*.6f);
        s.g.put(x,y,v>.5f?MEDIUM:LIGHT,s.pal[index(v*10,9)]);
        if (d<10.1) s.sun[s.sun_count++]={uint16_t(x+y*W),float(d),float(std::atan2(dy,dx))};
    }
    std::memcpy(s.sky,s.g.cells,sizeof(s.sky));
}
struct Position { int i; double x,y,z; float lx,ly,lz; };
void ring(State &s,const Position &o,bool front) {
    const Planet &p=PL[o.i];
    const double factors[]={1.55,1.95,2.35};
    for (int k=0;k<120;++k) {
        if ((s.ringy[k]>0)!=front) continue;
        for (int j=0;j<3;++j) {
            const double rx=p.r*factors[j];
            s.g.put(o.x+s.ringx[k]*rx,o.y+s.ringy[k]*rx*.5*.42,j==1?0x2550:0x2500,p.colors[j==0?2:3]);
        }
    }
}
void paint(State &s,const Position &o,float t) {
    const Planet &p=PL[o.i];
    if (p.ring) ring(s,o,false);
    const double ry=p.r*.5;
    for (int y=int(std::floor(o.y-ry-1));y<=int(std::ceil(o.y+ry+1));++y)
        for (int x=int(std::floor(o.x-p.r-1));x<=int(std::ceil(o.x+p.r+1));++x) {
            const float nx=float((x+.5-o.x)/p.r),ny=float((y+.5-o.y)/ry),q=nx*nx+ny*ny;
            if (q>1) continue;
            const float nz=std::sqrt(1-q),lum=clamp(.22f+.85f*(nx*o.lx+ny*o.ly+nz*o.lz));
            int idx=lum<.2f?0:1+index(lum*3,2);
            if (p.bands&&idx>0&&std::sin(ny*7+nx*.6f)>.35f) idx=idx>1?idx-1:1;
            if (p.earth&&idx>0) idx=lum>.85f?3:fbm(nx*2.2f+t*.4f+o.i,ny*2.2f,2)>.52f?2:1;
            s.g.put(x,y,lum>.55f?FULL:lum>.25f?DARK:MEDIUM,p.colors[idx]);
        }
    s.g.put(o.x,o.y,FULL,p.colors[3]);
    if (p.ring) ring(s,o,true);
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const double td=us/1000000.0; const float t=float(td);
    std::memcpy(s.g.cells,s.sky,sizeof(s.sky));
    iscreen_scene_cell_t disc[180];
    for (int k=0;k<s.sun_count;++k) {
        const SunCell &c=s.sun[k]; const int x=c.at%W,y=c.at/W;
        if (c.distance<5.6f) {
            const float boil=fbm(x*.32f+t*.7f,y*.65f-t*.5f,3);
            const float v=clamp(1.05f-c.distance/5.6f*.55f+(boil-.5f)*.9f);
            s.g.put(x,y,v>.45f?FULL:DARK,s.pal[12+index(v*8,7)]);
        } else {
            const float v=(1-(c.distance-5.6f)/4.5f)*(.55f+.6f*fbm(c.angle*2.5f+10,t*.8f,2));
            s.g.put(x,y,v>.6f?DARK:v>.35f?MEDIUM:LIGHT,s.pal[12+index(v*5,4)]);
        }
        disc[k]=s.g.cells[c.at];
    }
    for (const Star &star:s.stars) {
        if (std::hypot(double(star.x-55),double((star.y-19)*2))<10.6) continue;
        const float b=star.brightness,tw=.5f+.5f*std::sin(t*(1+b*2)+star.phase);
        s.g.put(star.x,star.y,b>.85f&&tw>.6f?'+':tw>.5f?0xb7:'.',s.pal[b>.6f&&tw>.5f?11:10]);
    }
    for (int k=0;k<N;++k) if (s.orbit[k]) s.g.cells[k]={s.pal[19+s.orbit[k]],iscreen_scene_ink(0xb7)};
    Position pos[7];
    for (int i=0;i<7;++i) {
        const Planet &p=PL[i]; const double M=s.phase[i]+td/s.period[i]*TAU;
        double E=M;
        for (int k=0;k<5;++k) E-=(E-p.e*std::sin(E)-M)/(1-p.e*std::cos(E));
        const double X=p.a*(std::cos(E)-p.e),Z=s.minor[i]*std::sin(E),d=std::hypot(X,Z);
        const double lx=-X/d,ly=-Z/d*.55,lz=-Z/d*.8+.12,l=std::sqrt(lx*lx+ly*ly+lz*lz);
        pos[i]={i,55+X,19+Z*.5*.62,Z,float(lx/l),float(ly/l),float(lz/l)};
    }
    // Stable insertion sort retains JS array order at a depth tie.
    for (int i=1;i<7;++i) { const Position p=pos[i]; int j=i; while(j>0&&pos[j-1].z>p.z) {pos[j]=pos[j-1];--j;} pos[j]=p; }
    for (const Position &p:pos) if (p.z<0) paint(s,p,t);
    for (int k=0;k<s.sun_count;++k) {
        const SunCell &c=s.sun[k]; if (c.distance>=5.6f) continue;
        const int x=c.at%W,y=c.at/W;
        for (const Position &p:pos) if (p.z<0&&std::abs(p.x-x)<=PL[p.i].r+1&&std::abs(p.y-y)<=PL[p.i].r*.5+1) {
            s.g.cells[c.at]=disc[k]; break;
        }
    }
    for (const Position &p:pos) if (p.z>=0) paint(s,p,t);
    s.g.finish(out); return true;
}
static_assert(sizeof(State)<=80*1024,"orbiting-planets fixed state budget");
}

namespace satellite {
constexpr int W=96,H=38,N=W*H;
struct Surface { uint16_t at; float nx,ny,nz,lum,shade,specular; };
struct Path { int x,y; double z; };
struct State {
    Grid<W,H> g;
    iscreen_scene_cell_t sky[N];
    float depth[N];
    Surface surface[920];
    int surface_count;
    Path path[110];
    Star stars[130];
    uint32_t pal[42];
};
void position(double a,double &x,double &y,double &z) {
    const double u=std::cos(a)*42; z=std::sin(a)*42;
    const double w=z*.34,cr=std::cos(-.16),sr=std::sin(-.16);
    x=48+u*cr-w*sr; y=20+(u*sr+w*cr)/2;
}
void putZ(State &s,double xx,double yy,double z,uint32_t glyph,uint32_t rgb) {
    const int x=int(std::floor(xx)),y=int(std::floor(yy));
    if (x<0||x>=W||y<0||y>=H) return;
    const int at=x+y*W;
    // JS compares the incoming double against a Float32Array depth and only
    // then rounds the stored value. Equal-depth overwrites depend on this.
    if (z<=s.depth[at]) return;
    s.depth[at]=float(z); s.g.cells[at]={rgb,iscreen_scene_ink(glyph)};
}
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); std::memset(&s,0,sizeof(s));
    const uint32_t bg[]={0x020308,0x060a1c,0x0c1230,0x151a42};
    const uint32_t sea[]={0x030a22,0x0a2260,0x16469e,0x2a6ed0,0x5aa0ec,0xa8d4ff};
    const uint32_t land[]={0x0e2a14,0x2a5a26,0x5a8a3a,0xa0b870};
    const uint32_t cloud[]={0x5a6a88,0xa8b8d0,0xffffff},atmo[]={0x0a2a6a,0x3a7ae0,0x8ac8ff};
    gradient(s.pal,6,bg,4); s.pal[6]=0x8090d0;s.pal[7]=0xffffff;
    gradient(s.pal+8,10,sea,6);gradient(s.pal+18,5,land,4);
    gradient(s.pal+23,4,cloud,3);gradient(s.pal+27,4,atmo,3);
    const uint32_t rest[]={0x0c1e4a,0x1e4aa8,0x4a8ae8,0xbfe0ff,0x7a5a14,0xd8a830,0xffe08a,0xff4a4a,0x5a6478,0xa8b0c0,0x7ee787};
    std::memcpy(s.pal+31,rest,sizeof(rest));
    Random r{71};orbit_system::stars(s.stars,W,H,r);
    const double l=std::sqrt(.65*.65+.45*.45+.6*.6),lx=.65/l,ly=-.45/l,lz=.6/l;
    for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
        const int at=x+y*W;
        const double dx=x+.5-48,dy=(y+.5-20)*2,d=std::hypot(dx,dy)/24;
        const float v=clamp(fbm(x*.04f,y*.09f,3,14)*.8f-.1f);
        s.g.put(x,y,v>.45f?MEDIUM:LIGHT,s.pal[index(v*6,5)]);
        if(d>=1) {
            const float lit=clamp(float(.35+(dx*lx+dy*ly)/(24*d)*.9));
            if(d<1.1&&lit>.2f) s.g.put(x,y,d<1.05?MEDIUM:LIGHT,s.pal[27+index(float((1.1-d)/.1)*lit*4,3)]);
        } else {
            const double nx=dx/24,ny=dy/24,nz=std::sqrt(1-d*d),lum=nx*lx+ny*ly+nz*lz;
            s.surface[s.surface_count++]={uint16_t(at),float(nx),float(ny),float(nz),float(lum),clamp(float(lum*1.1+.08)),float(std::pow(std::fmax(0.0,lum),12)*3)};
        }
    }
    std::memcpy(s.sky,s.g.cells,sizeof(s.sky));
    for(int k=0;k<110;++k) {
        double x,y,z;position(double(k*2)/220*TAU,x,y,z);
        s.path[k]={int(std::floor(x)),int(std::floor(y)),z*.5-.5};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const double td=us/1000000.0; const float t=float(td);
    std::memcpy(s.g.cells,s.sky,sizeof(s.sky));
    for(float &z:s.depth) z=-1e9f;
    const float cs=std::cos(t*.12f),ss=std::sin(t*.12f);
    for(int k=0;k<s.surface_count;++k) {
        const Surface &p=s.surface[k];
        const float bx=p.nx*cs+p.nz*ss,bz=-p.nx*ss+p.nz*cs;
        uint32_t glyph=FULL,color;
        if(p.lum<0) {glyph=p.lum>-.12f?MEDIUM:LIGHT;color=s.pal[8];}
        else {
            const float cl=clamp((fbm(bx*2.4f+t*.05f,p.ny*3.4f-bz,3,32)-.52f)*3.5f);
            if(cl>.4f) {glyph=cl>.8f?FULL:DARK;color=s.pal[23+index(p.shade*4,3)];}
            else if(fbm(bx*1.6f+3,p.ny*1.8f+bz*.9f,4,31)>.56f) color=s.pal[18+index(p.shade*5,4)];
            else color=s.pal[8+index(1+std::floor(p.shade*7+p.specular),9)];
        }
        s.depth[p.at]=p.nz*12;s.g.cells[p.at]={color,iscreen_scene_ink(glyph)};
    }
    for(const Star &star:s.stars) {
        const int at=star.x+star.y*W;
        if(s.g.cells[at].ink!=iscreen_scene_ink(LIGHT)||s.depth[at]>-1e9f) continue;
        const float b=star.brightness,tw=.5f+.5f*std::sin(t*(1+b*2)+star.phase);
        s.g.put(star.x,star.y,b>.85f&&tw>.5f?'+':tw>.35f?0xb7:'.',s.pal[b>.5f?7:6]);
    }
    for(const Path &p:s.path) putZ(s,p.x,p.y,p.z,0xb7,s.pal[p.z>-.5?40:39]);
    double sx,sy,sz;position(td/14*TAU,sx,sy,sz);const double z=sz*.5;
    const int X=int(std::floor(sx+.5)),Y=int(std::floor(sy+.5));
    const float glint=std::pow(.5f+.5f*std::sin(t*3.1f),6);
    const int tick=int(std::floor(td*4));
    for(int wing=0;wing<2;++wing) for(int j=0;j<3;++j) for(int i=0;i<6;++i) {
        const int c=(i+j+tick)%9==0&&glint>.4f?3:i%2?1:2;
        putZ(s,X+(wing?5:-10)+i,Y-1+j,z,i%2?DARK:FULL,s.pal[31+c]);
    }
    putZ(s,X-4,Y,z,0x2550,s.pal[40]);putZ(s,X+4,Y,z,0x2550,s.pal[40]);
    putZ(s,X-3,Y-1,z,0x2584,s.pal[36]);putZ(s,X+3,Y-1,z,0x2584,s.pal[36]);
    for(int i=-3;i<=3;++i) {
        putZ(s,X+i,Y-1,z,0x2584,s.pal[36]);putZ(s,X+i,Y,z,FULL,s.pal[i<0?37:36]);
        putZ(s,X+i,Y+1,z,0x2580,s.pal[35]);
    }
    putZ(s,X,Y-2,z,0x2534,s.pal[40]);
    putZ(s,X,Y-3,z,int(std::floor(td*2))%2?0x25cf:0x25cb,s.pal[38]);
    if(sz>6) {
        const double p=std::fmod(td*1.5,1.0),ty=Y+2+p*7;
        for(int k=-2;k<=2;++k) putZ(s,X+k*(1+p),ty,z,'~',s.pal[41]);
    }
    s.g.finish(out);return true;
}
static_assert(sizeof(State)<=104*1024,"satellite-orbit fixed state budget");
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_orbiting_planets = {
    "orbiting-planets",sizeof(orbit_system::planets::State),orbit_system::planets::reset,orbit_system::planets::render};
extern "C" const iscreen_scene_program_t iscreen_scene_satellite_orbit = {
    "satellite-orbit",sizeof(orbit_system::satellite::State),orbit_system::satellite::reset,orbit_system::satellite::render};
