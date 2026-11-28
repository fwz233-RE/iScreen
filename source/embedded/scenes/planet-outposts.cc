/* Native ports of Studio pieces lunar-base, mars-colony and rocket-launch.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com).
 * MIT License; full notice in source/host/ascii_magic/LICENSE.
 * Original grid formats, seeds, palette gradients and layer order retained.
 * Durations: 22000, 24000 and 13000 ms (Studio library/durations.json).
 * Caller-owned bounded workspace; no allocation or accumulated simulation.
 */
#include "pilot-scene-native.h"

namespace {
float clamp(float v) { return v<0?0:v>1?1:v; }
int idx(float v,int last) { return (int)fminf(last,floorf(v)); }
float fbm(float x,float y,int oct,int seed) {
    float sum=0,amp=.5f,norm=0;
    for(int i=0;i<oct;++i) { sum+=amp*pilot::noise_fast(x,y,seed+i*17);norm+=amp;amp*=.5f;x*=2;y*=2; }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() { a+=0x6d2b79f5u;uint32_t t=(a^(a>>15))*(a|1u);t^=t+(t^(t>>7))*(t|61u);return double(t^(t>>14))/4294967296.0; }
};
void gradient(uint32_t *out,int n,const uint32_t *stops,int count) {
    for(int i=0;i<n;++i) {
        const double t=double(i)/(n-1)*(count-1);const int j=(int)fmin(count-2,floor(t));out[i]=0;
        for(int sh=0;sh<=16;sh+=8) { const int a=(stops[j]>>sh)&255,b=(stops[j+1]>>sh)&255;out[i]|=uint32_t(pilot::roundjs(a+(b-a)*(t-j)))<<sh; }
    }
}
template<int W,int H> struct Grid {
    iscreen_scene_cell_t cells[W*H];
    void clear() { for(auto &c:cells)c={ISCREEN_SCENE_EMPTY,0}; }
    void put(double xx,double yy,uint32_t ch,uint32_t rgb) {
        const int x=(int)floor(xx),y=(int)floor(yy);
        if(x>=0&&x<W&&y>=0&&y<H)cells[x+y*W]={ch==' '?ISCREEN_SCENE_EMPTY:rgb,iscreen_scene_ink(ch)};
    }
    void text(double x,double y,const char32_t *s,uint32_t rgb) { for(int i=0;s[i];++i)put(x+i,y,s[i],rgb); }
    void finish(uint8_t *out) { static const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0};iscreen_scene_halftone(cells,&tone,out); }
};
namespace lunar {
struct Star { int x,y; double b,ph; };
struct State { Grid<100,36> g;iscreen_scene_cell_t sky[3600],plain[3600];Star stars[160];uint32_t p[41];int h[100]; };
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr);s.g.clear();
    const uint32_t first[]={0x04050a,0x0a0c16,0x141828,0x5a6080,0xb8c0e0,0xffffff};memcpy(s.p,first,sizeof first);
    const uint32_t ocean[]={0x0b2350,0x1f5aa8,0x4f9be0},ground[]={0x1c1c22,0x3a3a42,0x6a6a74,0xa4a4ae,0xd6d6de},dome[]={0x3a4252,0x7a8698,0xc4ccd8,0xf0f4fa};
    gradient(s.p+6,4,ocean,3);s.p[10]=0x3f7a3a;s.p[11]=0x8a8a4a;s.p[12]=0xcfd8e6;s.p[13]=0xffffff;
    gradient(s.p+14,12,ground,5);gradient(s.p+26,6,dome,4);
    const uint32_t tail[]={0xffd36e,0xfff2c0,0xff4a4a,0x5ad1ff,0xe8e8ee,0x8a8a96,0xf2b84a};memcpy(s.p+32,tail,sizeof tail);
    Random r{12};for(auto &st:s.stars) { st.x=int(r.next()*100);st.y=int(r.next()*20);st.b=r.next();st.ph=r.next()*6.28; }
    for(int x=0;x<100;++x)s.h[x]=19+pilot::roundjs(pilot::fbm(x*.05,.5,3,4)*4-1.5+sin(x*.03)*1.2);
    double cr[9][3];for(auto &c:cr) { c[0]=r.next()*100;c[1]=23+r.next()*12;c[2]=2+r.next()*5; }
    for(int y=0;y<24;++y)for(int x=0;x<100;++x) {
        const float n=pilot::noise_fast(x*.5f,y*.9f,3);s.g.put(x,y,n>.82f?0xb7:0x2591,s.p[n>.82f?2:n>.55f?1:0]);
    }
    memcpy(s.sky,s.g.cells,sizeof s.sky);s.g.clear();
    for(int x=0;x<100;++x)for(int y=s.h[x];y<36;++y) {
        float v=.28f+float(y-s.h[x])/(36-s.h[x])*.22f+(fbm(x*.12f,y*.35f,4,2)-.5f)*.45f;
        for(auto &c:cr) { const double q=hypot((x-c[0])/c[2],(y-c[1])/(c[2]*.4));if(q<1)v+=float((x>c[0]?.12:-.22)*(1-q));else if(q<1.25)v+=.08f; }
        if (y == s.h[x]) v = .62f;
        v = clamp(v);
        s.g.put(x, y, v > .8f ? 0x2588 : v > .55f ? 0x2593 : v > .3f ? 0x2592 : 0x2591, s.p[14 + idx(v * 12, 11)]);
    }
    memcpy(s.plain,s.g.cells,sizeof s.plain);
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr);const double t=us/1e6;memcpy(s.g.cells,s.sky,sizeof s.sky);
    for(auto &st:s.stars) { const double v=st.b*.7+(.5+.5*sin(t*2+st.ph))*.3;s.g.put(st.x,st.y,v>.85?'*':v>.5?0x2022:0xb7,s.p[3+(v>.8?2:v>.45?1:0)]); }
    for(int y=2;y<=14;++y)for(int x=10;x<=34;++x) {
        const float dx=(x-22)/10.f,dy=(y-8)/5.f,d2=dx*dx+dy*dy;
        if(d2>1) { if(d2<1.25f)s.g.put(x,y,0x2591,s.p[7]);continue; }
        const float z=sqrtf(1-d2),lon=atan2f(dx,z)+float(t*.25),light=clamp(dx*.45f+z*.7f+.15f);
        const float land=fbm(lon*2.2f+10,dy*2.5f,3,8),cloud=fbm(lon*3+float(t*.1),dy*5,3,21);
        uint32_t ch;int k;
        if(cloud>.64f) { ch=light>.5f?0x2588:0x2593;k=12+(light>.6f); }
        else if(land>.55f) { ch=light>.5f?0x2593:0x2592;k=10+(land>.66f); }
        else { ch=light>.6f?0x2593:0x2592;k=6+idx(light*4,3); }
        if(light<.18f) { ch=0x2591;k=6; }s.g.put(x,y,ch,s.p[k]);
    }
    for(int x=0;x<100;++x)for(int y=s.h[x];y<36;++y)s.g.cells[x+y*100]=s.plain[x+y*100];
    for(int x=22;x<=70;++x) { s.g.put(x,27,0x2584,s.p[28]);s.g.put(x,28,0x2580,s.p[27]); }
    const int domes[][3]={{24,26,12},{44,25,8},{72,27,14},{57,24,6}};
    for(auto &d:domes) {
        const int cx=d[0],by=d[1],rad=d[2];
        for(int y=by-(rad+1)/2;y<=by;++y)for(int x=cx-rad;x<=cx+rad;++x) {
            const double dx=double(x-cx)/rad,dy=double(by-y)/(rad*.5),d2=dx*dx+dy*dy;if(d2>1)continue;
            const float l=clamp(dx*.6f+dy*.3f+sqrtf(1-d2)*.4f);const bool facet=(x-cx+40)%3==0||(y+x)%4==0;
            const int k=(int)floorf(l*6)-(facet?1:0);s.g.put(x,y,facet?(l>.5f?0x2593:0x2592):l>.55f?0x2588:0x2593,s.p[26+(k<0?0:k>5?5:k)]);
        }
        for(int x=cx-rad+2;x<=cx+rad-2;x+=3) { const bool on=sin(t*.7+x*1.3)>-.7;s.g.put(x,by,on?0x25aa:0xb7,s.p[32+(on?0:1)]); }
        for(int x=cx-rad-1;x<=cx+rad+1;++x)s.g.put(x,by+1,0x2580,s.p[26]);
    }
    for(int y=14;y<25;++y)s.g.put(86,y,y%2?0x256b:0x2551,s.p[28]);
    s.g.put(86,13,sin(t*3.5)>0?0x25cf:0x2022,s.p[34]);s.g.text(83,18,U"◄█",s.p[30]);
    const double rx=fmod(t*6+45,130)-15;const int bob=sin(t*9)>.6?-1:0;
    for(int x=-15;x<(int)floor(rx)-8;++x)if(x%2==0)s.g.put(x,33,'=',s.p[17]);
    s.g.text(rx-7,30+bob,U"  ▄▄█▀▀█▄",s.p[36]);s.g.text(rx-7,31+bob,U"▄████████▄",s.p[36]);
    s.g.put(rx+2,30+bob,0x25aa,s.p[38]);s.g.put(rx+3,31+bob,0x25ba,s.p[33]);s.g.put(rx+4,31+bob,0x2500,s.p[32]);s.g.put(rx+5,31+bob,0x2500,s.p[32]);
    const int wheels[]={-6,-3,0};
    for(int wx:wheels)s.g.put(rx+wx,32,(int)floor(t*8)%2?0x25c6:0x25c7,s.p[37]);
    for (int i = 0; i < 6; ++i) s.g.put(rx - 9 - i, 32 - i % 2, i < 3 ? 0x2592 : 0x2591, s.p[20]);
    s.g.finish(out);
    return true;
}
}
namespace mars {
struct State { Grid<100,36> g;iscreen_scene_cell_t terrain[3600];uint32_t p[43];int mesa[100];double lights[30][2]; };
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr);s.g.clear();
    const uint32_t sky[]={0x2a1410,0x5a2a1e,0xa0523a,0xd88a5e,0xeab48a},mesa[]={0x4a1e16,0x7a3020,0xa04a2c},sand[]={0x3a140c,0x6e2a16,0xa84422,0xd26a36,0xf0a060},dome[]={0x5a5a64,0xa4a8b4,0xe8ecf2},dust[]={0xd88a5a,0xeab088,0xf8d8b4};
    gradient(s.p,12,sky,5);s.p[12]=0x8a7a6a;s.p[13]=0xd8c8b0;s.p[14]=0xf4e8d4;gradient(s.p+15,4,mesa,3);gradient(s.p+19,12,sand,5);gradient(s.p+31,5,dome,3);
    s.p[36]=0xffd27a;s.p[37]=0x9ef0ff;s.p[38]=0xff5a4a;gradient(s.p+39,4,dust,3);
    for(int x=0;x<100;++x)s.mesa[x]=18-(int)fmax(0,pilot::roundjs((pilot::fbm(x*.045,1,3,13)-.36)*24));
    Random r{4};for(auto &l:s.lights) { l[0]=r.next();l[1]=r.next()*6.28; }
    for(int y=19;y<36;++y)for(int x=0;x<100;++x) {
        const float d=(y-18)/18.f,n=fbm(x*.03f+y*.01f,y*.1f,3,2),dune=sinf(x*.07f+n*7+y*.25f/(.3f+d));
        const float v=clamp(.42f+d*.2f+dune*.22f+(n-.5f)*.25f);s.g.put(x,y,v>.75f?0x2588:v>.5f?0x2593:v>.3f?0x2592:0x2591,s.p[19+idx(v*12,11)]);
    }
    memcpy(s.terrain,s.g.cells,sizeof s.terrain);
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr);const double t=us/1e6;memcpy(s.g.cells,s.terrain,sizeof s.terrain);
    for(int y=0;y<=18;++y) {
        const float base=.05f+powf(y/18.f,1.3f)*.85f;
        for(int x=0;x<100;++x) {
            // Mesa pixels overwrite the sky before any subsequent layer reads it.
            if(y>=s.mesa[x])continue;
            const float c=fbm(float(x*.025+t*.05),y*.18f,3,5),v=clamp(base+(c-.5f)*.3f);
            s.g.put(x,y,v>.6f?0x2593:v>.35f?0x2592:0x2591,s.p[idx(v*12,11)]);
        }
    }
    const double moons[][3]={{22+14*sin(t*.06),4,2.4},{62-18*sin(t*.09+1),8,1.4}};
    for(auto &m:moons)for(int y=(int)floor(m[1]-m[2]);y<=m[1]+m[2];++y)for(int x=(int)floor(m[0]-m[2]*2);x<=m[0]+m[2]*2;++x) {
        const double d=hypot((x-m[0])/(m[2]*2),(y-m[1])/m[2]);if(d<1)s.g.put(x,y,d<.5?0x2588:0x2593,s.p[12+(d<.5?2:x<m[0]?0:1)]);
    }
    for(int x=0;x<100;++x)for(int y=s.mesa[x];y<=18;++y) {
        const bool stripe=(y-s.mesa[x])%3==0;const int lit=x>0&&s.mesa[x-1]>s.mesa[x]?3:stripe?2:1;s.g.put(x,y,stripe?0x2593:0x2588,s.p[15+lit]);
    }
    for(int x=28;x<=85;++x) { s.g.put(x,27,0x2584,s.p[33]);s.g.put(x,28,0x2580,s.p[32]); }
    const int domes[][4]={{28,28,11,0},{48,26,7,1},{68,29,13,0},{85,26,6,1}};
    for(auto &d:domes) {
        const int cx=d[0],by=d[1],rad=d[2];
        for(int y=by-(rad+1)/2;y<=by;++y)for(int x=cx-rad;x<=cx+rad;++x) {
            const double dx=double(x-cx)/rad,dy=double(by-y)/(rad*.5),d2=dx*dx+dy*dy;if(d2>1)continue;
            const float l=clamp(-dx*.55f+dy*.3f+sqrtf(1-d2)*.45f);const bool rib=d[3]?(y-by)%2==0:(x-cx)%3==0;
            const int k=(int)floorf(l*5)-(rib?1:0);s.g.put(x,y,rib?0x2592:l>.55f?0x2588:0x2593,s.p[31+(k<0?0:k>4?4:k)]);
        }
        for(int x=cx-rad+2;x<=cx+rad-2;x+=3) { const auto &l=s.lights[(x+by)%30];s.g.put(x,by-1,sin(t*.9+l[1])>-.5?0x25aa:0xb7,s.p[36+(l[0]<.3)]); }
    }
    s.g.put(12,31,sin(t*4)>0?0x25cf:0x2022,s.p[38]);s.g.text(9,32,U"▀▀▀▀▀▀▀",s.p[32]);
    const float storm=float(.5+.5*sin(t*.35));
    // Preserve double coordinate evaluation, but compute the expensive sine
    // once per column, and the Gaussian envelope once per row.
    double drift[100];float nx[100];
    for(int x=0;x<100;++x) { drift[x]=sin(x*.03+t*.2)*.5;nx[x]=float(x*.05-t*.9); }
    for(int y=0;y<36;++y) {
        const float q=(y-21)/9.f,band=expf(-q*q),strength=.4f+storm*.8f;
        // Value noise is in [0,1]; even its maximum cannot light these rows.
        if(.55f*2.2f*band*strength<=.4f)continue;
        for(int x=0;x<100;++x) {
            const float n=fbm(nx[x],float(y*.12+drift[x]),3,31);
            const float a=(n-.45f)*2.2f*band*strength;
            if(a>.4f)s.g.put(x,y,a>.9f?0x2592:0x2591,s.p[39+idx(a*3,3)]);
        }
    }
    s.g.finish(out);
    // The original #a4a8b4 lift has green=227 (JS double evaluates the
    // half boundary just below 227.5); the float helper rounds it to 228.
    // Correct that swatch locally, preserving the shared renderer unchanged.
    for(unsigned i=0;i<ISCREEN_SCENE_BYTES;i+=3)
        if(out[i]&&out[i+1]==0x3e&&out[i+2]==0xdf)out[i+1]=0x1e;
    return true;
}
}
namespace rocket {
struct Star { int x,y;double ph; };
struct State { Grid<96,40> g;uint32_t p[59];Star stars[60];int hills[96]; };
const uint32_t shades[]={0x2591,0x2592,0x2593,0x2588};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr);
    const uint32_t sky[]={0x070b22,0x161d4a,0x33306e,0x6a3c78,0xb0546a,0xec8a52,0xffc070},ground[]={0x05060c,0x0e1018,0x1a1a26,0x2a2630},hull[]={0x4a5060,0x8a92a2,0xc8ced8,0xf2f4f8},fire[]={0x8a1a04,0xe0500a,0xff9a20,0xffd860,0xfff8e0},smoke[]={0x2a2a34,0x56545e,0x8a8690,0xbcb6b8,0xe6e0dc},lit[]={0x6a3a24,0xb8682e,0xf0a050,0xffd8a0};
    gradient(s.p,14,sky,7);s.p[14]=0xc0c8ff;gradient(s.p+15,4,ground,4);gradient(s.p+19,6,hull,4);s.p[25]=0x7a1a14;s.p[26]=0xc83a28;s.p[27]=0xff6a4a;
    gradient(s.p+28,8,fire,5);gradient(s.p+36,8,smoke,5);gradient(s.p+44,6,lit,4);s.p[50]=0x2a2e3a;s.p[51]=0x4a5060;s.p[52]=0xc8302a;
    Random r{31};for(auto &st:s.stars) { st.x=int(r.next()*96);st.y=int(r.next()*14);st.ph=r.next()*6.283185307179586; }
    for(int x=0;x<96;++x)s.hills[x]=pilot::roundjs(32-2.5*pilot::fbm(x*.05,3,3,6));
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr);const double t=us/1e6,lt=fmod(t,13.0);s.g.clear();
    const float ign=clamp(float((lt-1.2)/.6)),rise=lt>2.4?float(.95*(lt-2.4)*(lt-2.4)):0,base=33-rise,fade=clamp(float((13-lt)/2.2));
    const float smokeR=float(lt<1.2?0:fmin(34,2+6.5*(lt-1.2)))*fade,flick=float(.5+.5*sin(t*37)*sin(t*23)),glow=ign*(base>-6?1.f:.4f)*fade;
    const float glow_y = fmaxf(base + 3, 4);
    const float sky_ink[] = {iscreen_scene_ink(0x2591), iscreen_scene_ink(0x2592), iscreen_scene_ink(0x2593)};
    float sky_noise_x[96];
    for (int x = 0; x < 96; ++x) sky_noise_x[x] = float(x * .04 + t * .02);
    for (int y = 0; y < 34; ++y) {
        const float dy = y - glow_y;
        for (int x = 0; x < 96; ++x) {
            // The opaque terrain replaces this part of the sky later.
            if (y >= s.hills[x]) continue;
            const float v = clamp(y / 34.f + (fbm(sky_noise_x[x], y * .2f, 3, 2) - .5f) * .25f);
            const float dx = (x - 52) / 2.f;
            const float fl = glow > 0 ? glow * expf(-sqrtf(dx * dx + dy * dy) / 10) * .6f : 0;
            const float light = v + fl;
            s.g.cells[y * 96 + x] = {s.p[idx(clamp(light) * 14, 13)], sky_ink[light > .55f ? 2 : v > .25f ? 1 : 0]};
        }
    }
    for(auto &st:s.stars)if(sin(t*1.3+st.ph)>-.2)s.g.put(st.x,st.y,0xb7,s.p[14]);
    for(int x=0;x<96;++x)for(int y=s.hills[x];y<40;++y) {
        const float lit=glow*expf(-hypotf((x-52)/2.5f,y-34)/4)*(y>=34?.9f:.4f);
        if(lit>.2f)s.g.put(x,y,0x2592,s.p[44+idx(lit*6,5)]);else s.g.put(x,y,y>=34?0x2588:0x2593,s.p[15+(y>=34?idx(1+floorf((y-34)/2.f),3):0)]);
    }
    for(int y=9;y<34;++y) { s.g.put(41,y,0x2551,s.p[51]);s.g.put(45,y,0x2551,s.p[51]);s.g.text(42,y,y%2?U"╲ ╱":U" ╳ ",s.p[50]); }
    s.g.text(41,8,U"╔═══╗",s.p[51]);s.g.put(43,7,0x25cf,s.p[50+((int)floor(t*2)%2?2:0)]);if(lt<2.2)s.g.text(46,16,U"════",s.p[51]);
    if (lt > 2.4) for (int y = (int)fmaxf(0, floorf(base + 3)); y < 34; ++y) {
        const float age = float(fmax(0, lt - 2.4 - sqrt(fmax(0, 33 - y) / .95)));
        const float width = .8f + age * 1.6f;
        const float noise_y = float(y * .3 + t * .6);
        const float cooling = clamp(1.3f - age * .12f);
        const float hot = expf(-(y - base - 3) / 4) * ign;
        for (int x = (int)floorf(52 - width - 2); x <= 52 + width + 2; ++x) {
            const float d = fabsf(x + .5f - 52) / width;
            if (d >= 1) continue;
            const float noise = fbm(x * .25f, noise_y, 3, 4);
            const float density = (1 - d) * (.6f + noise * .8f) * fade * cooling;
            if (density > .15f) {
                const int shade = hot > .35f ? 28 + idx(hot * 7, 7) : 36 + idx(2 + density * 5, 7);
                s.g.put(x, y, shades[idx(density * 4, 3)], s.p[shade]);
            }
        }
    }
    if (smokeR > 0) {
        const int x_start = (int)floorf(52 - smokeR - 3);
        const int x_end = (int)(52 + smokeR + 3);
        float noise_x[96], distance_x[96];
        for (int x = x_start; x <= x_end; ++x) {
            const int side = x < 52 ? -1 : 1;
            noise_x[x] = float(x * .13 - side * lt * .25);
            distance_x[x] = (x - 52) / smokeR;
        }
        for (int y = (int)fmaxf(0, floorf(34 - smokeR * .45f - 2)); y < 36; ++y) {
            const float dy = (34 - y) / (smokeR * .42f + 2);
            const float noise_y = float(y * .28 - lt * .15);
            for (int x = x_start; x <= x_end; ++x) {
                const float dx = distance_x[x];
                const float d = sqrtf(dx * dx + dy * dy);
                // With noise limited to [0, 1], density cannot reach .2 beyond this radius.
                if (d > 1.3f) continue;
                const float noise = fbm(noise_x[x], noise_y, 4, 9);
                const float density = (1 - d) * 1.6f + (noise - .5f) * 1.3f;
                if (density > .2f) {
                    const float warm = glow * expf(-hypotf((x - 52) / 3.f, (y - 34) * 1.5f) / 6);
                    const int shade = warm > .3f ? 44 + idx(warm * 7, 5) : 36 + idx(1 + noise * 7, 7);
                    s.g.put(x, y, shades[idx(density * 3, 3)], s.p[shade]);
                }
            }
        }
    }
    const int top=(int)floorf(base-19);
    for(int i=0;i<20;++i) {
        const int y=top+i;if(y<0||y>=40)continue;const float w=i<6?.4f+i*.5f:i>=16?3+(i-16)*.9f:3;
        for(int x=(int)floorf(52-w);x<=(int)ceilf(52+w-1);++x) {
            const float u=(x+.5f-52)/fmaxf(1,w);if(fabsf(u)>1.05f)continue;const float shade=clamp(.75f-u*.55f+(i<6?.1f:0));const bool fin=i>=16&&fabsf(x+.5f-52)>3;
            int k=19+idx(shade*6,5);if(fin||(i>=6&&i<=7)||(i>=14&&i<=15))k=25+idx(shade*3,2);uint32_t ch=i==0?0x25b2:0x2588;
            if(fin&&(x==(int)floorf(52-w)||x==(int)ceilf(52+w-1)))ch=x<52?0x259f:0x2599;
            if(i==9&&fabsf(x+.5f-52)<1) { ch=0x25cf;k=27; }s.g.put(x,y,ch,s.p[k]);
        }
    }
    if(ign>0) {
        const float len=(3+ign*5+flick*2)*(lt>2.4?1.25f:1);
        for(int j=0;j<len;++j) {
            const int y=(int)floorf(base+1+j);if(y<0||y>=40)continue;const float f=j/len,w=2.6f*(1-f*.8f)+flick*.5f;
            for(int x=(int)floorf(52-w);x<=52+w;++x) {
                const float d=fabsf(x+.5f-52)/w,v=clamp((1-f)*(1.15f-d)+(fbm(x*.6f,float(y*.6-t*9),2,3)-.5f)*.5f);
                if(v>.12f)s.g.put(x,y,shades[idx(v*4.5f,3)],s.p[28+idx(v*9,7)]);
            }
        }
    }
    s.g.finish(out);return true;
}
}
static_assert(sizeof(lunar::State)<=90*1024,"bounded lunar workspace");
static_assert(sizeof(mars::State)<=60*1024,"bounded Mars workspace");
static_assert(sizeof(rocket::State)<=32*1024,"bounded rocket workspace");
}
extern "C" const iscreen_scene_program_t iscreen_scene_lunar_base={"lunar-base",sizeof(lunar::State),lunar::reset,lunar::render};
extern "C" const iscreen_scene_program_t iscreen_scene_mars_colony={"mars-colony",sizeof(mars::State),mars::reset,mars::render};
extern "C" const iscreen_scene_program_t iscreen_scene_rocket_launch={"rocket-launch",sizeof(rocket::State),rocket::reset,rocket::render};
