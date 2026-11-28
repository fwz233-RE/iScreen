/*
 * Native procedural ports of Studio library/pieces/{rain-shower,snowfall,rainbow-arc}.js
 * and library/lib/kit.js. Source dimensions, seeds, palettes, layer order and
 * real-time equations retained; caller samples at ISCREEN_SCENE_FPS (30 Hz).
 * Float noise may differ from JS at discrete palette/glyph thresholds.
 * Bounded caller-owned PSRAM state; no allocation or stored animation frames.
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

namespace {
namespace weather {
constexpr int W = 96, H = 34, N = W * H;
constexpr double TAU = 6.28318530717958647692;
enum Glyph { light, medium, dark, full, approx, tilde, comma, quote, backslash,
             circle, left, right, dot, triangle, upper, slash, star, middot,
             bullet, disc, lower, low1, low2, low3, low5, low6, low7, glyph_count };
constexpr uint32_t glyphs[] = {0x2591,0x2592,0x2593,0x2588,0x2248,'~',',','\'',
    '\\','o','(',')','.',0x25b2,0x2580,'/','*',0xb7,0x2022,0x25cf,0x2584,
    0x2581,0x2582,0x2583,0x2585,0x2586,0x2587};
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int band(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
int roundjs(double v) { return int(std::floor(v + .5)); }
float hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u + uint32_t(seed)*2147483647u;
    h = (h ^ (h >> 13))*1274126177u;
    return float(h ^ (h >> 16))*(1.0f/4294967296.0f);
}
float noise(float x, float y, int seed = 0) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x-ix, v = y-iy;
    u *= u*(3-2*u); v *= v*(3-2*v);
    const float a=hash(ix,iy,seed), b=hash(ix+1,iy,seed);
    const float c=hash(ix,iy+1,seed), d=hash(ix+1,iy+1,seed);
    return (a+(b-a)*u) + ((c+(d-c)*u)-(a+(b-a)*u))*v;
}
float fbm(float x, float y, int octaves, int seed) {
    float sum=0, amp=.5f, norm=0;
    for (int i=0;i<octaves;++i) {
        sum += amp*noise(x,y,seed+i*17); norm += amp;
        amp *= .5f; x *= 2; y *= 2;
    }
    return sum/norm;
}
struct Random {
    uint32_t a;
    double next() {
        a += 0x6d2b79f5u;
        uint32_t t=(a^(a>>15))*(a|1u);
        t ^= t+(t^(t>>7))*(t|61u);
        return double(t^(t>>14))/4294967296.0;
    }
};
template<size_t C> void gradient(uint32_t *out, int n, const uint32_t (&stops)[C]) {
    for (int i=0;i<n;++i) {
        const double t=double(i)/(n-1)*(C-1);
        const int j=int(std::fmin(double(C-2),std::floor(t)));
        out[i]=0;
        for (int shift=0;shift<=16;shift+=8) {
            const int a=(stops[j]>>shift)&255, b=(stops[j+1]>>shift)&255;
            out[i] |= uint32_t(roundjs(a+(b-a)*(t-j)))<<shift;
        }
    }
}
struct Grid {
    iscreen_scene_cell_t cells[N];
    float ink[glyph_count];
    void reset() { for (int i=0;i<glyph_count;++i) ink[i]=iscreen_scene_ink(glyphs[i]); }
    void put(int x,int y,Glyph ch,uint32_t rgb) {
        if (x>=0 && x<W && y>=0 && y<H) cells[x+y*W]={rgb,ink[ch]};
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,out);
    }
};
namespace rain {
constexpr int horizon=21;
struct Drop { double x,phase,period,near; int land,landing_x; bool wet; };
struct State {
    Grid g;
    uint32_t pal[38];
    iscreen_scene_cell_t terrain[W*(H-15)];
    float puddle[W*(H-horizon)];
    uint8_t hill[W];
    Drop drops[300];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); s.g.reset();
    const uint32_t sky[]={0x151c28,0x27344a,0x43577a,0x6f86a8,0x9fb2cc};
    const uint32_t hill[]={0x0b1512,0x173026,0x24483a};
    const uint32_t ground[]={0x0a1114,0x152229,0x22394a,0x3a5a72};
    const uint32_t puddle[]={0x24405e,0x3f6488,0x6e94bc,0xa8c4e0};
    const uint32_t rain[]={0x5f7ea6,0x9bb8de,0xe6f0ff};
    gradient(s.pal,14,sky); gradient(s.pal+14,5,hill); gradient(s.pal+19,8,ground);
    gradient(s.pal+27,6,puddle); gradient(s.pal+33,5,rain);
    for (int x=0;x<W;++x) {
        s.hill[x]=uint8_t(horizon-1-int(std::floor(fbm(x*.04f,2,3,9)*5)));
        for (int y=s.hill[x];y<horizon;++y) {
            const float v=fbm(x*.2f,y*.5f,2,4);
            s.g.put(x,y,v>.55f?dark:full,s.pal[14+band((y-s.hill[x])*.8f+v*2,4)]);
        }
    }
    for (int y=horizon;y<H;++y) for (int x=0;x<W;++x) {
        const float d=float(y-horizon)/(H-horizon);
        const float p=fbm(x*.06f/(.4f+d),y*.35f,3,5);
        s.puddle[x+(y-horizon)*W]=p;
        const float v=clamp(p*.9f+d*.3f+noise(x*.7f,y*1.1f,8)*.2f);
        s.g.put(x,y,v>.62f?dark:v>.42f?medium:light,s.pal[19+band(v*8,7)]);
        if (y>horizon+1 && noise(x*1.7f,y*2.1f,6)>.8f)
            s.g.put(x,y,x%2?comma:quote,s.pal[18]);
    }
    std::memcpy(s.terrain,s.g.cells+15*W,sizeof(s.terrain));
    Random r{11};
    for (Drop &d:s.drops) {
        d.land=horizon+int(std::floor(std::pow(r.next(),.8)*(H-horizon)));
        d.near=double(d.land-horizon)/(H-horizon); d.x=r.next()*(W+20)-10;
        d.phase=r.next(); d.period=.6+r.next()*.5-d.near*.2;
        d.landing_x=roundjs(d.x+d.land*.35);
        const int x=d.landing_x<0?0:d.landing_x>=W?W-1:d.landing_x;
        d.wet=s.puddle[x+(d.land-horizon)*W]>.56;
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    std::memcpy(s.g.cells+15*W,s.terrain,sizeof(s.terrain));
    for (int y=0;y<horizon;++y) for (int x=0;x<W;++x) {
        if (y>=s.hill[x]) continue;
        const float c=fbm(x*.03f+t*.06f,y*.14f-t*.02f,4,1);
        const float v=clamp(.15f+float(y)/horizon*.5f+(c-.5f)*1.1f);
        s.g.put(x,y,Glyph(light+band(v*4,3)),s.pal[band(v*14,13)]);
    }
    for (int y=horizon;y<H;++y) for (int x=0;x<W;++x) {
        const float p=s.puddle[x+(y-horizon)*W];
        if (p<=.56f) continue;
        const float a=noise(x*.5f-t*1.5f,y*1.3f+t,3);
        const float v=clamp((p-.56f)*3+a*.5f+float(y-horizon)/(H-horizon)*.15f);
        s.g.put(x,y,a>.6f?approx:a>.35f?tilde:medium,s.pal[27+band(v*6,5)]);
    }
    const double seconds=double(us)/1000000;
    for (const Drop &d:s.drops) {
        const double f=std::fmod(seconds/d.period+d.phase,1.0);
        if (f<.8) {
            const double yh=f/.8*(d.land+3)-3;
            for (int k=0;k<1+int(std::floor(d.near*3));++k) {
                const int y=int(std::floor(yh-k));
                if (y<0 || y>d.land) continue;
                s.g.put(roundjs(d.x+y*.35),y,d.near>.4?backslash:k?quote:backslash,
                        s.pal[33+1+int(std::floor(d.near*3))-(k?1:0)]);
            }
        } else {
            const double a=(f-.8)/.2;
            const uint32_t col=s.pal[33+(a<.5?4:2)];
            const int x=d.landing_x;
            if (d.wet) {
                const int radius=roundjs(a*(1+d.near*3));
                if (!radius) s.g.put(x,d.land,circle,col);
                else { s.g.put(x-radius,d.land,left,col); s.g.put(x+radius,d.land,right,col); }
            } else if (a<.6) {
                s.g.put(x-1,d.land-1,quote,col); s.g.put(x+1,d.land-1,quote,col);
                s.g.put(x,d.land,dot,col);
            }
        }
    }
    s.g.finish(out); return true;
}
} // namespace rain
namespace snow {
struct Flake { double x,y,phase,speed; Glyph glyph; uint8_t layer; };
struct State {
    Grid g;
    iscreen_scene_cell_t terrain[N];
    uint32_t pal[33];
    uint8_t mountain[W];
    float base[W],shape[W],height[W],snow_noise[W*12];
    Flake flakes[242];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); s.g.reset();
    const uint32_t sky[]={0x0a1230,0x1b2a5a,0x36508a,0x5f7cb2};
    const uint32_t mtn[]={0x3b4f7a,0x6d84b0,0xa8bad8};
    const uint32_t pine[]={0x06140f,0x103024,0x1d4a36};
    const uint32_t snow[]={0x7f97c2,0xb4c6e4,0xe3ecfa,0xffffff};
    gradient(s.pal,12,sky); gradient(s.pal+12,6,mtn); gradient(s.pal+18,4,pine);
    gradient(s.pal+22,8,snow); s.pal[30]=0x6f85b5; s.pal[31]=0xb9c9ea; s.pal[32]=0xffffff;
    for (int x=0;x<W;++x) {
        s.mountain[x]=uint8_t(10+int(std::floor(fbm(x*.03f,1,4,3)*9)));
        for (int y=s.mountain[x];y<H;++y) {
            const bool cap=y-s.mountain[x]<2+noise(x*.3f,1)*2;
            s.g.put(x,y,cap?full:dark,s.pal[12+(cap?5:band(noise(x*.2f,y*.4f,2)*4,4))]);
        }
        s.base[x]=3.2f+fbm(x*.05f,7,3,2)*3;
        s.shape[x]=1+3*fbm(x*.07f,3,3,4);
        for (int y=22;y<H;++y) s.snow_noise[x+(y-22)*W]=(noise(x*.4f,y*.9f,5)-.5f)*.4f;
    }
    Random r{23};
    for (int i=0;i<16;++i) {
        const int x=int(std::floor((i+.5)*W/16+(r.next()-.5)*4));
        const int h=5+int(std::floor(r.next()*7));
        for (int k=0;k<=h;++k) {
            const int hw=int(std::floor(k*.6-(k%3)*.4));
            for (int dx=-hw;dx<=hw;++dx) {
                const bool edge=dx==-hw || dx==hw, snowy=edge && k%3==2;
                s.g.put(x+dx,H-4-h+k,k==0?triangle:snowy?upper:edge?(dx<0?slash:backslash):dark,
                        s.pal[snowy?28:18+1+(dx>0?1:0)+(k%3==0?1:0)]);
            }
        }
    }
    std::memcpy(s.terrain,s.g.cells,sizeof(s.terrain));
    int i=0;
    const int counts[]={140,70,32};
    const Glyph first[]={middot,bullet,disc}, second[]={dot,star,star};
    for (int layer=0;layer<3;++layer) for (int j=0;j<counts[layer];++j) {
        Flake &f=s.flakes[i++]; f.x=r.next()*W; f.y=r.next()*(H+2);
        f.phase=r.next()*TAU; f.speed=.5+r.next(); f.layer=uint8_t(layer);
        f.glyph=std::sin(f.phase*7)>.3?second[layer]:first[layer];
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    const double seconds=double(us)/1000000;
    std::memcpy(s.g.cells,s.terrain,sizeof(s.terrain));
    for (int x=0;x<W;++x) for (int y=0;y<s.mountain[x];++y) {
        const float c=fbm(x*.03f+t*.03f,y*.12f,3,1);
        const float v=clamp(.2f+float(y)/H*.55f+(c-.5f)*.7f);
        s.g.put(x,y,Glyph(light+band(v*3.2f,2)),s.pal[band(v*12,11)]);
    }
    const float pile=float(.5-.5*std::cos(TAU*seconds/40));
    constexpr Glyph low[]={low1,low2,low3,lower,low5,low6,low7,full};
    for (int x=0;x<W;++x) {
        s.height[x]=s.base[x]+pile*s.shape[x];
        const float top=H-s.height[x]; const int ty=int(std::floor(top));
        for (int y=ty+1;y<H;++y) {
            const float v=clamp(.95f-(y-top)*.1f+s.snow_noise[x+(y-22)*W]);
            s.g.put(x,y,v>.5f?full:dark,s.pal[22+band(v*8,7)]);
        }
        const int level=roundjs((1-(top-ty))*8);
        s.g.put(x,ty,low[(level<1?1:level>8?8:level)-1],s.pal[29]);
        if (noise(x*1.3f,float(std::floor(seconds*3)),9)>.86f) s.g.put(x,ty+1,star,s.pal[32]);
    }
    const double speed[]={2.2,4.5,8}, sway[]={.6,1.4,2.4};
    for (const Flake &f:s.flakes) {
        const double y=std::fmod(f.y+seconds*speed[f.layer]*f.speed,H+2)-1;
        double x=std::fmod(f.x+seconds*1.2*f.speed+std::sin(seconds*.9*f.speed+f.phase)*sway[f.layer],W);
        if (x<0) x+=W;
        const int xi=int(std::floor(x));
        if (y>=H-s.height[xi]-.3) continue;
        s.g.put(xi,int(std::floor(y)),f.glyph,s.pal[30+f.layer]);
    }
    s.g.finish(out); return true;
}
} // namespace snow
namespace rainbow {
struct Drop { double x,phase,speed; };
struct Arc { uint16_t cell; uint8_t band; float angle; };
struct State {
    Grid g;
    uint32_t pal[48];
    uint16_t blue[N];
    uint8_t hill[W];
    float hill_noise[W*16];
    Arc arcs[N]; unsigned int arc_count;
    Drop drops[220];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr); s.g.reset();
    const uint32_t grey[]={0x3a4250,0x5a6474,0x848e9c,0xb0b8c2};
    const uint32_t blue[]={0x2e72c4,0x5a9ade,0x8ec0ec,0xcce4f6};
    const uint32_t cloud[]={0x6a7280,0xa8b0bc,0xe8eef4,0xffffff};
    const uint32_t hill[]={0x1a4a1e,0x2e6a26,0x4a8c30,0x76b040};
    const uint32_t bow[]={0xe8403a,0xf48a2e,0xf6d23a,0x5cc048,0x3a8ae0,0x4a4ab8,0x8a4ac0};
    gradient(s.pal,8,grey); gradient(s.pal+8,8,blue); gradient(s.pal+16,6,cloud);
    gradient(s.pal+22,8,hill); s.pal[30]=0x8aa0c0; s.pal[31]=0xc8d8ec;
    for (int i=0;i<7;++i) {
        s.pal[32+i]=bow[i]; const uint32_t stops[]={0x8090a8,bow[i]};
        uint32_t dim[3]; gradient(dim,3,stops); s.pal[39+i]=dim[1];
    }
    s.pal[46]=0xffe680; s.pal[47]=0xfff6c8;
    Random r{12};
    for (Drop &d:s.drops) { d.x=r.next()*(W+20); d.phase=r.next(); d.speed=.8+r.next()*.5; }
    for (int x=0;x<W;++x) {
        s.hill[x]=uint8_t(24-int(std::floor(fbm(x*.03f,1,3,2)*6))+
                         int(std::floor(std::fmax(0.0,std::sin(x*.05))*2)));
        for (int y=s.hill[x];y<H;++y) s.hill_noise[x+(y-18)*W]=fbm(x*.1f,y*.4f,2,5);
    }
    s.arc_count=0;
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        uint32_t h=(uint32_t(x)*374761393u+uint32_t(y)*668265263u)*1274126177u;
        h ^= h>>15; s.blue[x+y*W]=uint16_t(h%1000);
        // These expensive static functions are evaluated only once.
        const double band=(26-std::hypot((x-48)/2.0,double(y-31)))/1.1;
        if (band<0 || band>=7) continue;
        s.arcs[s.arc_count++]={uint16_t(x+y*W),uint8_t(std::floor(band)),
            float(std::abs(std::atan2(double(31-y),(x-48)/2.0)-TAU/4)/(TAU/4)*.6)};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const double seconds=double(us)/1000000;
    const float t=float(seconds);
    const double p=std::fmod(seconds+7,18);
    // Keep cycle/dither boundaries in JS precision: equality controls whole cells.
    const auto limit=[](double v) { return v<0?0.0:v>1?1.0:v; };
    const double clear=limit((p-3.5)/3)*(1-limit((p-15.5)/2.5));
    const double rain=1-limit((p-2.5)/3)+limit((p-15)/2.5);
    const double bow=limit((p-5.5)/3)*(1-limit((p-13.5)/2));
    for (int y=0;y<H;++y) {
        const float v=clamp(.25f+float(y)/H*.7f);
        for (int x=0;x<W;++x) s.g.put(x,y,Glyph(light+band(v*3,2)),
            s.pal[(double(s.blue[x+y*W])/1000<clear?8:0)+band(v*8,7)]);
    }
    if (clear>.3f) for (int y=1;y<8;++y) for (int x=74;x<92;++x) {
        const float dx=(x-83)*.5f, dy=float(y-4), d2=dx*dx+dy*dy;
        if (d2<2.6f*2.6f) s.g.put(x,y,full,s.pal[47]);
        else if (d2<3.6f*3.6f && clear>.6f) s.g.put(x,y,medium,s.pal[46]);
    }
    if (bow>0) for (unsigned int i=0;i<s.arc_count;++i) {
        const Arc &a=s.arcs[i]; const float reveal=clamp(bow*1.6f-a.angle);
        if (reveal>0) s.g.put(a.cell%W,a.cell/W,reveal>.6f?full:reveal>.3f?dark:medium,
                             s.pal[(reveal>.6f?32:39)+a.band]);
    }
    for (int y=0;y<12;++y) for (int x=0;x<W;++x) {
        const float c=fbm(x*.05f-t*1.2f*.05f*(1+clear*3),y*.2f,4,7);
        const float thr=.42f+clear*.2f+float(y)/12*.12f;
        if (c<=thr) continue;
        const float v=clamp((c-thr)*4+clear*.5f-y*.03f);
        s.g.put(x,y,v>.6f?full:v>.3f?dark:medium,s.pal[16+band(v*4+clear*2,5)]);
    }
    if (rain>.02f) for (const Drop &d:s.drops) {
        if (d.phase>rain) continue;
        const double y=std::fmod(d.phase*7+seconds*d.speed*1.5,1.0)*26+6;
        int x=roundjs(d.x-y*.2-seconds*2)%(W+20); if (x<0) x+=W+20;
        if (y<s.hill[x>=W?W-1:x]) {
            s.g.put(x,int(std::floor(y)),slash,s.pal[31]);
            s.g.put(x+1,int(std::floor(y-1)),quote,s.pal[30]);
        }
    }
    for (int x=0;x<W;++x) for (int y=s.hill[x];y<H;++y) {
        const float n=s.hill_noise[x+(y-18)*W];
        const float v=clamp(.4f+clear*.35f-(y-s.hill[x])*.03f+(n-.5f)*.6f);
        s.g.put(x,y,y==s.hill[x]?lower:n>.55f?dark:full,s.pal[22+band(v*8,7)]);
    }
    s.g.finish(out); return true;
}
} // namespace rainbow
static_assert(ISCREEN_SCENE_FPS==30,"weather motion requires 30 Hz sampling");
static_assert(sizeof(rain::State)<=64*1024,"rain state budget");
static_assert(sizeof(snow::State)<=72*1024,"snow state budget");
static_assert(sizeof(rainbow::State)<=80*1024,"rainbow state budget");
} // namespace weather
} // namespace
extern "C" const iscreen_scene_program_t iscreen_scene_rain_shower = {
    "rain-shower",sizeof(weather::rain::State),weather::rain::reset,weather::rain::render};
extern "C" const iscreen_scene_program_t iscreen_scene_snowfall = {
    "snowfall",sizeof(weather::snow::State),weather::snow::reset,weather::snow::render};
extern "C" const iscreen_scene_program_t iscreen_scene_rainbow_arc = {
    "rainbow-arc",sizeof(weather::rainbow::State),weather::rainbow::reset,weather::rainbow::render};
