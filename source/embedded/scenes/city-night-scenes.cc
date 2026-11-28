/*
 * Native ports of Studio library/pieces/{neon-city-rain,nyc-skyline-night,
 * paris-rooftops,tokyo-crossing}.js. Original random streams and draw order.
 * Durations: 18000, 12000, 10000, 24000 ms respectively (durations.json).
 * Bounded caller-owned state; float cell shading, double moving boundaries.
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
#include <cstring>

namespace {
float clamp(float v) { return std::max(0.f,std::min(1.f,v)); }
int band(float v,int n) { return std::max(0,std::min(n-1,int(std::floor(v*n)))); }
int roundjs(double v) { return int(std::floor(v+.5)); }
uint32_t mix(uint32_t h) { h=(h^(h>>13))*1274126177u; return h^(h>>16); }
uint32_t hash(int x,int y,int s=0) { return mix(uint32_t(x)*374761393u+uint32_t(y)*668265263u+uint32_t(s)*2147483647u); }
float noise(float x,float y,int seed) {
    const int ix=int(std::floor(x)),iy=int(std::floor(y));
    float u=x-ix,v=y-iy; u*=u*(3-2*u); v*=v*(3-2*v);
    const float a=hash(ix,iy,seed)/4294967296.f,b=hash(ix+1,iy,seed)/4294967296.f;
    const float c=hash(ix,iy+1,seed)/4294967296.f,d=hash(ix+1,iy+1,seed)/4294967296.f;
    const float top=a+(b-a)*u; return top+(c+(d-c)*u-top)*v;
}
float fbm(float x,float y,int oct,int seed) {
    float sum=0,amp=.5f,norm=0;
    for(int i=0;i<oct;++i) { sum+=amp*noise(x,y,seed+i*17); norm+=amp; amp*=.5f; x*=2; y*=2; }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() { a+=0x6d2b79f5u; uint32_t t=(a^(a>>15))*(a|1u); t^=t+(t^(t>>7))*(t|61u); return double(t^(t>>14))/4294967296.; }
};
struct Palette {
    uint32_t p[62]; int n;
    int add(std::initializer_list<uint32_t> a) { int o=n; for(auto c:a) p[n++]=c; return o; }
    int grad(std::initializer_list<uint32_t> stops,int count) {
        const int o=n; const uint32_t *a=stops.begin();
        for(int i=0;i<count;++i) {
            const double t=double(i)/(count-1)*(stops.size()-1); const int j=std::min(int(stops.size())-2,int(t)); uint32_t c=0;
            for(int sh=0;sh<=16;sh+=8) { const int lo=(a[j]>>sh)&255,hi=(a[j+1]>>sh)&255; c|=uint32_t(roundjs(lo+(hi-lo)*(t-j)))<<sh; }
            p[n++]=c;
        }
        return o;
    }
};
template<int W,int H=36> struct Grid {
    iscreen_scene_cell_t cells[W*H]; uint8_t colors[W*H]; uint16_t glyphs[W*H]; float inks[256];
    void reset() { for(int c=0;c<256;++c) inks[c]=iscreen_scene_ink(c); }
    void clear() { for(auto &c:cells) c={ISCREEN_SCENE_EMPTY,0}; std::memset(colors,255,sizeof colors); }
    void put(int x,int y,uint32_t ch,int co,const Palette &p) {
        if(x>=0&&x<W&&y>=0&&y<H) { const int i=x+y*W; cells[i]={p.p[co],ch<256?inks[ch]:iscreen_scene_ink(ch)}; colors[i]=uint8_t(co); glyphs[i]=uint16_t(ch); }
    }
    void point(double x,double y,uint32_t ch,int co,const Palette &p) { put(int(std::floor(x)),int(std::floor(y)),ch,co,p); }
    void text(int x,int y,const char *str,int co,const Palette &p) { for(int i=0;str[i];++i) put(x+i,y,uint8_t(str[i]),co,p); }
    void hline(int x0,int x1,int y,uint32_t ch,int co,const Palette &p) { for(int x=x0;x<=x1;++x) put(x,y,ch,co,p); }
    void box(int x,int y,int w,int h,int co,const Palette &p) {
        hline(x+1,x+w-2,y,0x2500,co,p); hline(x+1,x+w-2,y+h-1,0x2500,co,p);
        for(int j=1;j<h-1;++j) { put(x,y+j,0x2502,co,p); put(x+w-1,y+j,0x2502,co,p); }
        put(x,y,0x250c,co,p); put(x+w-1,y,0x2510,co,p); put(x,y+h-1,0x2514,co,p); put(x+w-1,y+h-1,0x2518,co,p);
    }
    void finish(uint8_t *out) { const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0}; iscreen_scene_halftone(cells,&tone,out); }
};
constexpr uint32_t light=0x2591,medium=0x2592,dark=0x2593,full=0x2588,dot=0xb7;
struct Star { int x,y; double phase; };
namespace nyc {
struct Building { int x,w,top,shade,id,win; double style,dens; };
struct State { Grid<104> g; Palette p; Star stars[40]; Building b[80]; int nb; };
double h3(int x,int y,int z) { return mix(uint32_t(x)*374761393u+uint32_t(y)*668265263u+uint32_t(z)*1274126177u)/4294967296.; }
void reset(void *mem) {
    State &s=*static_cast<State *>(mem); s.g.reset(); s.p.n=0; s.nb=0;
    s.p.grad({0x05071a,0x0d1638,0x1f2a5c,0x4a3a6e,0x8a4e6a},12);
    s.p.add({0x0c1022,0x18203e,0x232d54,0x30396a,0xf9d77e,0xffeeb0,0xbfe3ff,0xffb35c,0x7fd0ff,0xff3b3b,0x7a1a2a});
    s.p.grad({0x03050f,0x0b1330,0x1a2650},5); s.p.add({0xd9e2ff}); Random r={77};
    for(auto &a:s.stars) { a.x=int(r.next()*104); a.y=int(r.next()*10); a.phase=r.next()*6.28; }
    const int spec[3][4]={{4,9,6,18},{6,12,9,22},{7,13,15,25}}; const double dens[]={.45,.55,.6};
    for(int li=0;li<3;++li) {
        int id=0;
        for(int x=-2-li*3;x<104;) {
            Building &b=s.b[s.nb++]; b.x=x; b.w=spec[li][0]+int(r.next()*spec[li][1]); b.top=spec[li][2]+int(r.next()*(spec[li][3]-spec[li][2]));
            b.style=r.next(); b.shade=li+1; b.dens=dens[li]; b.id=li*1000+id++; b.win=int(r.next()*3);
            x+=b.w+(r.next()<.3?1:0)-(li==0?1:0);
        }
    }
}
bool render(void *mem,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(mem); auto &g=s.g; auto &p=s.p; const double t=us/1e6; const float ft=float(t); g.clear();
    for(int y=0;y<29;++y) for(int x=0;x<104;++x) {
        const float c=fbm(x*.04f+ft*.02f,y*.2f,3,9),v=clamp(std::pow(y/29.f,1.25f)+(c-.5f)*.3f);
        g.put(x,y,v>.55f?dark:v>.3f?medium:light,band(v,12),p);
    }
    for(auto &a:s.stars) if(std::sin(t*1.3+a.phase)>.1) g.put(a.x,a.y,dot,28,p);
    const int slot=int(std::floor(t*1.5));
    for(int bi=0;bi<s.nb;++bi) {
        const Building &b=s.b[bi]; const int bx=b.x,w=b.w,top=b.top,shade=b.shade,cx=bx+w/2;
        if(b.style>.8) { for(int y=top-6;y<top;++y) g.put(cx,y,0x2502,12+shade,p); const bool on=std::sin(t*4+b.id)>0; g.put(cx,top-7,on?0x25cf:0x2022,21+(on?0:1),p); }
        else if(b.style>.6) { for(int k=1;k<=3;++k) for(int x=bx+k;x<bx+w-k;++x) g.put(x,top-k,full,12+shade,p); }
        else if(b.style>.45) { g.put(cx-1,top-1,0x2584,12+shade,p); g.put(cx,top-2,0x257d,12+shade,p); g.put(cx,top-3,std::sin(t*2.5+b.id)>.3?0x2022:dot,21,p); }
        for(int y=top;y<29;++y) for(int x=std::max(0,bx);x<std::min(104,bx+w);++x) {
            const int lx=x-bx,ly=y-top; const bool edge=lx==0||lx==w-1; uint32_t ch=edge?full:dark; int co=12+(edge?shade-1:shade);
            const bool pattern=b.win==0?(lx%2==1&&ly%2==1):b.win==1?(lx%3!=0&&ly%2==1):(lx%2==1&&ly%3!=2);
            if(!edge&&ly>0&&pattern) {
                const double h=h3(x,y,b.id); const int period=3+int(h*9); const bool on=h3(x,y,int(std::floor((slot+h*40)/period)))<b.dens;
                if(on) { const int hue=h<.55?0:h<.75?3:h<.92?2:4; ch=shade==3?full:shade==2?0x25aa:dot; co=16+(h3(x,y,7)<.15?1:hue); }
                else { ch=medium; co=12+std::max(0,shade-1); }
            }
            g.put(x,y,ch,co,p);
        }
    }
    for(int y=29;y<36;++y) for(int x=0;x<104;++x) {
        const double d=(y-29)/7.; const int wob=roundjs(std::sin(y*1.7+t*2+x*.15)*(1+d*2)),sy=28-(y-29)*2;
        const float w=fbm(x*.12f-ft*.4f,y*.8f,2,3); const int sx=x+wob,co=(sx>=0&&sx<104&&sy>=0)?g.colors[sx+sy*104]:255;
        if(co>=16&&co<21&&w>.3f) g.put(x,y,w>.6f?0x2550:0x2500,co,p);
        else g.put(x,y,w>.6f?medium:light,23+std::max(0,std::min(4,int(std::floor((1-d)*3+w*2)))),p);
    }
    g.hline(0,103,29,0x2580,27,p); g.finish(out); return true;
}
}
namespace paris {
struct Chimney { int x,h; bool smoke; double ph; };
struct Building { int x,w,top,nc; Chimney ch[3]; };
struct Win { double a,period,phase; };
struct State { Grid<100> g; Palette p; Star stars[30]; int far[100],nb; Building b[10]; Win wr[3600]; };
void reset(void *mem) {
    State &s=*static_cast<State *>(mem); s.g.reset(); s.p.n=0; s.nb=0;
    s.p.grad({0x121638,0x2a2c66,0x5b3f80,0xa85a80,0xe9876a,0xf8c47c},16); s.p.grad({0x2a2148,0x3d2f5c},3);
    s.p.add({0x1a1330,0x33284c,0xffdf8a,0xfff6d0}); s.p.grad({0x343e5a,0x5d6886,0x8e9ab8},6); s.p.grad({0x3e3552,0x6b5d78,0x8e7f96},4);
    s.p.add({0x221c36,0xe09a42,0xffcf72,0xfff0b8,0x4c3a52,0x7a5662,0xb8664a}); s.p.grad({0x4a4566,0x8a84a4,0xb3aec6},4); s.p.add({0xe8e6ff});
    Random r={31}; for(auto &a:s.stars) { a.x=int(r.next()*100); a.y=int(r.next()*8); a.phase=r.next()*6.28; }
    for(int x=0;x<100;++x) s.far[x]=20+int(fbm(x*.09f,3,3,5)*4)-(x/5%3==0?1:0);
    for(int x=0;x<100;) {
        Building &b=s.b[s.nb++]; b.x=x; b.w=11+int(r.next()*8); b.top=22+int(r.next()*5); b.nc=1+int(r.next()*3);
        for(int j=0;j<b.nc;++j) { auto &c=b.ch[j]; c.x=x+2+int(r.next()*(b.w-5)); c.h=2+int(r.next()*2); c.smoke=r.next()<.6; c.ph=r.next()*10; }
        r.next(); x+=b.w;
    }
    for(auto &w:s.wr) { w.a=r.next(); w.period=r.next()*20+6; w.phase=r.next()*50; }
}
bool render(void *mem,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(mem); auto &g=s.g; auto &p=s.p; const double t=us/1e6; const float ft=float(t); g.clear();
    for(int y=0;y<27;++y) for(int x=0;x<100;++x) {
        const float c=fbm(x*.03f+ft*.03f,y*.3f,4,2),sun=std::exp(-std::pow((x-30)/40.f,2.f))*.12f,v=clamp(y/25.f+(c-.5f)*.35f+sun);
        const uint32_t ch=c>.62f?dark:c>.48f?medium:light;
        g.put(x,y,v>.7f?(c>.55f?full:dark):ch,band(v+(c>.62f?.08f:0),16),p);
    }
    for(auto &a:s.stars) { const double tw=std::sin(t*1.4+a.phase); if(tw>.2) g.put(a.x,a.y,tw>.8?'*':dot,44,p); }
    for(int y=2;y<=22;++y) {
        const double v=(y-2)/20.,w=.4+8*std::pow(v,2.3); const int l=roundjs(76-w),rr=roundjs(76+w);
        for(int x=l;x<=rr;++x) {
            const bool edge=x==l||x==rr,arch=v>.78&&std::abs(x-76)<(v-.78)*22&&std::abs(x-76)<w-1.5;
            if(arch) continue;
            const uint32_t ch=edge?(w>2?(x==l?'/':'\\'):full):w<1.5?full:(x+y)%2==0?0x2573:dark;
            g.put(x,y,ch,19+(edge||w<1.5?0:1),p);
        }
        if(std::abs(v-.42)<.03||std::abs(v-.72)<.03) g.hline(l-1,rr+1,y,0x2580,19,p);
    }
    g.put(76,1,0x2502,19,p); const bool beacon=std::sin(t*3)>0; g.put(76,0,beacon?0x25cf:0x2022,19+(beacon?3:2),p);
    for(int x=0;x<100;++x) for(int y=s.far[x];y<36;++y) {
        const bool lit=(x*7+y*13)%17==0&&std::sin(t*.3+x)>-.3; g.put(x,y,lit?0x25aa:dark,lit?34:16+((x+y)%3==0?1:0),p);
    }
    for(int bi=0;bi<s.nb;++bi) {
        const auto &b=s.b[bi];
        for(int j=0;j<b.nc;++j) { const auto &c=b.ch[j]; for(int y=b.top-c.h;y<b.top+1;++y) {
            g.put(c.x,y,full,37,p); g.put(c.x+1,y,dark,38,p); if(y==b.top-c.h) { g.put(c.x,y-1,0x2584,39,p); g.put(c.x+1,y-1,0x2584,39,p); }
        } }
        for(int j=0;j<4;++j) {
            const int y=b.top+j,inset=3-j;
            for(int x=b.x+inset;x<b.x+b.w-inset;++x) { const bool seam=(x-b.x)%2==0; const float v=1-j/4.f*.8f+(seam?.1f:-.1f); g.put(x,y,j==0?0x2584:seam?dark:medium,23+band(v*.95f,6),p); }
            if(inset>0) { g.put(b.x+inset-1,y,0x2597,24,p); g.put(b.x+b.w-inset,y,0x2596,24,p); }
        }
        for(int x=b.x+3;x<b.x+b.w-3;x+=4) { const auto &wr=s.wr[x+b.top*100]; const bool on=wr.a<.55&&std::sin(t/wr.period*6.28+wr.phase)>-.6; g.put(x,b.top+1,0x2584,28,p); g.put(x,b.top+2,on?full:dark,33+(on?2:0),p); }
        g.hline(b.x,b.x+b.w-1,b.top+4,0x2580,32,p);
        for(int y=b.top+5;y<36;++y) for(int x=b.x;x<b.x+b.w;++x) {
            const int lx=x-b.x,ly=y-b.top-5; const bool win=lx%4>=2&&lx<b.w-1&&ly%3<2;
            if(win) { const auto &wr=s.wr[b.x+(lx/4)*4+(b.top+(ly/3)*3)*100]; const bool on=wr.a<.62&&std::sin(t/wr.period*6.28+wr.phase)>-.5;
                g.put(x,y,on?(ly%3==0?full:dark):full,33+(on?(wr.a<.2?3:2-ly%3):0),p);
            } else g.put(x,y,lx==0?0x258c:ly%3==2?0x2584:dark,29+(lx==0?0:ly%3==2?2:1),p);
        }
        for(int j=0;j<b.nc;++j) { const auto &c=b.ch[j]; if(!c.smoke) continue;
            for(int i=0;i<9;++i) { const double age=std::fmod(t*.8+c.ph+i*.45,4)/4,sx=c.x+.5+age*9+std::sin(t+i)*.8,sy=b.top-c.h-1.5-age*7,d=1-age;
                g.point(sx,sy,d>.6?dark:d>.3?medium:light,40+band(float(.3+age*.7),4),p); if(age>.3) g.point(sx+1,sy,light,40+band(float(age),4),p);
            }
        }
    }
    g.finish(out); return true;
}
}
namespace neon {
struct Sign { int x,y; const char *text; bool vert; int c; };
const Sign signs[]={{4,7,"BAR",true,0},{14,14,"NOODLES",false,1},{33,9,"HOTEL",true,2},{44,16,"OPEN 24H",false,4},{60,6,"KARAOKE",true,3},{70,12,"CAFE",false,0},{88,8,"RAMEN",true,1},{78,18,"PARKING",false,2}};
struct Drop { double x,y,sp; int b; }; struct Splash { int x,y; double p; };
struct State { Grid<100> g; Palette p; uint8_t kind[2300],mask[3600],lit[2300],solid[2300]; int16_t sub[2300]; Drop drops[170]; Splash splash[40]; };
double nh(int a,int b) { return mix(uint32_t(a)*374761393u^uint32_t(b)*668265263u)/4294967296.; }
void reset(void *mem) {
    State &s=*static_cast<State *>(mem); s.g.reset(); s.p.n=0;
    std::memset(s.kind,0,sizeof s.kind); std::memset(s.sub,0,sizeof s.sub); std::memset(s.mask,0,sizeof s.mask);
    s.p.grad({0x07061a,0x1a0f36,0x3b1748,0x5c2050},8); s.p.grad({0x121634,0x232a52},3); s.p.grad({0x0a0b1c,0x181a32,0x262844},3);
    s.p.add({0x5a4a28,0xffcf6e,0x9fe8ff,0x4a1a46,0xc23aa8,0xff6fe0,0xffd6f6,0x0f3a48,0x1fb6d0,0x55f4ff,0xd8fdff,0x4a2a10,0xd07a20,0xffad45,0xffe6c0,0x163e1c,0x38b84a,0x7dff8a,0xe0ffe2,0x4a1018,0xc8283c,0xff5a6e,0xffd2d8});
    s.p.grad({0x06070f,0x0e1122,0x1a1e36,0x2a3050},6); s.p.add({0x5d6a94,0xa9b8e0,0x3a3f5c,0x6a7092});
    Random r={23};
    for(int x=0;x<100;) { const int w=5+int(r.next()*9),top=2+int(r.next()*8);
        for(int i=x;i<std::min(100,x+w);++i) for(int y=top;y<23;++y) { const int j=i+y*100; s.kind[j]=1; if((i-x)%3==1&&y%2==0&&y>top) { s.kind[j]=3; s.sub[j]=100+int(r.next()*1000); } }
        x+=w;
    }
    for(int x=0;x<100;) { const int w=8+int(r.next()*12),top=6+int(r.next()*9); if(r.next()<.25) { x+=3; continue; }
        for(int i=x;i<std::min(100,x+w);++i) for(int y=top;y<23;++y) { const int j=i+y*100; s.kind[j]=2; if((i-x)%3!=0&&y%3!=0&&y>top&&i-x>0&&i-x<w-1) { s.kind[j]=3; s.sub[j]=int(r.next()*1000); } }
        x+=w;
    }
    for(auto &d:s.drops) { d.x=r.next()*100; d.y=r.next()*36; d.sp=22+r.next()*14; d.b=r.next()<.3?1:0; }
    for(auto &a:s.splash) { a.x=int(r.next()*100); a.y=24+int(r.next()*12); a.p=r.next(); }
    for(auto &a:signs) { const int n=int(std::strlen(a.text)),w=a.vert?3:n+4,h=a.vert?n+2:3;
        for(int j=0;j<h;++j) for(int i=0;i<w;++i) if(a.x+i<100&&a.y+j<36) s.mask[a.x+i+(a.y+j)*100]=1;
    }
}
bool onSign(const State &s,double x,double y) { const int ix=int(std::floor(x)),iy=int(std::floor(y)); return ix>=0&&ix<100&&iy>=0&&iy<36&&s.mask[ix+iy*100]; }
bool render(void *mem,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(mem); auto &g=s.g; auto &p=s.p; const double t=us/1e6; const float ft=float(t); g.clear(); std::memset(s.lit,255,sizeof s.lit);
    for(int y=0;y<23;++y) for(int x=0;x<100;++x) {
        const int i=x+y*100,k=s.kind[i];
        if(k==0) { const float v=clamp(y/23.f+(fbm(x*.04f+ft*.05f,y*.2f,3,2)-.5f)*.5f); g.put(x,y,v>.55f?medium:light,band(v,8),p); }
        else if(k==1) g.put(x,y,dark,8+((x*7+y)%5==0?2:0),p);
        else if(k==2) g.put(x,y,full,11,p);
        else { const int seed=s.sub[i]; const bool on=nh(seed,int(std::floor(t*.4+seed*.01)))>.45; const int c=on?(seed%4==0?2:1):0; g.put(x,y,on?full:0x25aa,14+band(c/2.f+.01f,3),p); if(on) { s.lit[i]=uint8_t(14+band(c/2.f+.01f,3)); s.solid[i]=0; } }
    }
    for(int id=0;id<8;++id) {
        const auto &a=signs[id]; const int n=int(std::strlen(a.text)),w=a.vert?3:n+4,h=a.vert?n+2:3,base=17+a.c*4;
        const bool flick=nh(id+7,int(std::floor(t*6)))>=.06; const double pulse=.5+.5*std::sin(t*2+id);
        for(int j=-2;j<h+2;++j) for(int i=-3;i<w+3;++i) { const int x=a.x+i,y=a.y+j; if(x<0||x>=100||y<0||y>=23) continue;
            if(flick&&(i<0||j<0||i>=w||j>=h)) { g.put(x,y,medium,base,p); s.lit[x+y*100]=uint8_t(base); s.solid[x+y*100]=0; }
        }
        for(int j=0;j<h;++j) for(int i=0;i<w;++i) {
            const int x=a.x+i,y=a.y+j; if(x>=100||y>=23) continue; const bool ex=i==0||i==w-1,ey=j==0||j==h-1,edge=ex||ey;
            uint32_t ch=' ';
            if(ex&&ey) { const uint32_t corners[]={0x256d,0x256e,0x2570,0x256f}; ch=corners[(i?1:0)+(j?2:0)]; }
            else if(ey) ch=0x2500; else if(ex) ch=0x2502;
            else if(a.vert) ch=uint8_t(a.text[j-1]); else if(i>=2&&i-2<n) ch=uint8_t(a.text[i-2]);
            const int co=flick?base+band(float(edge?.5+pulse*.25:.99),4):base;
            g.put(x,y,ch==' '?full:ch,ch==' '?base:co,p);
            if(ch!=' ') { s.lit[x+y*100]=uint8_t(base+(flick?2:0)); s.solid[x+y*100]=1; }
        }
    }
    for(int x=0;x<100;++x) g.put(x,23,x%6==0?0x2534:0x2500,46,p);
    for(int y=24;y<36;++y) for(int x=0;x<100;++x) {
        const double d=(y-23)/13.; const int wob=roundjs(std::sin(y*1.9+t*4+x*.15)*(.5+d*1.5)),sy=46-y+int(std::floor(d*2)),sx=x+wob;
        const float n=noise(x*.15f,y*.9f+ft*2,4); const int i=sx+sy*100; const int co=sy>=0&&sy<23&&sx>=0&&sx<100?s.lit[i]:255;
        if(co!=255&&n>.25f) g.put(x,y,n>.6f?(s.solid[i]?dark:medium):light,co,p);
        else { const float v=clamp(.2f+float(d)*.5f+(n-.5f)*.6f); g.put(x,y,v>.5f?dark:medium,37+band(v,6),p); }
    }
    for(auto &d:s.drops) { const double y=std::fmod(d.y+t*d.sp,40)-2,x=std::fmod(std::fmod(d.x+y*.35,100)+100,100); if(onSign(s,x,y)) continue;
        g.point(x,y,'/',43+d.b,p); if(d.b&&!onSign(s,x-.35,y-1)) g.point(x-.35,y-1,'/',43,p);
    }
    for(auto &a:s.splash) { const double f=std::fmod(t*1.3+a.p,1); if(f<.25) g.put(a.x,a.y,f<.12?0xb0:dot,44,p); }
    g.finish(out); return true;
}
}
namespace tokyo {
struct Ad { int x,y,w,h,c,kind; };
const Ad ads[]={{2,2,16,6,0,0},{22,1,14,5,2,1},{40,2,20,6,1,2},{64,1,12,5,3,1},{80,3,18,6,4,0},{24,8,30,3,2,3},{62,8,14,4,0,1}};
const int routes[][4]={{-3,20,103,20},{103,21,-3,21},{-3,32,103,32},{103,33,-3,33},{10,16,10,37},{12,37,12,16},{88,16,88,37},{90,37,90,16},{8,17,92,36},{92,17,8,36},{90,36,10,17}};
const char *words[]={"SALE","NEW","LIVE","OPEN","24H","MUSIC","GAMES","CAFE"};
const char ticker[]="  NEW ARRIVALS  *  LIVE TONIGHT  *  OPEN LATE  *  FREE WIFI  *";
struct Person { int route,c,hair; double sp,p,off; }; struct Position { double x,y,u; int id; };
struct State { Grid<100,38> g; Palette p; uint8_t bmask[1500]; Person people[120]; Position pos[120]; iscreen_scene_cell_t street[2300]; };
void reset(void *mem) {
    State &s=*static_cast<State *>(mem); s.g.reset(); s.p.n=0; std::memset(s.bmask,0,sizeof s.bmask);
    s.p.grad({0x06061a,0x1a1236,0x341a48},4); s.p.add({0x0c0e1c,0x161a2c,0x22263c,0x2a2a3a,0xffd58a,0x9ae0ff});
    s.p.grad({0x3a0a3a,0xd02aa0,0xff7ae0},4); s.p.grad({0x06303a,0x10b0d0,0x7af4ff},4); s.p.grad({0x3a2000,0xe08a10,0xffd060},4); s.p.grad({0x3a0612,0xe0283c,0xff8a96},4); s.p.grad({0x0a3010,0x2ac040,0xa0ff9a},4);
    s.p.grad({0x0a0b14,0x141624,0x1e2234},4); s.p.add({0x8a8ea4,0xd8dae4,0x5a5e74,0x9a9eb4,0x1a1414,0xe0b090,0xff4a5a,0xffd23a,0xf4f4f8,0x3a8aff,0x2a2a36,0xff8a2a,0x7ae07a,0xc86ae0,0x3aff8a,0xff3a3a});
    Random r={77};
    for(int x=0;x<100;) { const int w=6+int(r.next()*10),top=int(r.next()*5); for(int i=x;i<std::min(100,x+w);++i) for(int y=top;y<15;++y) s.bmask[i+y*100]=uint8_t((i-x)%3==1&&y%2==1?2:1); x+=w; }
    for(auto &pp:s.people) { pp.route=int(r.next()*11); const int *rt=routes[pp.route]; const double len=std::hypot(rt[2]-rt[0],(rt[3]-rt[1])*2); pp.sp=(3+r.next()*3)/len; pp.p=r.next(); pp.off=(r.next()-.5)*2.5; pp.c=band(float(int(r.next()*8)/7.),8); pp.hair=r.next()<.8?0:1; }
    for(int y=15;y<38;++y) for(int x=0;x<100;++x) {
        const float glow=std::exp(-(y-15)/4.f)*.6f; const bool side=y<17||y>36; uint32_t ch=full; int co=30+band(clamp(.2f+glow+noise(x*.3f,y*.7f,3)*.3f),4);
        if(side) { ch=dark; co=36+(y==15?1:0); }
        else if((y>=19&&y<=22)||(y>=31&&y<=34)) { if(x%4<2) co=35; }
        else if((x>=7&&x<=14)||(x>=85&&x<=92)) { if(y%2==0) co=34; }
        else { const double d1=(x-8)*.5-(y-17)*1.05,d2=(92-x)*.5-(y-17)*1.05; if((std::abs(d1)<1.6||std::abs(d2)<1.6)&&int(std::floor((x+y*2)/2.))%2==0) { ch=dark; co=34; } }
        s.street[x+(y-15)*100]={s.p.p[co],iscreen_scene_ink(ch)};
    }
}
bool render(void *mem,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(mem); auto &g=s.g; auto &p=s.p; const double t=us/1e6; g.clear();
    for(int y=0;y<15;++y) for(int x=0;x<100;++x) {
        const int m=s.bmask[x+y*100]; if(!m) g.put(x,y,dark,band(y/15.f,4),p);
        else if(m==2) { const bool on=noise(x*.7f,y*.9f+float(std::floor(t*.3)),5)>.45f; g.put(x,y,on?0x25aa:dot,7+(on?((x+y)%5==0?2:1):0),p); }
        else g.put(x,y,full,4+((x*3+y)%7==0?2:0),p);
    }
    for(int ai=0;ai<7;++ai) {
        const auto &a=ads[ai]; const int base=10+a.c*4; g.box(a.x,a.y,a.w,a.h,base+1,p);
        for(int j=1;j<a.h-1;++j) for(int i=1;i<a.w-1;++i) {
            double v=.15; if(a.kind==0) v=.5+.5*std::sin(i*.6-t*4+j*.8+ai); else if(a.kind==2) v=.5+.5*std::sin(std::hypot(i-a.w/2.,(j-a.h/2.)*2)*.9-t*5);
            g.put(a.x+i,a.y+j,v>.66?full:v>.33?dark:medium,base+band(float(v),4),p);
        }
        if(a.kind==1) { const char *wd=words[(int(std::floor(t*.5))+ai)%8]; const bool flash=int(std::floor(t*2+ai))%4!=0; g.text(a.x+(a.w-int(std::strlen(wd)))/2,a.y+a.h/2,wd,base+(flash?3:2),p); }
        if(a.kind==3) { const int off=int(std::floor(t*8)); for(int i=1;i<a.w-1;++i) g.put(a.x+i,a.y+1,ticker[(i+off)%(sizeof ticker-1)],base+3,p); }
    }
    std::memcpy(g.cells+1500,s.street,sizeof s.street);
    for(int sx:{5,94}) { g.put(sx,12,full,6,p); g.put(sx,13,0x25a0,48,p); g.put(sx,14,0x2502,37,p); }
    for(int i=0;i<120;++i) { const auto &pp=s.people[i]; const int *rt=routes[pp.route]; const double u=std::fmod(t*pp.sp+pp.p,1),dx=rt[2]-rt[0],dy=rt[3]-rt[1],len=std::hypot(dx,dy); s.pos[i]={rt[0]+dx*u-dy/len*pp.off*1.5,rt[1]+dy*u+dx/len*pp.off*.6,u,i}; }
    std::sort(s.pos,s.pos+120,[](const Position &a,const Position &b) { return a.y<b.y||(a.y==b.y&&a.id<b.id); });
    for(auto &a:s.pos) { if(a.y<16) continue; const auto &pp=s.people[a.id]; const int step=int(std::floor(a.u*400+pp.p*10))%2; g.point(a.x,a.y-1,0x25cf,38+pp.hair,p); g.point(a.x,a.y,step?0x2599:0x259f,40+pp.c,p); }
    g.finish(out); return true;
}
}
namespace alley {
struct Sign { int x,y,w,h,base; const char *text; int kind; };
const Sign signs[]={{1,3,26,9,27,"RAMEN",1},{81,4,15,9,33,"BAR",1},{30,4,5,9,39,"HOTEL",2},{62,7,7,3,45,"24H",0},{36,10,6,3,27,"OPEN",0}};
// The original block font includes a five-column M and four-column N.
const char *font(char c) {
    switch(c) {
    case 'R':return "111101110101101"; case 'A':return "111101111101101";
    case 'M':return "1000111011101011000110001"; case 'E':return "111100110100111";
    case 'N':return "10011101101110011001"; case 'B':return "110101111101111";
    default:return "";
    }
}
struct Drop { double x,y,sp; bool near; };
struct WallCell { uint16_t glyph; uint8_t color; };
struct State {
    Grid<100> g; Palette p; uint8_t kind[3600],mask[4000]; int8_t emit[62];
    int16_t src[3600];
    bool puddle[3600], floor_stripe[3600];
    float ripple_sin[100], ripple_cos[100];
    WallCell walls[2][3600]; Drop drops[120];
};
double ah(int a,int b) { return mix(uint32_t(a)*374761393u+uint32_t(b)*668265263u)/4294967296.; }
WallCell wall_at(float z, float height, int side, int x, int y, bool bar) {
    const int column = int(std::floor(z / 1.6));
    const double zf = std::fmod(double(z), 1.6);
    const double yf = std::fmod(double(height) + 1.5, 2.);
    if (std::abs(double(height) + 1.5) < .05 * z || std::abs(double(height) - 4.5) < .06 * z)
        return {0x2584, 8};
    const bool store = z > 2.4 && height < -.1 && height > -1.2 && zf > .25 && zf < 1.35;
    if (store) {
        const bool lit = ah(column, side + 7) > .3;
        return {uint16_t(lit ? full : dark), uint8_t(lit ? 25 + (ah(column, side) > .5) : 0)};
    }
    const bool window = z > 2.2 && height > .7 && zf > .55 && zf < 1.1 && yf > .75 && yf < 1.5;
    float value = .5f + std::exp(-(9 - z) / 2.2f) * .3f - (z < 2.5f ? (2.5f - z) * .12f : 0);
    uint16_t glyph = dark;
    if (window) {
        const bool lit = ah(column * 13 + int(std::floor((double(height) + 1.5) / 2)), side + 3) > .45;
        if (lit)
            return {full, uint8_t(25 + (ah(column, int(std::floor(height))) > .5))};
        value -= .3f;
        glyph = full;
    } else if (yf < .12 * std::max(1., z * .5)) {
        value += .25f;
        glyph = 0x2580;
    } else if (zf < .06 * z) {
        value -= .18f;
        glyph = 0x258c;
    }
    double closest = 1e9;
    int color = 27;
    for (int j = 0; j < 5; ++j) {
        if (j == 1 && !bar) continue;
        const auto &a = signs[j];
        const double dx = std::max(0., std::abs(x - (a.x + a.w / 2.)) - a.w / 2.) * .5;
        const double dy = std::max(0., std::abs(y - (a.y + a.h / 2.)) - a.h / 2.);
        if (dx + dy < closest) {
            closest = dx + dy;
            color = a.base;
        }
    }
    const float spill = float(std::exp(-closest / 2.2));
    return {glyph, uint8_t(spill > .45f ? color + band(.1f + (spill - .45f) * .9f, 6) : band(value, 9))};
}
void reset(void *mem) {
    State &s=*static_cast<State *>(mem); s.g.reset(); s.p.n=0;
    s.p.grad({0x140f2a,0x2c2352,0x4c3f80,0x7a6cb0,0xa898d8},9); s.p.grad({0x1a1240,0x3e2878,0x7a4ab0},4);
    s.p.grad({0x8a3a8a,0xe05a9a,0xff9ab0,0xffd6b8,0xfff4e8},7); s.p.grad({0x0c0c20,0x1c1a3a,0x302c5c,0x4a4480},5);
    s.p.add({0xffb050,0xffe2a0}); s.p.grad({0x4a1040,0xb0207a,0xff3aa0,0xffb0dc},6); s.p.grad({0x0a3048,0x1a8ab0,0x3ae6ff,0xc0faff},6);
    s.p.grad({0x4a2a08,0xb06a10,0xffb020,0xffe8a0},6); s.p.grad({0x0a3a1a,0x18a050,0x4aff8a,0xc8ffd8},6);
    s.p.add({0x7a8ac0,0xcad8ff}); s.p.grad({0x5a5a80,0xa8a8c8,0xe8e8f8},4); s.p.add({0x06050e,0x1a1830});
    std::memset(s.emit,-1,sizeof s.emit); std::memset(s.mask,0,sizeof s.mask);
    for (int x = 0; x < 100; ++x) {
        s.ripple_sin[x] = float(std::sin(x * .15));
        s.ripple_cos[x] = float(std::cos(x * .15));
    }
    // Preserve the source Map's successive assignments, including floating step endpoints.
    for(int base:{25,13}) { const int n=base==25?2:7; for(double v=0;v<=1;v+=.02) s.emit[base+band(float(v),n)]=int8_t(base+band(float(v*.55),n)); }
    for(int base:{27,33,39,45}) for(double v=.34;v<=1;v+=.02) s.emit[base+band(float(v),6)]=int8_t(base+band(float(v*.8),6));
    for(int y=0;y<36;++y) for(int x=0;x<100;++x) {
        const int i=x+y*100; const double dx=(x+.5-50)/22,dy=-(y+.5-14)/11;
        const double tw=dx!=0?3.2/std::abs(dx):1e9,tf=dy<0?1.5/-dy:1e9,z=std::min(std::min(tw,tf),9.),Y=dy*z;
        const float depth = float(z);
        s.kind[i]=uint8_t(z==tf?1:Y>4.5?4:z==tw?2:3);
        s.src[i]=-1;
        s.floor_stripe[i] = s.kind[i] == 1 && int(std::floor(depth * 2.2)) % 2 == 0;
        if (s.kind[i] == 2) {
            for (int on = 0; on < 2; ++on)
                s.walls[on][i] = wall_at(depth, float(Y), dx < 0 ? -1 : 1, x, y, on != 0);
        }
    }
    for(int y=0;y<36;++y) for(int x=0;x<100;++x) {
        const int i=x+y*100; if(s.kind[i]==1) { const double dx=(x+.5-50)/22,tm=std::min(dx!=0?3.2/std::abs(dx):1e9,9.); const int sy=int(std::floor(28-y-.5+33/tm)); if(sy>=0&&sy<36&&s.kind[x+sy*100]!=1) s.src[i]=int16_t(sy); }
        s.puddle[i] = s.kind[i] == 1 && fbm(x * .06f, y * .35f, 3, 9) > .5f;
    }
    for(auto &a:signs) for(int y=a.y;y<a.y+a.h;++y) for(int x=a.x;x<a.x+a.w;++x) s.mask[x+y*100]=1;
    Random r={77}; for(auto &d:s.drops) { d.x=r.next()*112; d.y=r.next()*36; d.sp=22+r.next()*14; d.near=r.next()<.3; }
}
bool masked(const State &s,int x,int y) { const int i=x+y*100; return i>=0&&i<4000&&s.mask[i]; }
bool render(void *mem,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(mem); auto &g=s.g; auto &p=s.p; const double t=us/1e6; const float ft=float(t); g.clear();
    const double ph=std::fmod(t/4.4,1); const bool bar=ph>.72&&ph<.86?ah(int(std::floor(t*14)),3)>.55:ah(int(std::floor(t*9)),5)>.04;
    for(int y=0;y<36;++y) for(int x=0;x<100;++x) {
        const int i=x+y*100,k=s.kind[i];
        if(k==4) { const float v=clamp(.35f+y/14.f*.5f+(fbm(x*.1f+ft*.05f,y*.3f,2,4)-.5f)*.4f); g.put(x,y,v>.6f?dark:medium,9+band(v,4),p); }
        else if(k==3) {
            if(y<12) { const bool w=x%3==1&&y%2==0&&ah(x,y)>.35; g.put(x,y,w?0x25aa:dark,w?26:band(.62f+(y-8)*.06f,9),p); }
            else { const float d=std::abs(x+.5f-50)/9,v=clamp(1-d*.45f-(14-y)*.08f+(fbm(x*.3f,y*.5f+ft*.3f,2,2)-.5f)*.2f); g.put(x,y,y==15?0x2580:v>.6f?full:dark,13+band(v,7),p); }
        } else if (k == 2) {
            const WallCell &wall = s.walls[bar][i];
            g.put(x, y, wall.glyph, wall.color, p);
        }
    }
    const double yl[]={-1.5,.5,2.5,4.5};
    for(int sd:{-1,1}) for(int j=0;j<4;++j) for(int x=sd<0?0:58;x<=(sd<0?42:99);++x) {
        const double z=3.2*22/std::abs(x+.5-50); if(z>9) continue; const int yy=roundjs(14-yl[j]/z*11); if(yy<0||yy>=36) continue;
        if(s.kind[x+yy*100]==2||j==0||j==3) g.put(x,yy,j==3?0x2580:0x2584,j==0||j==3?8:6,p);
    }
    const int fx=roundjs(43+std::fmod(t*1.6,16)); if(fx>43&&fx<57) {
        g.put(fx,11,0x25cf,57,p); g.put(fx,12,full,57,p); g.put(fx,13,full,57,p); const bool step=int(std::floor(t*4))%2!=0;
        g.put(fx+(step?0:-1),14,0x258c,57,p); g.put(fx+(step?1:0),14,0x2590,57,p);
    }
    for(int c=0;c<2;++c) for(int x=22+c*6;x<=78-c*6;++x) { const double u=(x-50)/double(28-c*6); g.put(x,roundjs(1+c*3+(1-u*u)*2.2),0x2500,58,p); }
    for(int ai=0;ai<5;++ai) {
        const auto &a=signs[ai]; const bool on=ai!=1||bar; const int frame=a.base+(on?4:1),lit=a.base+(on?5:1);
        for(int j=0;j<a.h;++j) for(int i=0;i<a.w;++i) g.put(a.x+i,a.y+j,medium,a.base,p);
        g.hline(a.x+1,a.x+a.w-2,a.y,0x2550,frame,p); g.hline(a.x+1,a.x+a.w-2,a.y+a.h-1,0x2550,frame,p);
        for(int j=1;j<a.h-1;++j) { g.put(a.x,a.y+j,0x2551,frame,p); g.put(a.x+a.w-1,a.y+j,0x2551,frame,p); }
        g.put(a.x,a.y,0x2554,frame,p); g.put(a.x+a.w-1,a.y,0x2557,frame,p); g.put(a.x,a.y+a.h-1,0x255a,frame,p); g.put(a.x+a.w-1,a.y+a.h-1,0x255d,frame,p);
        if(a.kind==1) { int cx=a.x+2; for(int j=0;a.text[j];++j) { const char c=a.text[j],*f=font(c); const int w=c=='M'?5:c=='N'?4:3; for(int y=0;y<5;++y) for(int x=0;x<w;++x) if(f[x+y*w]=='1') g.put(cx+x,a.y+2+y,full,lit,p); cx+=w+1; } }
        else if(a.kind==2) { for(int j=0;a.text[j];++j) { g.put(a.x+1,a.y+2+j,full,a.base+3,p); g.put(a.x+2,a.y+2+j,a.text[j],lit,p); g.put(a.x+3,a.y+2+j,full,a.base+3,p); } g.put(a.x+2,a.y+1,0x2550,frame,p); g.put(a.x+2,a.y+7,0x2550,frame,p); }
        else g.text(a.x+(a.w-int(std::strlen(a.text)))/2,a.y+1,a.text,lit,p);
        g.put(a.x<50?a.x-1:a.x+a.w,a.y+1,0x2550,58,p);
    }
    for (int y = 14; y < 36; ++y) {
        const double phase = y * 2.1 + t * 5;
        const float sine = float(std::sin(phase)), cosine = float(std::cos(phase));
        for (int x = 0; x < 100; ++x) {
            const int i = x + y * 100;
            if (s.kind[i] != 1) continue;
            const int source_y = s.src[i];
            if (source_y < 0) {
                g.put(x, y, medium, 21, p);
                continue;
            }
            const bool puddle = s.puddle[i];
            const float wave = sine * s.ripple_cos[x] + cosine * s.ripple_sin[x];
            const float shifted = wave * (puddle ? 1.f : 1.6f) + .5f;
            int ripple = int(std::floor(shifted));
            const float fraction = shifted - ripple;
            // Preserve the original double precision near integer rounding boundaries.
            if (fraction < 2e-6f || fraction > 1.f - 2e-6f)
                ripple = roundjs(std::sin(phase + x * .15) * (puddle ? 1. : 1.6));
            const int source_x = std::max(0, std::min(99, x + ripple));
            const int source = source_x + source_y * 100, color = g.colors[source];
            if (color < 62 && s.emit[color] >= 0) {
                const uint32_t glyph = g.glyphs[source];
                if (glyph != light && glyph != medium && glyph != '/') {
                    const bool solid = glyph == full || glyph == dark;
                    g.put(x, y, puddle ? (solid ? dark : medium) : (solid ? medium : light), s.emit[color], p);
                    continue;
                }
            }
            const bool line = !puddle && s.floor_stripe[i];
            const float shade = clamp(.15f + (y - 14) / 22.f * .3f + (puddle ? .15f : 0.f));
            g.put(x, y, line ? medium : dark, 20 + band(shade, 5), p);
        }
    }
    for(int y=12;y<29;++y) {
        const int up=29-y; const double cx=70+up*.35+std::sin(t*.9+up*.25)*1.5,wdt=1.5+up*.45;
        for(int x=int(std::floor(cx-wdt*2));x<=cx+wdt*2;++x) {
            const float d=float(std::abs(x-cx)/(wdt*2)); if(d>1) continue; const float n=fbm(x*.18f,y*.35f+ft*1.2f,3,21),v=(1-d)*(n+.4f)*clamp(1.5f-up/15.f);
            if(v>.3f&&!masked(s,x,y)) g.put(x,y,v>.6f?dark:v>.45f?medium:light,53+band(v,4),p);
        }
    }
    for(int j=0;j<7;++j) g.put(67+j,29,j%2?0x2580:0x2584,58,p);
    for(auto &d:s.drops) {
        const double y=std::fmod(d.y+t*d.sp,39)-2; const int x=roundjs(std::fmod(d.x-y*.25,112))-4,yi=int(std::floor(y));
        if(!masked(s,x,yi)) g.put(x,yi,'/',51+(d.near?1:0),p);
        if(d.near&&!masked(s,x+1,yi-1)) g.put(x+1,yi-1,'/',51,p);
    }
    for(int j=0;j<14;++j) { const int cyc=int(std::floor(t*6+j*.37)),sx=int(ah(cyc,j)*100),sy=20+int(ah(cyc,j+50)*16); if(s.kind[sx+sy*100]==1) g.put(sx,sy,ah(cyc,j+9)>.5?'o':0xb0,52,p); }
    g.finish(out); return true;
}
}
} // namespace
extern "C" {
extern const iscreen_scene_program_t iscreen_scene_cyberpunk_alley={"cyberpunk-alley",sizeof(alley::State),alley::reset,alley::render};
extern const iscreen_scene_program_t iscreen_scene_neon_city_rain={"neon-city-rain",sizeof(neon::State),neon::reset,neon::render};
extern const iscreen_scene_program_t iscreen_scene_nyc_skyline_night={"nyc-skyline-night",sizeof(nyc::State),nyc::reset,nyc::render};
extern const iscreen_scene_program_t iscreen_scene_paris_rooftops={"paris-rooftops",sizeof(paris::State),paris::reset,paris::render};
extern const iscreen_scene_program_t iscreen_scene_tokyo_crossing={"tokyo-crossing",sizeof(tokyo::State),tokyo::reset,tokyo::render};
}
