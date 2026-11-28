/*
 * Native ports of Studio library/pieces/{retro-synth-sunset,northern-lights,
 * snowy-cabin,rainy-window}.js. Procedural only; original seeds and layer order.
 * Float per-cell noise, double seeded geometry and discrete moving boundaries.
 * Caller-owned, bounded state; no allocation or stored animation assets.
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
#include <algorithm>

namespace {
constexpr double TAU=6.28318530717958647692;
float clamp(float v) { return v<0?0:v>1?1:v; }
int band(float v,int n) { return v<=0?0:v>=1?n-1:int(v*n); }
uint32_t hash(int x,int y,int seed) {
    uint32_t h=uint32_t(x)*374761393u+uint32_t(y)*668265263u+uint32_t(seed)*2147483647u;
    h=(h^(h>>13))*1274126177u; return h^(h>>16);
}
template<class T> T noise(T x,T y,int seed) {
    const int ix=int(std::floor(x)),iy=int(std::floor(y));
    T u=x-ix,v=y-iy; u*=u*(3-2*u); v*=v*(3-2*v);
    const T a=T(hash(ix,iy,seed))/T(4294967296.0),b=T(hash(ix+1,iy,seed))/T(4294967296.0);
    const T c=T(hash(ix,iy+1,seed))/T(4294967296.0),d=T(hash(ix+1,iy+1,seed))/T(4294967296.0);
    const T top=a+(b-a)*u; return top+(c+(d-c)*u-top)*v;
}
template<class T> T fbm(T x,T y,int oct,int seed) {
    T sum=0,amp=T(.5),norm=0;
    for(int i=0;i<oct;++i) { sum+=amp*noise(x,y,seed+i*17); norm+=amp; amp*=T(.5); x*=2; y*=2; }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() {
        a+=0x6d2b79f5u; uint32_t t=(a^(a>>15))*(a|1u);
        t^=t+(t^(t>>7))*(t|61u); return double(t^(t>>14))/4294967296.0;
    }
};
template<size_t N> void gradient(uint32_t *out,int n,const uint32_t (&stops)[N]) {
    for(int i=0;i<n;++i) {
        const double t=double(i)/(n-1)*(N-1); const int j=std::min(int(N)-2,int(t)); out[i]=0;
        for(int sh=0;sh<=16;sh+=8) {
            const int a=(stops[j]>>sh)&255,b=(stops[j+1]>>sh)&255;
            out[i]|=uint32_t(std::floor(a+(b-a)*(t-j)+.5))<<sh;
        }
    }
}
enum Glyph { light,medium,dark,full,plus,dot,period,slash,backslash,underscore,
    horizontal,vertical,cross,upper,lower,bullet,disc,triangle,logs,broken,
    lettero,degree,rightblock,leftblock,glyph_count };
const uint32_t glyphs[]={0x2591,0x2592,0x2593,0x2588,'+',0xb7,'.','/','\\','_',
    0x2500,0x2502,0x253c,0x2580,0x2584,0x2022,0x25cf,0x25bc,0x2550,0x254e,
    'o',0xb0,0x2590,0x258c};
Glyph shade(float v) { return Glyph(band(v,4)); }
template<int W> struct Grid {
    iscreen_scene_cell_t cells[W*36];
    float ink[glyph_count];
    void reset() { for(int i=0;i<glyph_count;++i) ink[i]=iscreen_scene_ink(glyphs[i]); }
    void put(int x,int y,Glyph ch,uint32_t rgb) {
        if(x>=0&&x<W&&y>=0&&y<36) cells[x+y*W]={rgb,ink[ch]};
    }
    void point(double x,double y,Glyph ch,uint32_t rgb) { put(int(std::floor(x)),int(std::floor(y)),ch,rgb); }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone={W,36,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,out);
    }
};
struct Star { int x,y; double phase; };

namespace retro {
struct State { Grid<100> g; uint32_t p[42]; Star stars[45]; int mtn[100]; };
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t sky[]={0x0a0420,0x1e0a44,0x4a0e6a,0x8a1a7a,0xd0307a,0xff6a6a};
    const uint32_t sun[]={0xffe85a,0xffb03a,0xff6a4a,0xff2a7a,0xd0108a};
    const uint32_t floor[]={0x0c0220,0x1c0638,0x2c0a50,0x3a0e60};
    const uint32_t grid[]={0x6a1a8a,0xc02ad0,0xff4af0,0xffb0ff};
    const uint32_t mtn[]={0x0e0420,0x1a0834,0x2a0c4a,0xff4ad0,0x4af0ff};
    gradient(s.p,14,sky); gradient(s.p+14,10,sun); std::memcpy(s.p+24,mtn,sizeof mtn);
    gradient(s.p+29,4,floor); gradient(s.p+33,5,grid);
    s.p[38]=0x2ab8e0; s.p[39]=0x8af6ff; s.p[40]=0xffd0ff; s.p[41]=0xffffff;
    Random r={80};
    for(Star &a:s.stars) { a.x=int(r.next()*100); a.y=int(r.next()*12); a.phase=r.next()*6.28; }
    for(int x=0;x<100;++x) {
        const double d=std::abs(x-50),ridge=fbm(x*.07,2.0,3,6)*9+(d>18?(d-18)*.12:0);
        s.mtn[x]=int(std::floor(21-std::max(0.0,ridge-(d<20?(20-d)*.45:0))+.5));
    }
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory); const double seconds=us/1e6; const float t=float(seconds);
    for(int y=0;y<21;++y) for(int x=0;x<100;++x) {
        const float n=fbm(x*.04f+t*.02f,y*.2f,2,3);
        const float v=clamp(std::pow(y/21.f,1.3f)+(n-.5f)*.15f);
        s.g.put(x,y,v>.6f?dark:v>.3f?medium:light,s.p[band(v,14)]);
    }
    for(const Star &a:s.stars) { const double tw=std::sin(seconds*2+a.phase);
        if(tw>-.2) s.g.put(a.x,a.y,tw>.8?plus:dot,s.p[40+(tw>.8)]);
    }
    for(int y=2;y<21;++y) for(int x=28;x<=72;++x) {
        const double d=std::hypot((x-50)/2.0,double(y-13))/11;
        if(d>1) { if(d<1.25&&(1.25-d)*4>.3) s.g.put(x,y,light,s.p[17]); continue; }
        const double u=(y-2)/22.0;
        if(u>.3&&std::fmod(y+seconds*1.2,3.2)<(u-.3)*4.2) continue;
        s.g.put(x,y,d>.95?dark:full,s.p[14+std::min(9,int(u*10))]);
    }
    for(int x=0;x<100;++x) {
        for(int y=s.mtn[x];y<21;++y) {
            const bool wire=std::abs(std::fmod(x*.25+(21-y)*(x<50?.5:-.5),2.0))<.25;
            s.g.put(x,y,wire?dot:full,s.p[24+(wire?4:y-s.mtn[x]<2?2:1)]);
        }
        const int a=s.mtn[std::max(0,x-1)],b=s.mtn[x];
        s.g.put(x,b,a<b?backslash:a>b?slash:underscore,s.p[27]);
    }
    for(int y=21;y<36;++y) {
        const double dy=y-21+.5,z=18/dy,zf=std::fmod(std::fmod(z+seconds*1.6,1.0)+1,1.0);
        const bool hline=zf<.06*(1+dy*.2); const float near=(y-21)/15.f;
        for(int x=0;x<100;++x) {
            const double xf=std::fmod(std::fmod((x-50)/dy*.9+.5,1.0)+1,1.0),vw=.45/dy;
            const bool vline=xf<vw||xf>1-vw;
            const float glow=std::exp(-(y-21)*.35f),sheen=std::exp(-std::pow((x-50)/14.f,2.f))*glow;
            if(hline&&vline) s.g.put(x,y,cross,s.p[37]);
            else if(hline) s.g.put(x,y,horizontal,s.p[33+std::min(4,int(2+near*3))]);
            else if(vline) s.g.put(x,y,std::abs(x-50)<2?vertical:x<50?slash:backslash,s.p[33+std::min(4,int(1+near*3))]);
            else s.g.put(x,y,sheen>.35f?medium:dark,s.p[sheen>.35f?18:29+std::min(3,int(glow*3+near*1.5f))]);
        }
    }
    for(int x=0;x<100;++x) s.g.put(x,21,upper,s.p[38+(std::abs(x-50)<30)]);
    s.g.finish(out); return true;
}
}

namespace northern {
struct State {
    Grid<96> g; uint32_t p[40]; Star stars[70]; uint8_t trees[96*25];
    float aur[96*25],height[96*25];
};
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset(); std::memset(s.trees,0,sizeof s.trees);
    const uint32_t sky[]={0x030614,0x0a1630,0x14385a,0x2a6a72},aur[]={0x0c3b3a,0x139a6a,0x3cf08e,0xb4ffd2};
    const uint32_t top[]={0x1c2350,0x5a3a8c,0xc06ad0},snow[]={0x3a4a6a,0x7d93b8,0xc8d8f0,0xf4f8ff};
    const uint32_t ice[]={0x08142a,0x14284a,0x2a4870};
    gradient(s.p,8,sky); gradient(s.p+8,8,aur); gradient(s.p+16,5,top);
    s.p[21]=0x8fa6c8; s.p[22]=0xf2f6ff; gradient(s.p+23,6,snow);
    s.p[29]=0x02070c; s.p[30]=0x08141e; s.p[31]=0x3a5a6a; gradient(s.p+32,5,ice);
    s.p[37]=0x0f4a44; s.p[38]=0x1f8a66; s.p[39]=0x4cc89a;
    Random r={5};
    for(Star &a:s.stars) { a.x=int(r.next()*96); a.y=int(r.next()*20); a.phase=r.next()*TAU; }
    for(int px=-2;px<98;px+=5+int(r.next()*5)) {
        const int h=6+int(r.next()*9)+(std::abs(px-48)<14?-2:0);
        for(int j=0;j<h;++j) {
            const int y=24-j,half=int(std::floor((h-j)*.38));
            for(int i=-half;i<=half;++i) {
                const int x=px+i; if(x<0||x>=96||y<0) continue;
                const bool snowy=((h-j)%3==1&&std::abs(i)==half&&half>0)||j==h-1;
                if(s.trees[x+y*96]!=1) s.trees[x+y*96]=snowy?2:1;
            }
        }
    }
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory); const double seconds=us/1e6; const float t=float(seconds);
    std::memset(s.aur,0,sizeof s.aur);
    for(int c=0;c<3;++c) for(int x=0;x<96;++x) {
        const float base=9+c*4+5*(fbm(x*.022f+t*.05f+c*9,c*3+t*.03f,3,c)-.5f)*2+std::sin(x*.07f+t*.4f+c*2)*2;
        const float rays=std::pow(fbm(x*.3f+t*.6f*(c%2?-1:1),t*.25f+c*7,2,11+c),1.6f)*2.2f;
        const float str=(.6f+.4f*std::sin(x*.04f-t*.3f+c))*(c==1?1:.75f);
        for(int y=0;y<24;++y) {
            const float up=base-y,f=up>=0?std::exp(-up/(5+c*1.5f)):std::exp(up*1.3f),v=f*rays*str;
            const int i=x+y*96; if(v>s.aur[i]) { s.aur[i]=v; s.height[i]=clamp(up/10); }
        }
    }
    for(int y=0;y<=24;++y) for(int x=0;x<96;++x) {
        const int i=x+y*96; const float a=s.aur[i];
        if(a>.18f) s.g.put(x,y,shade(a),s.p[s.height[i]>.55f?16+band(clamp(a*.9f+.1f),5):8+band(clamp(a*.85f),8)]);
        else { const float v=clamp(std::pow(y/24.f,2.2f)*1.05f+a*2);
            s.g.put(x,y,v>.55f?medium:light,s.p[a>.08f?8:band(v,8)]); }
    }
    for(const Star &a:s.stars) {
        if(s.aur[a.x+a.y*96]>.25f) continue;
        const double tw=std::sin(seconds*2+a.phase);
        s.g.put(a.x,a.y,tw>.6?plus:tw>-.2?dot:period,s.p[21+(tw>.6)]);
    }
    for(int y=24;y<27;++y) for(int x=0;x<96;++x) {
        const float v=clamp(.55f+(noise(x*.2f,float(y),2)-.5f)*.5f-(y-24)*.08f);
        s.g.put(x,y,shade(.5f+v*.5f),s.p[23+band(v,6)]);
    }
    for(int x=0;x<96;++x) {
        const double top=21-4*fbm(x*.04,2.0,3,12);
        for(int y=int(std::ceil(top));y<24;++y) {
            const float a=s.aur[x+std::max(0,int(std::floor(top))-4)*96];
            const float v=clamp(.35f+float(y-top)*.05f+a*.4f+(noise(x*.3f,float(y),6)-.5f)*.3f);
            s.g.put(x,y,full,s.p[23+band(v,6)]);
        }
    }
    for(int y=0;y<=24;++y) for(int x=0;x<96;++x) {
        const int m=s.trees[x+y*96]; if(m) s.g.put(x,y,m==2?dark:full,s.p[m==2?31:29+((x+y)%4==0)]);
    }
    for(int y=27;y<36;++y) for(int x=0;x<96;++x) {
        const float a=s.aur[x+(50-y)*96],d=(y-27)/9.f;
        if(std::abs(noise(x*.12f,y*.5f,31)-.5f)<.03f) { s.g.put(x,y,horizontal,s.p[26]); continue; }
        if(a>.25f&&noise(x*.5f,y*2+t*.5f,8)>.3f) s.g.put(x,y,a>.6f?dark:medium,s.p[37+band(clamp(a*.8f),3)]);
        else { const float v=clamp(.3f+d*.5f+(noise(x*.08f,y*.6f,17)-.5f)*.6f);
            s.g.put(x,y,v>.6f?medium:dark,s.p[32+band(v,5)]); }
    }
    for(int x=0;x<96;++x) {
        const double top=34-std::max(0.0,5-x*.25)-std::max(0.0,(x-76)*.25)+noise(x*.2,1.0,3);
        for(int y=int(std::floor(top));y<36;++y) s.g.put(x,y,full,s.p[23+band(clamp(float(.95-(y-top)*.12)),6)]);
    }
    s.g.finish(out); return true;
}
}
namespace cabin {
struct Flake { double x,y,speed,phase; bool big; };
struct State { Grid<96> g; uint32_t p[45]; Star stars[25]; int pineX[32],pineH[32],pines; Flake flakes[150]; };
void pine(State &s,int px,int base,int h,float shade) {
    for(int j=0;j<h;++j) {
        const int y=base-j;
        const int half=int(std::floor(double(h-j)/h*h*.42*(.75+.25*((h-j)%3)/2)));
        for(int i=-half;i<=half;++i) {
            const bool snowy=((h-j)%3==0&&i<half-1)||j==h-1;
            s.g.put(px+i,y,snowy?dark:full,s.p[snowy?10+band(.55f+shade*.3f,8):22+(i<0?0:2)]);
        }
    }
    s.g.put(px,base+1,full,s.p[25]); s.g.put(px,base,full,s.p[25]);
}
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t sky[]={0x121638,0x2c2c62,0x5a4280,0xa8608a,0xf0967a},snow[]={0x3a4878,0x6a7cb0,0xa8b8e0,0xe4ecff};
    const uint32_t warm[]={0xa8708a,0xe8a070,0xffd08a},log[]={0x2a140c,0x4a2614,0x6e3a1c,0x8a5028};
    const uint32_t win[]={0xd87a20,0xffb040,0xffe08a},smoke[]={0x5a5878,0x8a86a8,0xb8b4cc};
    gradient(s.p,10,sky); gradient(s.p+10,8,snow); gradient(s.p+18,4,warm);
    s.p[22]=0x07121a; s.p[23]=0x10242a; s.p[24]=0x1c3a38; gradient(s.p+25,5,log);
    s.p[30]=0x22141a; s.p[31]=0x3a2024; gradient(s.p+32,4,win);
    s.p[36]=0x3a3a48; s.p[37]=0x5a5a6a; gradient(s.p+38,5,smoke); s.p[43]=0xc8d4f0; s.p[44]=0xffffff;
    Random r={17};
    for(Star &a:s.stars) { a.x=int(r.next()*96); a.y=int(r.next()*7); a.phase=r.next()*TAU; }
    s.pines=0;
    for(int x=1;x<96;x+=3+int(r.next()*4)) if(x<30||x>66) {
        s.pineX[s.pines]=x; s.pineH[s.pines++]=4+int(r.next()*4);
    }
    for(Flake &a:s.flakes) { a.x=r.next()*96; a.y=r.next()*36; a.speed=1.5+r.next()*2.5; a.phase=r.next()*TAU; a.big=r.next()<.35; }
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory); const double seconds=us/1e6; const float t=float(seconds);
    const float flick=.85f+.15f*std::sin(t*7)*std::sin(t*2.3f);
    for(int y=0;y<20;++y) for(int x=0;x<96;++x) {
        const float v=clamp(std::pow(y/20.f,1.3f)+(fbm(x*.04f-t*.03f,y*.25f,3,2)-.5f)*.3f);
        s.g.put(x,y,v>.35f?full:dark,s.p[band(v,10)]);
    }
    for(const Star &a:s.stars) if(std::sin(seconds*1.5+a.phase)>-.2) s.g.put(a.x,a.y,dot,s.p[44]);
    for(int x=0;x<96;++x) {
        const double top=17-3*fbm(x*.05,1.0,3,8);
        for(int y=int(std::ceil(top));y<20;++y) s.g.put(x,y,full,s.p[10+band(float(.35+(y-top)*.06),8)]);
    }
    for(int i=0;i<s.pines;++i) pine(s,s.pineX[i],20,s.pineH[i],.2f);
    for(int y=20;y<36;++y) for(int x=0;x<96;++x) {
        const float n=fbm(x*.08f,y*.3f,3,4);
        const float spill=std::exp(-std::pow((x-43)/10.f,2.f)-std::pow((y-33)/3.f,2.f))*flick;
        if(spill>.3f&&y>31) s.g.put(x,y,spill>.6f?full:dark,s.p[18+band(spill,4)]);
        else s.g.put(x,y,n>.55f?dark:full,s.p[10+band(clamp(.45f+(y-20)*.03f+(n-.5f)*.7f),8)]);
    }
    for(int y=23;y<=31;++y) for(int x=34;x<=62;++x) {
        const bool end=x==34||x==62;
        const float v=((y-23)%2?.3f:.65f)+noise(x*.4f,float(y),5)*.3f;
        s.g.put(x,y,end?disc:(y-23)%2?logs:full,s.p[25+band(end?.9f:v,5)]);
    }
    for(int j=0;j<8;++j) {
        const int y=22-j,inset=j*2;
        for(int x=31+inset;x<=65-inset;++x) {
            const bool snow=j>=5||x<33+inset||x>63-inset||j==0||noise(x*.5f,float(j),3)>.35f;
            if(j==0) s.g.put(x,y,upper,s.p[31]);
            else s.g.put(x,y,snow?full:dark,s.p[snow?10+band(.7f+j*.04f,8):30]);
        }
    }
    for(int x=32;x<=64;x+=3) s.g.put(x,23,triangle,s.p[17]);
    for(int y=14;y<20;++y) for(int x=55;x<=57;++x) s.g.put(x,y,(x+y)%2?dark:full,s.p[36+(x+y)%2]);
    for(int x=55;x<58;++x) s.g.put(x,13,lower,s.p[17]);
    for(int y=25;y<29;++y) for(int x=39;x<47;++x) {
        const bool bar=x==43||y==27;
        s.g.put(x,y,bar?(x==43&&y==27?cross:x==43?vertical:horizontal):full,
            s.p[bar?25:32+band(clamp(flick*.8f+noise(float(x),y+t*3,2)*.3f),4)]);
    }
    for(int y=24;y<32;++y) for(int x=51;x<57;++x) {
        const bool knob=x==55&&y==28; s.g.put(x,y,knob?bullet:dark,s.p[knob?35:25]);
    }
    for(int y=0;y<13;++y) {
        const double up=12-y,cx=56+up*.9+std::sin(seconds*.8+y*.4)*(.5+up*.15),w=1+up*.35;
        for(int x=int(std::floor(cx-w*2));x<=cx+w*2;++x) {
            const float n=fbm(x*.2f-t*.3f,y*.4f+t*.9f,3,9);
            const float dd=n*1.2f-float(std::abs(x-cx)/(w*2)+up*.025);
            if(dd>.1f) s.g.put(x,y,shade(.3f+dd*1.5f),s.p[38+band(clamp(dd*1.4f),5)]);
        }
    }
    pine(s,6,33,22,.4f); pine(s,18,35,15,.3f); pine(s,86,34,24,.4f); pine(s,74,32,13,.3f);
    for(const Flake &a:s.flakes) {
        const double y=std::fmod(a.y+seconds*a.speed,36.0);
        const double x=std::fmod(std::fmod(a.x+std::sin(seconds*.9+a.phase)*1.5+seconds*.6,96.0)+96,96.0);
        s.g.point(x,y,a.big?disc:bullet,s.p[43+a.big]);
    }
    s.g.finish(out); return true;
}
}

namespace rainy {
struct Bokeh { double x,y,radius; int hue; double phase,speed; };
struct Bead { int x,y; double size; };
struct Runner { int x; double offset,speed; int length; };
struct State { Grid<96> g; uint32_t p[34]; Bokeh bokeh[36]; Bead beads[130]; Runner runners[16]; float intensity[96*36]; int8_t hue[96*36]; };
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t bg[]={0x06070f,0x0e1226,0x1a1e3a,0x2a2a4e}; gradient(s.p,6,bg);
    const uint32_t colors[]={0x3a2410,0xa0601e,0xffb24a,0xffe2a8,0x3a0e18,0xa02838,0xff5a6a,0xffc0c8,
        0x0a2a30,0x1a7a82,0x4ae0e0,0xc0fff8,0x22183a,0x6a4aa8,0xb48aff,0xecdcff,
        0x2a2a2a,0x8a8a8a,0xe8e8e8,0xffffff,0x9ab4d0,0xd8ecff,0xffffff,0x5a6e8a,
        0x140c08,0x2e1c12,0x4a3020,0x6a4a32};
    std::memcpy(s.p+6,colors,sizeof colors); Random r={5};
    for(Bokeh &a:s.bokeh) { a.x=r.next()*96; a.y=3+r.next()*30; a.radius=1.3+r.next()*3; a.hue=int(r.next()*5); a.phase=r.next()*6.28; a.speed=.3+r.next()*.8; }
    for(Bead &a:s.beads) { a.x=int(r.next()*96); a.y=int(r.next()*36); a.size=r.next(); }
    for(Runner &a:s.runners) { a.x=2+int(r.next()*92); a.offset=r.next()*50; a.speed=4+r.next()*6; a.length=4+int(r.next()*8); }
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory); const double seconds=us/1e6; const float t=float(seconds);
    std::memset(s.intensity,0,sizeof s.intensity); std::memset(s.hue,-1,sizeof s.hue);
    for(const Bokeh &b:s.bokeh) {
        const double bx=b.x+std::sin(seconds*.1+b.phase)*1.5;
        const float pulse=float(.9+.1*std::sin(seconds*b.speed+b.phase));
        const int x0=std::max(0,int(std::floor(bx-b.radius*2-2))),x1=std::min(95,int(std::ceil(bx+b.radius*2+2)));
        const int y0=std::max(0,int(std::floor(b.y-b.radius-1))),y1=std::min(35,int(std::ceil(b.y+b.radius+1)));
        const float fx=float(bx),fy=float(b.y),rad=float(b.radius);
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
            const float dx=(x-fx)*.5f,dy=y-fy,d2=(dx*dx+dy*dy)/(rad*rad);
            float level=d2<.49f?.82f:d2<1?.62f:d2<2.1025f?.34f:0;
            // Resolve only the narrow circle boundaries using the original geometry.
            if(std::abs(d2-.49f)<.00001f||std::abs(d2-1)<.00001f||std::abs(d2-2.1025f)<.00001f) {
                const double d=std::hypot((x-bx)/2,y-b.y)/b.radius; level=d<.7?.82f:d<1?.62f:d<1.45?.34f:0;
            }
            const float v=level*pulse; const int i=x+y*96;
            if(v>s.intensity[i]) { s.intensity[i]=v; s.hue[i]=int8_t(b.hue); }
        }
    }
    for(int y=0;y<36;++y) for(int x=0;x<96;++x) {
        const int i=x+y*96; const float v=s.intensity[i];
        const float n=fbm(x*.05f,y*.1f+t*.02f,3,4);
        const float base=clamp(.15f+(1-y/36.f)*.2f+(n-.5f)*.5f+(x>30&&x<70&&y>22?.2f:0));
        if(v>.25f) s.g.put(x,y,v>.7f?dark:v>.5f?medium:light,s.p[6+s.hue[i]*4+(v>.7f?3:v>.5f?2:1)]);
        else s.g.put(x,y,base>.4f?medium:light,s.p[band(base,6)]);
    }
    for(const Bead &a:s.beads) s.g.put(a.x,a.y,a.size>.85?lettero:a.size>.5?degree:dot,s.p[26+(a.size>.85?1:a.size>.5?0:3)]);
    for(const Runner &a:s.runners) {
        const double p=seconds*a.speed+a.offset,y=std::fmod(p+std::sin(p*.7)*2,36+a.length+6)-2;
        const int wig=int(std::floor(std::sin(p*.3+a.x)*.7+.5));
        for(int k=1;k<=a.length;++k) s.g.point(a.x+wig*(k>a.length/2.0?0:1),y-k,k<4?vertical:broken,s.p[26+(k<4?1:0)]);
        s.g.point(a.x+wig,y,disc,s.p[28]); s.g.point(a.x+wig,y+1,upper,s.p[27]);
    }
    for(int y=0;y<36;++y) { s.g.put(47,y,rightblock,s.p[32]); s.g.put(48,y,full,s.p[31]); s.g.put(49,y,leftblock,s.p[30]); }
    for(int x=0;x<96;++x) { s.g.put(x,15,lower,s.p[33]); s.g.put(x,16,upper,s.p[31]); }
    for(int y=0;y<36;++y) { s.g.put(0,y,full,s.p[30]); s.g.put(1,y,leftblock,s.p[32]); s.g.put(95,y,full,s.p[30]); s.g.put(94,y,rightblock,s.p[32]); }
    for(int x=0;x<96;++x) { s.g.put(x,0,upper,s.p[31]); s.g.put(x,34,lower,s.p[33]); s.g.put(x,35,full,s.p[32]); }
    s.g.put(48,15,full,s.p[32]); s.g.put(48,16,full,s.p[31]);
    s.g.finish(out); return true;
}
}
} // namespace

extern "C" {
extern const iscreen_scene_program_t iscreen_scene_retro_synth_sunset={"retro-synth-sunset",sizeof(retro::State),retro::reset,retro::render};
extern const iscreen_scene_program_t iscreen_scene_northern_lights={"northern-lights",sizeof(northern::State),northern::reset,northern::render};
extern const iscreen_scene_program_t iscreen_scene_snowy_cabin={"snowy-cabin",sizeof(cabin::State),cabin::reset,cabin::render};
extern const iscreen_scene_program_t iscreen_scene_rainy_window={"rainy-window",sizeof(rainy::State),rainy::reset,rainy::render};
}
