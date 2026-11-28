/*
 * Native ports of Studio India glyph landscapes. Original random streams and draw order.
 * Durations: Ganges 18000, Hawa Mahal 24000, Kerala 24000 ms.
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
constexpr double TAU=6.28318530717958647692;
namespace hawa {
struct State { Grid<96,38> g; Palette p; uint32_t ch[3648]; uint8_t kind[3648]; float value[3648]; double flock[16][4]; };
void reset(void *m) {
    State &s=*static_cast<State *>(m); s.g.reset(); s.p.n=0;
    s.p.grad({0x3a7ac8,0x6aa4e0,0xa8cef0,0xf4e4c8},10); s.p.add({0xfff0c0,0xffffff});
    s.p.grad({0x7a2e3a,0xa8464e,0xd0686a,0xea8c80,0xffb8a0,0xffd8c0},12);
    s.p.add({0x3a141e,0x6a2a34,0xe8c8b8,0xfff4ea}); s.p.grad({0x6a5040,0xa88870,0xd0b498},5); s.p.add({0x5a5a68,0xc8ccd8});
    std::memset(s.ch,0,sizeof s.ch);
    const auto put=[&](int x,int y,uint32_t ch,int k,double v) { if(x<0||x>=96||y<0||y>=38) return; int i=x+y*96; s.ch[i]=ch;s.kind[i]=uint8_t(k);s.value[i]=float(v); };
    const int storeys[][2]={{42,6},{38,6},{32,5},{25,5},{17,4}}; int y1=33;
    for(int st=0;st<5;++st) { const int hw=storeys[st][0],y0=y1-storeys[st][1];
        for(int y=y0;y<y1;++y) for(int x=48-hw;x<=48+hw;++x) {
            const int lx=x-(48-hw),bay=lx/4,bx=lx%4,by=(y-y0)%3;
            const double lit=.45+(1-(x-48+hw)/double(2*hw))*.25+(bay%2==0?.08:-.04)-st*.02;
            if(y==y0) put(x,y,0x2584,2,0);
            else if(bx==3) put(x,y,full,0,lit-.18);
            else if(by==1) put(x,y,bx==1?0x2580:0x2584,0,lit+(bx==0?.15:-.05));
            else if(by==2) put(x,y,bx==1?medium:full,bx==1?1:0,bx==1?0:lit+(bx==0?.1:-.1));
            else put(x,y,bx==1?dark:full,bx==1?1:0,bx==1?1:lit);
        }
        for(int x=48-hw+1;x<=48+hw-1;x+=4) { put(x,y0-1,0x2584,0,.7);put(x+1,y0-1,full,0,.8);put(x+2,y0-1,0x2584,0,.55);put(x+1,y0-2,0x25b2,0,.75); }
        y1=y0-1;
    }
    for(int j=0;j<4;++j) for(int x=41+j*2;x<=55-j*2;++x) put(x,y1-j,j==3?0x25b2:full,0,.65+(48-x)*.03);
    put(45,y1-1,medium,1,0);put(51,y1-1,medium,1,0);
    for(int y=33;y<35;++y) for(int x=4;x<=92;++x) { int a=(x-4)%6;put(x,y,full,a>1&&a<5&&y>33?1:0,a>1&&a<5?1:.4); }
    // Background-only cells reuse the palace metadata arrays. Cache static
    // terms with the original float expression and rounding order.
    for(int y=0;y<38;++y) for(int x=0;x<96;++x) {
        const int i=x+y*96;
        if(s.ch[i]) continue;
        if(y>=35) {
            const float v=clamp(.4f+(y-33)*.08f+noise(x*.3f,float(y),3)*.3f-(x/96.f)*.2f);
            s.kind[i]=uint8_t(28+band(v,5));
        } else {
            const float d=std::hypot((x-12)/2.f,float(y-3));
            s.kind[i]=uint8_t(d<3?10+(d<2?1:0):0);
            s.value[i]=y/33.f*.7f+std::exp(-d/10)*.6f;
        }
    }
    Random r={29}; for(auto &b:s.flock) { b[0]=r.next()*TAU;b[1]=(r.next()-.5)*8;b[2]=(r.next()-.5)*4;b[3]=r.next()*TAU; }
}
bool render(void *m,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(m);auto &g=s.g;const double t=us/1e6;g.clear();const float ft=float(t);
    for(int y=0;y<38;++y) for(int x=0;x<96;++x) {
        const int i=x+y*96;
        if(s.ch[i]) continue; // Opaque palace writes cover this background.
        if(s.kind[i]) {g.put(x,y,full,s.kind[i],s.p);continue;}
        const float v=clamp(s.value[i]+(fbm(x*.04f-ft*.04f,y*.3f,3,2)-.5f)*.2f);
        g.put(x,y,v>.4f?full:dark,band(v,10),s.p);
    }
    const double morning=.06*std::sin(t*.3),sweep=std::fmod(t*6,140);
    for(int x=0;x<96;++x) {
        const double q=(x-sweep+20)/8.,shine=std::exp(-q*q)*.12;
        for(int y=0;y<38;++y) {
            const int i=x+y*96;
            if(!s.ch[i]) continue;
            const int co=s.kind[i]==0?12+band(float(s.value[i]+morning+shine),12):s.kind[i]==1?24+band(s.value[i],2):27;
            g.put(x,y,s.ch[i],co,s.p);
        }
    }
    const double fx=48+std::sin(t*.25)*30,fy=9+std::sin(t*.4)*4;
    for(const auto &b:s.flock) {const double a=b[0]+t*.6,x=fx+std::cos(a)*9+b[1],y=fy+std::sin(a)*3+b[2];const bool up=std::sin(t*10+b[3])>0;
        g.point(x,y,up?0x2572:0x2571,34,s.p);g.point(x+1,y,up?0x2571:0x2572,34,s.p);}
    g.finish(out);return true;
}
}
namespace ganges {
struct State { Grid<100> g; Palette p; uint32_t ch[3600]; uint8_t co[3600]; double lamps[46][4],birds[6][4]; };
double bank(double x) {return 16+std::max(0.,(56-x)*.3);}
void reset(void *m) {
    State &s=*static_cast<State *>(m);s.g.reset();s.p.n=0;
    s.p.grad({0x2a1c4e,0x6a2e6a,0xc04a6a,0xf0805a,0xffc070,0xffe6a8},14);s.p.add({0xffd27a,0xfff4d0});
    s.p.grad({0x1e1838,0x4a2a52,0x9a4a5e,0xe07a5a,0xffb870},12);s.p.grad({0x3a1e2a,0x6a3a3a,0xa8604a,0xe09a6a,0xf8c890},10);
    s.p.add({0x4a3030,0x8a5a48,0xc89068,0x1e1018,0xffb040,0xff7a1a,0x1a0e10,0x4a2a1e,0x7a4a2a,0xff9a2a,0xffe08a,0xfffbe0,0xc09078,0xe0b090,0x2a1a2a});
    std::memset(s.ch,0,sizeof s.ch);Random r={13};
    const auto put=[&](int x,int y,uint32_t ch,int co){if(x>=0&&x<100&&y>=0&&y<36){s.ch[x+y*100]=ch;s.co[x+y*100]=uint8_t(co);}};
    for(int x=0;x<58;) {
        const int w=4+int(r.next()*6);const bool temple=r.next()<.28;const int base=int(std::floor(bank(x+w/2.)))-5;
        const int h=std::max(3,int(std::floor((7+r.next()*8)*(1-x/90.))));const double lit=.35+r.next()*.4;
        for(int i=0;i<w&&x+i<60;++i) {
            const int xi=x+i;const double side=i/double(w-1);
            for(int y=base-h;y<base+1;++y) {if(y<0) continue;const bool win=i%2==1&&i<w-1&&(y-base)%2==0&&y>base-h+1&&y<base;
                put(xi,y,win?0x25aa:full,win?41+(r.next()<.2?1:0):28+band(float(lit+side*.3),10));}
            if(temple) {const int sp=int(std::floor((w/2.-std::abs(i-(w-1)/2.))*1.6))+1;
                for(int j=1;j<=sp;++j) if(base-h-j>=0) put(xi,base-h-j,full,28+band(float(lit+side*.35+.1),10));
                if(std::abs(i-(w-1)/2.)<.6) {const int y=base-h-sp-1;if(y>=1){put(xi,y,0x2502,37);put(xi+1,y-1,0x25b6,43);}}
            }
        }x+=w;
    }
    for(auto &l:s.lamps){l[0]=r.next();l[1]=17+r.next()*18;l[2]=.6+r.next()*1.2;l[3]=r.next()*TAU;}
    for(auto &b:s.birds){b[0]=r.next()*120;b[1]=2+r.next()*8;b[2]=2+r.next()*2;b[3]=r.next()*TAU;}
}
bool render(void *m,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(m);auto &g=s.g;auto &p=s.p;const double t=us/1e6;const float ft=float(t);g.clear();
    const float rise=.5f+.5f*std::sin(ft*.15f);
    for(int y=0;y<15;++y) for(int x=0;x<100;++x) {
        const float d=std::hypot((x-74)/2.f,float(y-14)),haze=fbm(x*.03f+ft*.03f,y*.35f,3,2);
        const float v=clamp(std::pow(y/15.f,1.2f)*.75f+std::exp(-d/12)*(.4f+rise*.15f)+(haze-.5f)*.3f);
        g.put(x,y,d<4.5f?full:v>.3f?full:dark,d<4.5f?14+(d<3?1:0):band(v,14),p);
    }
    for(int x=0;x<100;++x) g.put(x,15,x%7==3?0x2584:0x2580,50+(x>60?1:0),p);
    for(int y=16;y<36;++y) {const float d=(y-15)/21.f;for(int x=0;x<100;++x){
        const float w=fbm(x*.06f-ft*.15f,y*.6f+ft*.1f,3,5),q=(x-74)/(3+d*10);
        const float path=std::exp(-q*q)*(.5f+.5f*std::sin(ft*2.4f+x*.7f+y*1.4f));
        if(path>.45f&&w>.4f) {g.put(x,y,path>.75f?full:dark,14+(path>.75f?1:0),p);continue;}
        const float v=clamp(.85f-d*.8f+(w-.5f)*.6f+std::exp(-std::abs(x-74)/20.f)*.15f);g.put(x,y,w>.58f?dark:full,16+band(v,12),p);
    }}
    for(int x=0;x<62;++x) {const double wl=bank(x);for(int y=std::max(0,int(std::floor(wl))-5);y<std::min(36.,std::ceil(wl));++y){const int k=int(std::floor(wl))-y;g.put(x,y,k%2?0x2580:full,40,p);}}
    for(int i=0;i<3600;++i) if(s.ch[i]) g.put(i%100,i/100,s.ch[i],s.co[i],p);
    for(int x=0;x<58;++x){const int wl=int(std::ceil(bank(x)));for(int k=0;k<4;++k){const int y=wl+k;if(y<36&&std::sin(x*.8+y*2+t*3)>-.2)g.put(x,y,medium,30,p);}}
    for(const auto &l:s.lamps){const double x=std::fmod(l[0]*140+t*l[2],140)-20+(l[1]-15)*.4;
        if(x<bank(0)&&l[1]<bank(std::max(0.,x))+1)continue;
        if(l[1]<bank(std::max(0.,std::min(99.,x)))+.5)continue;
        g.point(x,l[1],0x25cf,49,p);g.point(x,l[1]+1,medium,47,p);}
    const double boats[][4]={{.1,20,.9,1},{.55,24,1.3,1.2},{.3,30,1.8,1.6},{.8,18,.6,.8}};
    for(const auto &b:boats){const int len=roundjs(7*b[3]);const double bx=std::fmod(b[0]*150+t*b[2],150)-25,by=b[1];
        if(by<bank(std::max(0.,std::min(99.,bx+len/2.)))+1)continue;
        g.point(bx,by-1,0x2584,46,p);for(int i=1;i<len-1;++i)g.point(bx+i,by-1,full,46,p);g.point(bx+len-1,by-1,0x2584,46,p);
        for(int i=1;i<len-1;++i) {g.point(bx+i,by,0x2580,44,p);}
        const double mid=bx+len/2;
        g.point(mid,by-2,0x25b2,44,p);g.point(mid,by-3,0x25cf,44,p);g.point(mid+2+roundjs(std::sin(t*2+b[0]*9)),by,0x2572,46,p);
        for(int i=0;i<len;++i)if((i+int(std::floor(t*3)))%2)g.point(bx+i,by+1,light,44,p);
    }
    for(const auto &b:s.birds){const double x=std::fmod(b[0]+t*b[2],120)-10,y=b[1]+std::sin(t*.8+b[3]);const uint32_t ch=std::sin(t*9+b[3])>0?'v':'-';g.point(x,y,ch,52,p);g.point(x+1,y,ch,52,p);}
    g.finish(out);return true;
}
}
namespace kerala {
struct State { Grid<100> g; Palette p; float far[100]; double crowns[14][2],weeds[14][3]; };
void reset(void *m) {
    State &s=*static_cast<State *>(m);s.g.reset();s.p.n=0;
    s.p.grad({0x3a78b8,0x78aad8,0xc8dce4,0xf8e4b0},10);s.p.add({0x123018,0x1e4a24,0x2e6a30});
    s.p.grad({0x0e2e2a,0x1e4e44,0x3a7a68,0x7aaea0,0xc8dcc8},12);s.p.grad({0x0a3214,0x1a5a22,0x3a8a2e,0x7cc048},6);s.p.add({0x3a2a1a,0x6a5030});
    s.p.grad({0x8a5a20,0xc08a38,0xe8b860,0xffe09a},6);s.p.add({0x1e0e06,0x3e2010,0x6a3a1a,0x120a06,0xffc860,0x1a3a14,0x2e5a1e,0x4a7a2a,0xa8c8c0,0xe8f4f0});
    // Keep source float32 terrain boundaries; double setup avoids ceil changes.
    const auto nd=[](double x,double y,int seed) {
        const int ix=int(std::floor(x)),iy=int(std::floor(y));double u=x-ix,v=y-iy;u*=u*(3-2*u);v*=v*(3-2*v);
        const double a=hash(ix,iy,seed)/4294967296.,b=hash(ix+1,iy,seed)/4294967296.,c=hash(ix,iy+1,seed)/4294967296.,d=hash(ix+1,iy+1,seed)/4294967296.;
        return a+(b-a)*u+(c+(d-c)*u-a-(b-a)*u)*v;
    };
    for(int x=0;x<100;++x)s.far[x]=float(11-2.5*(nd(x*.12,1,4)*4+nd(x*.24,2,21)*2+nd(x*.48,4,38))/7);
    Random r={8};for(auto &c:s.crowns){c[0]=int(r.next()*100);c[1]=8-int(r.next()*3);}
    for(auto &w:s.weeds){w[0]=r.next()*140;w[1]=17+r.next()*18;w[2]=.5+r.next();}
}
void palm(State &s,double bx,double by,double lean,int h,double ph,double t) {
    auto &g=s.g;auto &p=s.p;const double sway=std::sin(t*1.1+ph)*.5;double tx=bx,ty=by;
    for(int j=0;j<h;++j){const double f=j/double(h);tx=bx+lean*j*(.6+f)+f*f*sway;ty=by-j*.8;g.point(tx,ty,full,31+j%2,p);g.point(tx+(lean<0?-1:1),ty,dark,31,p);}
    for(int k=0;k<9;++k){const double a=k/9.*TAU+.3+std::sin(t*1.4+k+ph)*.07;const int len=8+k%3;
        const double ca=std::cos(a),sa=std::sin(a);
        for(int j=1;j<=len;++j){const double x=tx+ca*j*1.7+sway*j*.08,y=ty+sa*j*.45+.04*j*j;const int co=25+band(float(.2+(1-j/double(len))*.5+(sa<0?.3:0)),6);g.point(x,y,full,co,p);if(j>2&&j<len-1)g.point(x,y+1,dark,25,p);}
    }
}
bool render(void *m,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(m);auto &g=s.g;auto &p=s.p;const double t=us/1e6;const float ft=float(t);g.clear();
    for(int y=0;y<13;++y)for(int x=0;x<100;++x){const float v=clamp(y/13.f*.9f+(fbm(x*.04f-ft*.03f,y*.3f,3,2)-.5f)*.3f);g.put(x,y,v>.4f?full:dark,band(v,10),p);}
    for(int x=0;x<100;++x)for(int y=int(std::ceil(s.far[x]));y<=13;++y)g.put(x,y,noise(x*.5f,float(y),2)>.6f?dark:full,12,p);
    for(const auto &c:s.crowns){const int x=int(c[0]),y=int(c[1]);for(int j=y;j<s.far[x];++j)g.put(x,j,0x2502,31,p);
        const uint32_t crown[]={0x2572,0x2584,full,0x2584,0x2571};for(int j=0;j<5;++j)g.put(x-2+j,y,crown[j],12,p);
        g.put(x-3,y+1,0x2571,12,p);g.put(x-2,y+1,' ',12,p);g.put(x+2,y+1,' ',12,p);g.put(x+3,y+1,0x2572,12,p);}
    for(int y=14;y<36;++y){const float d=(y-13)/23.f;for(int x=0;x<100;++x){const float w=fbm(x*.06f+ft*.08f,y*.7f,3,6),rip=std::sin(x*.25f+y*1.6f-ft*1.2f+w*3);
        const float v=y<18?clamp(.1f+(w-.5f)*.4f+(y-13)*.03f):clamp(.35f+d*.35f+(w-.5f)*.5f);
        g.put(x,y,rip>.85f?0x2580:w>.6f?dark:full,13+band(v+(rip>.85f?.25f:0),12),p);}}
    for(const auto &w:s.weeds){const double x=std::fmod(w[0]+t*w[2]*.6,140)-20;g.point(x,w[1],0x2584,28,p);g.point(x+1,w[1],full,28,p);g.point(x+2,w[1],0x2584,28,p);g.point(x+1,w[1]-1,0x2022,30,p);}
    const double bx=std::fmod(t*3.2+46,140)-34;const int by=25;
    for(int k=0;k<18;++k){const double x=bx-2-k*1.6,y=by+4+(k%2?.6:-.3)*(k/6.);g.point(x,y,0x2248,47+(k<6?1:0),p);g.point(x,y+k/7.+1,'~',47,p);}
    static const uint32_t boat0[]={32,32,32,32,32,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,32,32,32,32,32,32,32};
    static const uint32_t boat1[]={32,32,32,9604,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9608,9604,32,32,32,32,32};
    static const uint32_t boat2[]={32,9604,9608,9608,9619,9608,9619,9608,9619,9608,9619,9608,9619,9608,9619,9608,9619,9608,9619,9608,9619,9608,9608,9608,9604,32,32,32,32};
    static const uint32_t boat3[]={9616,9608,32,9642,32,9608,32,9642,32,9608,32,9642,32,9608,32,9642,32,9608,32,9642,32,9608,32,9642,32,9608,9608,9612,32,32};
    static const uint32_t boat4[]={9600,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9604,9600};
    const uint32_t *boat[]={boat0,boat1,boat2,boat3,boat4};const int lengths[]={29,29,29,30,29};
    for(int j=0;j<5;++j){for(int i=0;i<lengths[j];++i){const uint32_t ch=boat[j][i];if(ch==' '&&!(j==3&&i>0&&i<26))continue;int co;
        if(j<=2)co=33+(ch==dark?1:band(float(.5+(2-j)*.2-i*.01),6));
        else if(j==3)co=ch==0x25aa?42+((int(std::floor(t*.5))+i)%3==0?1:0):ch==' '?39:41;
        else co=41;
        g.point(bx+i,by+j,ch==' '?full:ch,co,p);}
        if(j==4)for(int i=1;i<lengths[j]-1;++i)if(std::sin(i*.9+t*3)>-.3)g.point(bx+i,by+5,medium,41,p);
    }
    for(int x=0;x<18;++x)for(int y=int(std::floor(33-x*.35));y<36;++y)g.put(x,y,full,44+band(.3f+noise(x*.4f,float(y),7)*.7f,3),p);
    for(int x=84;x<100;++x)for(int y=int(std::floor(33-(x-84)*.3));y<36;++y)g.put(x,y,full,44+band(.3f+noise(x*.4f,float(y),7)*.7f,3),p);
    palm(s,3,35,.45,30,0,t);palm(s,13,34,.8,24,2,t);palm(s,96,34,-.6,28,4,t);
    g.finish(out);return true;
}
}
} // namespace
extern "C" {
extern const iscreen_scene_program_t iscreen_scene_ganges_dawn={"ganges-dawn",sizeof(ganges::State),ganges::reset,ganges::render};
extern const iscreen_scene_program_t iscreen_scene_kerala_backwaters={"kerala-backwaters",sizeof(kerala::State),kerala::reset,kerala::render};
extern const iscreen_scene_program_t iscreen_scene_hawa_mahal_morning={"hawa-mahal-morning",sizeof(hawa::State),hawa::reset,hawa::render};
}
