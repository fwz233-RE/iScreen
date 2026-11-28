/* Native ports of Studio library/pieces/{black-hole,rover-dunes,tethered-astronaut}.js.
 * Source SHA-256:
 * black-hole: fd9c5e810290dc74feee4cf179db812febe62af2a5239cf44512954bcb74ae46
 * rover-dunes: e82a108a1484f6f1eec6e1146b84afc2e44ec43a29a480d83f5362990e95862a
 * tethered-astronaut: 4490cd15dac3b5aea1ee204dd05691c90c7c3398373665c9c1204c55edb7d42a
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com).
 * MIT License; full notice in source/host/ascii_magic/LICENSE.
 * Source grids, gradients, seeds, draw order and time equations are retained.
 * Target durations: black-hole 7000 ms; others 12000 ms (library/durations.json).
 * No allocation or accumulated simulation state. Static geometry is cached at
 * reset; noise and terrain use float arithmetic for the Cortex-M33 FPU.
 * Double time and moving sprite coordinates preserve JS floor/round boundaries.
 */
#include "iscreen_scene.h"
#include <cmath>
#include <cstring>

namespace {
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int idx(float v, int last) { return (int)std::fmin(float(last), std::floor(v)); }
int roundjs(double v) { return (int)std::floor(v + .5); }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u + uint32_t(seed)*2147483647u;
    h = (h ^ (h >> 13))*1274126177u;
    return float(h ^ (h >> 16))*(1.0f/4294967296.0f);
}
float noise(float x, float y, int seed) {
    const int ix=(int)std::floor(x), iy=(int)std::floor(y);
    float u=x-ix, v=y-iy; u*=u*(3-2*u); v*=v*(3-2*v);
    const float a=hash(ix,iy,seed), b=hash(ix+1,iy,seed), c=hash(ix,iy+1,seed), d=hash(ix+1,iy+1,seed);
    const float top=a+(b-a)*u;
    return top+(c+(d-c)*u-top)*v;
}
float fbm(float x, float y, int oct, int seed) {
    float sum=0, amp=.5f, norm=0;
    for(int i=0;i<oct;++i) { sum+=amp*noise(x,y,seed+i*17); norm+=amp; amp*=.5f; x*=2; y*=2; }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() {
        a+=0x6d2b79f5u;
        uint32_t t=(a^(a>>15))*(a|1u); t^=t+(t^(t>>7))*(t|61u);
        return double(t^(t>>14))/4294967296.0;
    }
};
void gradient(uint32_t *out, int n, const uint32_t *stops, int count) {
    for(int i=0;i<n;++i) {
        const double t=double(i)/(n-1)*(count-1);
        const int j=(int)std::fmin(double(count-2),std::floor(t));
        out[i]=0;
        for(int shift=0;shift<=16;shift+=8) {
            const int a=(stops[j]>>shift)&255, b=(stops[j+1]>>shift)&255;
            out[i]|=uint32_t(roundjs(a+(b-a)*(t-j)))<<shift;
        }
    }
}
template<int H> struct Grid {
    iscreen_scene_cell_t cells[100*H];
    void put(double xx,double yy,uint32_t glyph,uint32_t rgb) {
        const int x=(int)std::floor(xx),y=(int)std::floor(yy);
        if(x>=0&&y>=0&&x<100&&y<H) cells[x+y*100]={rgb,iscreen_scene_ink(glyph)};
    }
    void text(int x,int y,const uint32_t *glyphs,int n,uint32_t rgb) {
        for(int i=0;i<n;++i) put(x+i,y,glyphs[i],rgb);
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone={100,H,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,out);
    }
};
namespace rover {
constexpr int H=34;
struct State { Grid<H> g; iscreen_scene_cell_t sky[100*H]; uint32_t pal[50]; };
float farH(float x) { return 13-4*fbm(x*.02f,1,3,2)-(x>60&&x<78?3*clamp(1-std::abs(x-69)/9):0); }
float midH(float x) { return 18-3.5f*fbm(x*.03f,5,3,7); }
float nearH(float x) { return 26-3*std::sin(x*.045f)-1.5f*fbm(x*.05f,9,3,11); }
void reset(void *p) {
    State &s=*static_cast<State *>(p);
    const uint32_t sky[]={0x5a3a2e,0x9a6248,0xc8916a,0xe2b48a,0xf0cfa6};
    const uint32_t far[]={0x6a3a2a,0x8a4e34,0xa46242};
    const uint32_t mid[]={0x5a2a16,0x8a4222,0xb05a2e,0xcc7440};
    const uint32_t near[]={0x2e1208,0x5a2410,0x8a3a1a,0xb45626,0xd87a3e,0xf0a066};
    const uint32_t rov[]={0x1a1a1e,0x4a4a52,0x8a8a94,0xc8c8d0,0xf2f2f6};
    gradient(s.pal,8,sky,5); gradient(s.pal+8,3,far,3); gradient(s.pal+11,4,mid,4);
    gradient(s.pal+15,10,near,6); gradient(s.pal+25,5,rov,5);
    const uint32_t rest[]={0x7a5a10,0xd8a830,0xffe080,0x0e1a3a,0x1e3a7a,0x4a7ad0,0xa06a48,0xd8a47a,0xf6e6cc,0xffffff};
    std::memcpy(s.pal+30,rest,sizeof(rest));
    for(int y=0;y<H;++y) for(int x=0;x<100;++x) {
        const float v=clamp(y/16.0f);
        s.g.put(x,y,v>.6f?0x2593:v>.3f?0x2592:0x2591,s.pal[idx(v*8,7)]);
    }
    for(int y=2;y<6;++y) for(int x=78;x<86;++x) {
        const double d=std::hypot((x-82)/2.4,(y-3.5)/1.2);
        if(d<1) s.g.put(x,y,d<.5?0x2588:0x2593,s.pal[d<.5?39:38]);
    }
    std::memcpy(s.sky,s.g.cells,sizeof(s.sky));
}
bool render(void *p,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(p); const double t=us/1000000.0; const float off=float(t*4.5);
    std::memcpy(s.g.cells,s.sky,sizeof(s.sky));
    // One height/slope evaluation per column, rather than once per ground cell.
    for(int x=0;x<100;++x) {
        const float fh=farH(x+off*.1f);
        for(int y=(int)std::floor(fh);y<H;++y) s.g.put(x,y,y==(int)std::floor(fh)?0x2584:0x2588,s.pal[8+(y<fh+2?2:y<fh+4?1:0)]);
        const float mx=x+off*.35f,mh=midH(mx),lit=clamp(.5f-(midH(mx+1)-mh)*1.2f);
        for(int y=(int)std::floor(mh);y<H;++y) s.g.put(x,y,y==(int)std::floor(mh)?0x2584:lit>.55f?0x2588:0x2593,s.pal[11+idx(lit*4,3)]);
        const float wx=x+off,nh=nearH(wx),slope=nearH(wx+1)-nh;
        for(int y=(int)std::floor(nh);y<H;++y) {
            const float depth=(y-nh)/(H-nh+1);
            const float rip=std::sin(wx*.9f+y*2.2f+noise(wx*.1f,y*.3f,3)*3);
            int li=(int)std::floor(clamp(.55f-slope*1.4f+depth*.25f)*9);
            if(rip>.55f) li=li>2?li-2:0;
            s.g.put(x,y,rip>.55f?0x2593:0x2588,s.pal[15+li]);
        }
    }
    for(int x=0;x<38;++x) {
        const double wx=x+t*4.5; const int y=(int)std::floor(nearH(float(wx)))+2;
        if((int)std::floor(wx*1.5)%2==0) { s.g.put(x,y,0x2592,s.pal[18]); s.g.put(x,y+2,0x2592,s.pal[19]); }
    }
    const float yL=nearH(32+off),yR=nearH(48+off);
    const int base=roundjs((yL+yR)/2); const float tilt=(yR-yL)/16;
    const auto yAt=[&](int dx) { return roundjs(base-1+dx*tilt); };
    const char spin="|/-\\"[(int)std::floor(t*8)%4];
    const int wheels[]={-8,-1,6};
    for(int dx:wheels) {
        const int wy=roundjs(nearH(40+dx+off))-1;
        s.g.put(40+dx-1,wy,'(',s.pal[26]); s.g.put(40+dx,wy,spin,s.pal[29]); s.g.put(40+dx+1,wy,')',s.pal[26]);
        s.g.put(40+dx,wy-1,0x2502,s.pal[27]);
    }
    for(int dx=-9;dx<=8;++dx) s.g.put(40+dx,yAt(dx)-2,0x2550,s.pal[27]);
    for(int dx=-7;dx<=6;++dx) for(int dy=3;dy<=4;++dy) s.g.put(40+dx,yAt(dx)-dy,dy==4?0x2580:0x2588,s.pal[dy==4?31:28]);
    for(int dx=-9;dx<=8;++dx) s.g.put(40+dx,yAt(dx)-5,0x2584,s.pal[(dx&1)?34:35]);
    for(int dy=6;dy<=9;++dy) s.g.put(44,yAt(4)-dy,0x2502,s.pal[28]);
    const int look=std::sin(t*.6)>0?1:-1;
    const uint32_t right[]={'[',0x25aa,0x2588},left[]={0x2588,0x25aa,']'};
    s.g.text(43,yAt(4)-10,look>0?right:left,3,s.pal[29]); s.g.put(44+look,yAt(4)-10,0x25aa,s.pal[25]);
    s.g.put(34,yAt(-6)-6,0x257f,s.pal[28]); s.g.put(34,yAt(-6)-7,0x2022,s.pal[29]);
    s.g.put(49,yAt(8)-3,0x2572,s.pal[27]); s.g.put(50,yAt(8)-2,0x25aa,s.pal[28]);
    const int dustY=roundjs(nearH(32+off))-1;
    for(int i=0;i<18;++i) {
        const double age=std::fmod(t*1.3+i*.37,2.2);
        s.g.put(31-age*7-i%3,dustY-age*1.6-i%2,age<.7?0x2593:age<1.4?0x2592:0x2591,s.pal[age<1?37:36]);
    }
    s.g.finish(out); return true;
}
}
namespace astronaut {
constexpr int H=36;
struct Earth { float u,v,lit,air; };
struct Star { int x,y,b; };
struct State { Grid<H> g; iscreen_scene_cell_t background[100*H]; Earth earth[100*H]; Star stars[70]; uint32_t pal[45]; };
void reset(void *p) {
    State &s=*static_cast<State *>(p);
    const uint32_t bg[]={0x010104,0x04061a,0x081032},sea[]={0x020a1e,0x062a5a,0x0c4a8c,0x2a7ac0,0x5aa8e0};
    const uint32_t land[]={0x1a2a10,0x3a5a20,0x6a7a3a,0xa89a60},cloud[]={0x6a7a90,0xb8c8dc,0xf4f8ff};
    const uint32_t air[]={0x0a2a6a,0x3a7ae0,0x9ad0ff},hull[]={0x16181e,0x2e323c,0x4e5462,0x7e8696,0xb8c0cc,0xe8eef4};
    const uint32_t suit[]={0x2a2e36,0x6a707c,0xb4bac4,0xe8ecf0,0xffffff};
    gradient(s.pal,4,bg,3); s.pal[4]=0x7a84b0; s.pal[5]=0xdce4ff;
    gradient(s.pal+6,8,sea,5); gradient(s.pal+14,4,land,4); gradient(s.pal+18,4,cloud,3);
    gradient(s.pal+22,3,air,3); gradient(s.pal+25,8,hull,6); gradient(s.pal+33,6,suit,5);
    const uint32_t rest[]={0x3a2400,0xa06a10,0xffc850,0xc8402a,0x2a6ad0,0xffd860};
    std::memcpy(s.pal+39,rest,sizeof(rest));
    Random r{4};
    for(Star &st:s.stars) { st.x=int(r.next()*100); st.y=int(r.next()*H*.75); st.b=r.next()<.3?1:0; }
    for(int y=0;y<H;++y) for(int x=0;x<100;++x) {
        s.g.put(x,y,0x2591,s.pal[(int)std::floor(double(y)/H*3)]);
        const double dx=x+.5-64,dy=(y+.5)*2-196,d=std::hypot(dx,dy);
        Earth &e=s.earth[x+y*100]; e={0,0,-1,-1};
        if(d<146) {
            const double mu=std::sqrt(1-(d/146)*(d/146));
            e.u=float(dx/(146*(.4+mu*.6))); e.v=float(dy/146);
            e.lit=clamp(float(.25+.75*(.6-e.u*.5-e.v*.2)*std::pow(mu,.3)));
        } else if(d<149) e.air=float(1-(d-146)/3);
    }
    for(const Star &st:s.stars) s.g.put(st.x,st.y,st.b?'+':0xb7,s.pal[4+st.b]);
    std::memcpy(s.background,s.g.cells,sizeof(s.background));
}
const char *const body[]={"      BBwwwww       ","     BwWWWWWWw      ","    BwWVVvvvvWw     ","    BwWVvvvvvWw     ","    BwWvvvvvvWw     ","     BwWWWWWWw      ","   sBBwWWWWWWWws    ","  sw BwWRRbbWWWws   "," sw  BwWWWWWWWw sw  "," Ww  BwWWWWWWWw  Ww ","     swWWWWWWWs     ","     swWWs sWWs     ","     swWW   sWWs    ","     sBBB   sBBBs   "};
const char *const wave[]={"                 Ww ","                sw  ","               sw   "};
void sprite(State &s,int x,int y,const char *row,bool skip) {
    for(int i=0;row[i];++i) {
        const char c=row[i]; if(c==' '||(skip&&i>=15)) continue;
        uint32_t ch=0x2588; int k=0;
        switch(c) {
        case 'W': k=37; break; case 'w': ch=0x2593;k=36;break; case 's':ch=0x2592;k=34;break;
        case 'V':ch=0x2593;k=41;break; case 'v':k=39;break; case 'B':ch=0x2593;k=29;break;
        case 'R':k=42;break; case 'b':k=43;break; default:continue;
        }
        s.g.put(x+i,y,ch,s.pal[k]);
    }
}
bool render(void *p,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(p); const double t=us/1000000.0;
    std::memcpy(s.g.cells,s.background,sizeof(s.background));
    for(int y=0;y<H;++y) for(int x=0;x<100;++x) {
        const Earth &e=s.earth[x+y*100];
        if(e.lit>=0) {
            const float lnd=fbm(float(e.u*5+t*.02),e.v*6,4,3),cl=fbm(float(e.u*7+t*.035),e.v*10,4,8);
            if(cl>.56f) s.g.put(x,y,cl>.64f?0x2588:0x2593,s.pal[18+idx(e.lit*3,2)]);
            else if(lnd>.58f) s.g.put(x,y,0x2593,s.pal[14+idx(e.lit*4,3)]);
            else s.g.put(x,y,lnd>.5f?0x2593:0x2588,s.pal[6+idx(e.lit*8,7)]);
        } else if(e.air>=0) s.g.put(x,y,e.air>.6f?0x2593:e.air>.3f?0x2592:0x2591,s.pal[22+idx(e.air*3,2)]);
    }
    for(int y=0;y<H;++y) {
        const int edge=18+roundjs(3*std::sin(y*.09+.4))-(y>26?(y-26)*2:0);
        for(int x=0;x<26&&x<=edge;++x) {
            const float shade=clamp(float(.25+.7*double(x)/edge-.15*std::abs(y-12)/12));
            uint32_t ch=shade>.6f?0x2588:shade>.4f?0x2593:0x2592; int k=25+idx(shade*8,7);
            if(x==edge) { ch=0x2588;k=31; }
            if(y%7==0&&x<edge) { ch=0x2500;k=26; }
            if(x%9==4&&x<edge) { ch=0x2502;k=26; }
            if(y%7==3&&x%9==1) { ch=0x2022;k=30; }
            s.g.put(x,y,ch,s.pal[k]);
        }
    }
    const uint32_t top[]={0x2554,0x2550,0x2550,0x2550,0x2550,0x2557},bottom[]={0x255a,0x2550,0x2550,0x2550,0x2550,0x255d};
    s.g.text(11,9,top,6,s.pal[32]); s.g.text(11,12,bottom,6,s.pal[32]);
    for(int y=10;y<12;++y) { s.g.put(11,y,0x2551,s.pal[32]);s.g.put(16,y,0x2551,s.pal[32]);for(int x=12;x<16;++x) s.g.put(x,y,0x2593,s.pal[44]); }
    const double ax=50+9*std::sin(t*.21),ay=5+3*std::sin(t*.33+1),tx=ax+6,ty=ay+10;
    const double mx=(17+tx)/2+3*std::sin(t*.5),my=std::fmax(10.5,ty)+7+2*std::sin(t*.4);
    double px=17,py=10.5;
    for(int i=1;i<=80;++i) {
        const double f=i/80.0,b=1-f,w=std::sin(f*9-t*1.6)*.9*std::sin(f*3.141592653589793);
        const double x=b*b*17+2*f*b*mx+f*f*tx,y=b*b*10.5+2*f*b*my+f*f*ty+w,dx=x-px,dy=y-py;
        const uint32_t ch=std::abs(dy)*2<std::abs(dx)*.5?0x2500:std::abs(dx)<std::abs(dy)*.6?0x2502:(dx>0)==(dy>0)?0x2572:0x2571;
        s.g.put(x,y,ch,s.pal[36]); px=x;py=y;
    }
    const bool waving=std::sin(t*.9)>.5; const int X=roundjs(ax),Y=roundjs(ay);
    for(int j=0;j<14;++j) sprite(s,X,Y+j,body[j],waving&&j>=8&&j<=9);
    if(waving) for(int j=0;j<3;++j) sprite(s,X,Y+j+5,wave[j],false);
    s.g.finish(out); return true;
}
}
namespace blackhole {
constexpr int H=38,N=100*H;
struct Texture { float radius,angle,velocity; };
struct Geometry {
    float star_x, halo, ring, disk;
    Texture lens, primary;
    uint16_t star_row;
    uint8_t bg;
};
struct State { Grid<H> g; Geometry geometry[N]; uint8_t stars[220*90]; uint32_t pal[28]; };
Texture texture(float r,float a) { return {r*.22f,a,7*1.7f*std::pow(13/r,1.5f)}; }
float tex(const Texture &q,const float *f,const float *weight) {
    float sum=0;
    for(int k=0;k<2;++k) {
        const float a=q.angle-f[k]*q.velocity;
        sum+=weight[k]*fbm(std::cos(a)*q.radius+k*30,std::sin(a)*q.radius,3,2);
    }
    return sum;
}
void reset(void *p) {
    State &s=*static_cast<State *>(p); std::memset(&s,0,sizeof(s));
    const uint32_t bg[]={0x020208,0x070a1e,0x11143a,0x1e1a4a,0x2c1c48};
    const uint32_t disk[]={0x1c0400,0x4a0c02,0x8a1e04,0xc8400a,0xec7418,0xffae40,0xffd890,0xfff3d8,0xffffff};
    gradient(s.pal,8,bg,5); s.pal[8]=0x7f8fd0;s.pal[9]=0xdfe6ff;gradient(s.pal+10,18,disk,9);
    Random r{3};
    for(int i=0;i<520;++i) { const int x=int(r.next()*220),y=int(r.next()*90);s.stars[x+y*220]=1+int(r.next()*3); }
    const double cr=std::cos(-.08),sr=std::sin(-.08);
    for(int y=0;y<H;++y) for(int x=0;x<100;++x) {
        Geometry &g=s.geometry[x+y*100];
        const double dx=x+.5-50,dy=(y+.5-19.5)*2,u=dx*cr+dy*sr,w=-dx*sr+dy*cr,rr=std::hypot(u,w);
        g.bg=255;
        if(rr>9.5) {
            const double bend=1+9.5*9.5*1.4/(rr*rr),halo=std::exp(-(rr-9.5)/20)*.35;
            g.star_x = float(50 + dx * bend);
            g.star_row = uint16_t((int(std::floor((39 + dy * bend) / 2 + 120)) % 90) * 220);
            const float bgn=fbm(x*.03f,y*.08f,4,8),v=clamp(float(bgn*.9-.18+halo));
            g.bg=uint8_t(idx(v*8,7)|(v>.42f?8:0));
        }
        if(rr>9.5&&rr<19) {
            const double a=std::atan2(w,u),top=.55+.45*std::fmax(0.0,-std::sin(a)),q=(rr-9.5*1.18)/(9.5*.32);
            g.halo=float(std::exp(-q*q)*top*(1-.35*std::cos(a)));
            g.lens=texture(float(13+(rr-9.5)*3),float(a));
        }
        const double q=(rr-9.5*1.04)/.7,ring=std::exp(-q*q);
        g.ring=ring>.2?float(ring*1.05):-1;
        const double rz=w/.2,rd=std::hypot(u,rz);
        if(rd>13&&rd<46&&(rz>0||rr>9.5*1.05)) {
            g.disk=float(std::pow(13/rd,.9)*clamp(float((rd-13)/2))*clamp(float((46-rd)/10))*(1-.5*u/rd)*(rz<0&&rr<9.5*2.1?.6:1));
            g.primary=texture(float(rd),float(std::atan2(rz,u)));
        }
    }
}
bool render(void *p,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(p); const double t=us/1000000.0;
    float f[2],weight[2];
    for(int k=0;k<2;++k) { f[k]=float(std::fmod(t/7+k*.5,1.0));weight[k]=1-std::abs(f[k]*2-1); }
    const float shade_ink[] = {iscreen_scene_ink(0x2591), iscreen_scene_ink(0x2592),
                               iscreen_scene_ink(0x2593), iscreen_scene_ink(0x2588)};
    const float star_ink[] = {0, iscreen_scene_ink('.'), iscreen_scene_ink(0xb7), iscreen_scene_ink('+')};
    const double star_drift = t * 3;
    const float fast_drift = float(star_drift);
    for (int i = 0; i < N; ++i) {
        const Geometry &g = s.geometry[i];
        iscreen_scene_cell_t cell{ISCREEN_SCENE_EMPTY, 0};
        if (g.bg != 255) {
            cell = {s.pal[g.bg & 7], shade_ink[(g.bg & 8) != 0]};
            const float position = g.star_x + fast_drift;
            int column = int(position);
            if (position < column) --column;
            const float fraction = position - column;
            // Resolve nearby texel boundaries with the original double expression.
            constexpr float margin = 1.0f / 16384.0f;
            if (fraction < margin || fraction > 1.0f - margin) {
                const double exact = std::fmod(std::fmod(g.star_x + star_drift, 220.0) + 220, 220.0);
                column = int(exact);
            } else if (column < 0) {
                column += 220;
            } else if (column >= 220) {
                column -= 220;
            }
            const int star = s.stars[g.star_row + column];
            if (star) cell = {s.pal[star > 1 ? 9 : 8], star_ink[star]};
        }
        float intensity = g.ring;
        if (g.halo > 0) intensity = std::fmax(intensity, g.halo * (.55f + .75f * tex(g.lens, f, weight)));
        if (g.disk > 0) intensity = std::fmax(intensity, g.disk * (.45f + .9f * tex(g.primary, f, weight)));
        if (intensity > .06f) {
            const float light = clamp(intensity);
            const int shade = int(light * 4.5f);
            const int palette = int(light * 18);
            cell = {s.pal[10 + (palette <= 17 ? palette : 17)], shade_ink[shade <= 3 ? shade : 3]};
        }
        s.g.cells[i] = cell;
    }
    s.g.finish(out);return true;
}
}
static_assert(sizeof(blackhole::State)<=240*1024,"black hole bounded cached geometry");
static_assert(sizeof(rover::State)<=56*1024,"rover bounded state");
static_assert(sizeof(astronaut::State)<=120*1024,"astronaut bounded state");
}
extern "C" const iscreen_scene_program_t iscreen_scene_black_hole={
    "black-hole",sizeof(blackhole::State),blackhole::reset,blackhole::render};
extern "C" const iscreen_scene_program_t iscreen_scene_rover_dunes={
    "rover-dunes",sizeof(rover::State),rover::reset,rover::render};
extern "C" const iscreen_scene_program_t iscreen_scene_tethered_astronaut={
    "tethered-astronaut",sizeof(astronaut::State),astronaut::reset,astronaut::render};
