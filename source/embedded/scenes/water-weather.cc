/*
 * Native ports of Studio library/pieces/{ocean-waves,tornado,waterfall}.js.
 * Original dimensions, palette, layer order, seeds and continuous content time.
 * Static terrain and geometry are prepared at reset; per-cell noise uses the
 * Cortex-M33 float FPU. Discrete geometry and seeded particles retain doubles.
 * No allocation, frame decimation or stored animation frames.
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
constexpr double PI = 3.14159265358979323846, TAU = PI * 2;
enum Glyph { light, medium, dark, full, lower, upper, approx, tilde, dash,
             percent, vertical, pipe, triangle, square, middot, slash, glyph_count };
constexpr uint32_t glyphs[] = {0x2591,0x2592,0x2593,0x2588,0x2584,0x2580,
    0x2248,'~','-','%',0x2502,'|',0x25b2,0x25aa,0xb7,'/'};
float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
int band(float v, int last) { return int(std::fmin(float(last), std::floor(v))); }
uint32_t hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u + uint32_t(seed)*2147483647u;
    h = (h ^ (h >> 13))*1274126177u;
    return h ^ (h >> 16);
}
float noise(float x, float y, int seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x-ix, v = y-iy;
    u *= u*(3-2*u); v *= v*(3-2*v);
    constexpr float scale = 1.0f/4294967296.0f;
    const float a = float(hash(ix,iy,seed))*scale, b = float(hash(ix+1,iy,seed))*scale;
    const float c = float(hash(ix,iy+1,seed))*scale, d = float(hash(ix+1,iy+1,seed))*scale;
    const float top = a+(b-a)*u;
    return top+((c+(d-c)*u)-top)*v;
}
float fbm(float x, float y, int octaves, int seed) {
    float sum=0, amp=.5f, norm=0;
    for (int i=0;i<octaves;++i) {
        sum += amp*noise(x,y,seed+i*17); norm += amp;
        amp *= .5f; x *= 2; y *= 2;
    }
    return sum/norm;
}
// Double noise is only needed once for cliff boundaries and the static terrain.
double noise_exact(double x, double y, int seed) {
    const int ix=int(std::floor(x)), iy=int(std::floor(y));
    double u=x-ix, v=y-iy; u*=u*(3-2*u); v*=v*(3-2*v);
    const double a=hash(ix,iy,seed)/4294967296.0, b=hash(ix+1,iy,seed)/4294967296.0;
    const double c=hash(ix,iy+1,seed)/4294967296.0, d=hash(ix+1,iy+1,seed)/4294967296.0;
    const double top=a+(b-a)*u;
    return top+((c+(d-c)*u)-top)*v;
}
double fbm_exact(double x, double y, int octaves, int seed) {
    double sum=0, amp=.5, norm=0;
    for (int i=0;i<octaves;++i) {
        sum+=amp*noise_exact(x,y,seed+i*17); norm+=amp; amp*=.5; x*=2; y*=2;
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
            out[i] |= uint32_t(std::floor(a+(b-a)*(t-j)+.5))<<shift;
        }
    }
}
template<int W, int H> struct Grid {
    iscreen_scene_cell_t cells[W*H];
    float ink[glyph_count];
    void reset() { for (int i=0;i<glyph_count;++i) ink[i]=iscreen_scene_ink(glyphs[i]); }
    void put(int x,int y,Glyph glyph,uint32_t rgb) {
        if (x>=0 && x<W && y>=0 && y<H) cells[x+y*W]={rgb,ink[glyph]};
    }
    void point(double x,double y,Glyph glyph,uint32_t rgb) {
        put(int(std::floor(x)),int(std::floor(y)),glyph,rgb);
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,out);
    }
};

namespace waterfall {
constexpr int W=90, H=38, pool=29, cx=45;
struct Spray { double ox, phase, speed, height; };
struct State {
    Grid<W,H> g;
    uint32_t pal[44];
    iscreen_scene_cell_t terrain[W*H];
    int left[pool+1], right[pool+1];
    float pool_distance[W*(H-pool)], mist_distance[53*10];
    Spray spray[110];
};
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t rock[]={0x0e1012,0x1e2226,0x30363a,0x464e52,0x62686a};
    const uint32_t moss[]={0x1a3a16,0x2a5a1e,0x3e7a26,0x5a9a32};
    const uint32_t water[]={0x1a4a6a,0x2a6a8e,0x4a90b4,0x7ab8d4,0xb4dcec,0xeaf8ff};
    const uint32_t pool_colors[]={0x062030,0x0c3448,0x164c64,0x24687e};
    const uint32_t mist[]={0x8ab4c8,0xc4e0ec,0xffffff}, sky[]={0x6a9ac8,0xa4c8e4};
    gradient(s.pal,10,rock); gradient(s.pal+10,6,moss); gradient(s.pal+16,14,water);
    gradient(s.pal+30,8,pool_colors); gradient(s.pal+38,3,mist); gradient(s.pal+41,3,sky);
    Random r{6};
    for (Spray &p:s.spray) { p.ox=(r.next()-.5)*2; p.phase=r.next(); p.speed=.6+r.next()*.9; p.height=3+r.next()*9; }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const double n=fbm_exact(x*.12,y*.25,4,2);
        const bool crack=noise_exact(x*.5,y*.3,7)>.78;
        const double v=std::fmax(0.0,std::fmin(1.0,.2+n*.7-std::abs(x-cx)*.004));
        const bool mossy=fbm_exact(x*.1,y*.2,3,9)>.58;
        if (mossy && !crack) s.g.put(x,y,n>.5?dark:percent,s.pal[10+int(std::fmin(5.0,std::floor(v*6)))]);
        else s.g.put(x,y,crack?medium:n>.55?full:dark,s.pal[int(std::fmin(9.0,std::floor(v*10)-(crack?2:0)))]);
    }
    for (int y=0;y<3;++y) for (int x=cx-18;x<=cx+18;++x) s.g.put(x,y,medium,s.pal[41+y%3]);
    std::memcpy(s.terrain,s.g.cells,sizeof s.terrain);
    for (int y=0;y<=pool;++y) {
        s.left[y]=cx-13+int(std::floor(fbm_exact(y*.15,1,2,3)*4))-(y<4?3-y:0);
        s.right[y]=cx+13-int(std::floor(fbm_exact(y*.15,5,2,3)*4))+(y<4?3-y:0);
    }
    for (int y=pool;y<H;++y) for (int x=0;x<W;++x)
        s.pool_distance[x+(y-pool)*W]=float(std::hypot((x-cx)/2.5,(y-pool)*1.5)/14);
    for (int y=pool-7;y<pool+3;++y) for (int x=cx-26;x<=cx+26;++x)
        s.mist_distance[x-(cx-26)+(y-pool+7)*53]=float(.5+std::hypot((x-cx)/3.0,double(y-pool))*.035);
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory);
    const double seconds=us/1000000.0; const float t=float(seconds);
    std::memcpy(s.g.cells,s.terrain,sizeof s.terrain);
    for (int y=0;y<=pool;++y) {
        const int L=s.left[y], R=s.right[y];
        for (int x=L;x<=R;++x) {
            const float a=float(x-L)/(R-L);
            const float streak=fbm(x*.55f,y*.12f-t*2.6f,3,4);
            const float fast=noise(x*1.1f,y*.3f-t*6,8);
            const float edge=std::fmin(a,1-a);
            const float v=clamp(.35f+streak*.55f+fast*.2f+edge*.4f+float(y)/pool*.15f);
            const Glyph ch=v>.85f?full:fast>.6f?vertical:v>.65f?dark:v>.5f?medium:pipe;
            s.g.put(x,y,ch,s.pal[16+band(v*14,13)]);
        }
        if (y==2) for (int x=L;x<=R;++x) s.g.put(x,y,upper,s.pal[28]);
    }
    for (int y=pool;y<H;++y) for (int x=0;x<W;++x) {
        const int sign=(x>cx)-(x<cx);
        const float w=fbm(x*.1f-sign*t*.6f,y*.6f,3,5);
        const float foam=clamp(1-s.pool_distance[x+(y-pool)*W]+(w-.5f)*.8f);
        if (foam>.35f) s.g.put(x,y,foam>.75f?full:foam>.55f?dark:medium,s.pal[38+band((foam-.35f)*5,2)]);
        else s.g.put(x,y,w>.58f?approx:w>.45f?tilde:dark,s.pal[30+band((w+(H-y)*.02f)*8,7)]);
    }
    for (int y=pool-7;y<pool+3;++y) for (int x=cx-26;x<=cx+26;++x) {
        const float m=fbm(x*.12f-t*.3f,y*.3f+t*.4f,3,6);
        if (m>s.mist_distance[x-(cx-26)+(y-pool+7)*53]) s.g.put(x,y,m>.7f?medium:light,s.pal[38+(m>.65f?2:1)]);
    }
    for (const Spray &p:s.spray) {
        const double a=std::fmod(seconds*p.speed+p.phase,1.0);
        s.g.point(cx+p.ox*14+p.ox*a*22,pool-std::sin(a*PI)*p.height*.8,a<.5?medium:light,s.pal[40]);
    }
    s.g.finish(out); return true;
}
} // namespace waterfall

namespace tornado {
constexpr int W=96, H=36, base=9, ground=28;
struct Debris { double angle, radius, height, speed; int color; };
struct State {
    Grid<W,H> g;
    uint32_t pal[39];
    iscreen_scene_cell_t terrain[W*H];
    bool terrain_mask[W*ground];
    double width[ground-base];
    Debris debris[60];
};
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t sky[]={0x121614,0x1e2622,0x2e3a34,0x465448,0x66745e};
    const uint32_t funnel[]={0x4a4e4a,0x686c66,0x8a8c84,0xaaac9e,0xc8c8b8,0xe8e6d6};
    const uint32_t dust[]={0x3a2e20,0x6a5232,0x9a7a4a};
    const uint32_t field[]={0x1e2a14,0x34481e,0x4e6428,0x6e7e34,0x8a8a40};
    gradient(s.pal,12,sky); gradient(s.pal+12,12,funnel); gradient(s.pal+24,4,dust);
    gradient(s.pal+28,8,field); s.pal[36]=0x2a1e14; s.pal[37]=0x7a5a3a; s.pal[38]=0xc8b48a;
    Random r{19};
    for (Debris &d:s.debris) { d.angle=r.next()*TAU; d.radius=3+r.next()*9; d.height=r.next()*8; d.speed=1.5+r.next()*2.5; d.color=int(std::floor(r.next()*3)); }
    std::memset(s.terrain_mask,0,sizeof s.terrain_mask);
    for (int x=0;x<W;++x) {
        const int h=ground-1-int(std::floor(noise_exact(x*.08,1,2)*2));
        for (int y=h;y<ground;++y) { s.g.put(x,y,lower,s.pal[29]); s.terrain_mask[x+y*W]=true; }
        if (x%17==5) for (int y=h-2;y<h;++y) { s.g.put(x,y,triangle,s.pal[28]); s.terrain_mask[x+y*W]=true; }
    }
    for (int y=ground;y<H;++y) for (int x=0;x<W;++x) {
        const double d=double(y-ground)/(H-ground);
        const bool row=std::sin((x-W/2)*.12/(.3+d)+y*2)>.3;
        const double n=noise_exact(x*.2,y*.6,4);
        s.g.put(x,y,row?dark:medium,s.pal[28+int(std::fmin(7.0,std::floor(d*4+n*3+(row?1:0))))]);
    }
    std::memcpy(s.terrain,s.g.cells,sizeof s.terrain);
    for (int y=base;y<ground;++y) s.width[y-base]=2.5+std::pow(1-double(y-base)/(ground-base),1.25)*14;
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory);
    const double seconds=us/1000000.0; const float t=float(seconds);
    const double X=W/2+std::sin(seconds*.25)*22+std::sin(seconds*.61)*5;
    std::memcpy(s.g.cells,s.terrain,sizeof s.terrain);
    for (int y=0;y<ground;++y) for (int x=0;x<W;++x) {
        if (s.terrain_mask[x+y*W]) continue;
        const float c=fbm(x*.04f+t*.08f,y*.16f,4,1);
        const float swirl=y<base+2?std::exp(-std::abs(float(x-X))/25)*.3f:0;
        const float v=clamp(y<base+2?.1f+c*.55f-swirl*.4f:.35f+float(y-base)/ground*.35f+(c-.5f)*.3f);
        s.g.put(x,y,Glyph(light+band(c*4.2f,3)),s.pal[band(v*12,11)]);
    }
    for (int y=base;y<ground;++y) {
        const double u=double(y-base)/(ground-base), w=s.width[y-base];
        const double cx=X+std::sin(u*3.2-seconds*1.4)*4*u+(u-.5)*6;
        const float ph=float(y*.6-seconds*9), sin_ph=std::sin(ph), cos_ph=std::cos(ph);
        for (int x=int(std::floor(cx-w-1));x<=cx+w+1;++x) {
            const double a=(x-cx)/w;
            if (std::abs(a)>1) continue;
            // sin(2 asin(a) + p), avoiding a per-cell inverse trig call.
            const float aa=float(a), sn=2*aa*std::sqrt(std::fmax(0.0f,1-aa*aa));
            const float cs=1-2*aa*aa;
            const float band_value=.5f+.5f*(sn*cos_ph+cs*sin_ph);
            const float n=noise(x*.3f,y*.5f-t*2,6), edge=1-std::abs(aa);
            const float v=clamp(.2f+band_value*.45f+edge*.25f+(n-.5f)*.3f+aa*.15f);
            const Glyph ch=edge<.15f?(n>.5f?medium:light):band_value>.66f?full:band_value>.3f?dark:medium;
            s.g.put(x,y,ch,s.pal[12+band(v*12,11)]);
        }
    }
    const double bx=X+3;
    for (int y=ground-9;y<ground+4;++y) for (int x=int(std::floor(bx-22));x<=bx+22;++x) {
        const float d=float(std::hypot((x-bx)/2.4,(y-ground+1)*1.3));
        const float n=fbm(x*.2f+t*1.5f,y*.5f,2,8);
        if (d/8+(.5f-n)*.8f<1) s.g.put(x,y,n>.6f?dark:medium,s.pal[24+band(n*4,3)]);
    }
    static const Glyph debris_glyphs[]={square,dash,middot,slash};
    for (const Debris &d:s.debris) {
        const double a=d.angle+seconds*d.speed;
        const double y=ground-1-d.height-std::sin(seconds*.7+d.angle)*1.5;
        const double x=bx+std::cos(a)*d.radius*1.6;
        if (std::sin(a)<-.2 && std::abs(x-bx)<6) continue;
        s.g.point(x,y,debris_glyphs[int(std::floor(a*2))&3],s.pal[36+d.color]);
    }
    s.g.finish(out); return true;
}
} // namespace tornado

namespace ocean {
constexpr int W=100, H=34, hz=11, still=22, wave_samples=100;
struct Spray { double a,b,c; };
struct WaveSample {
    double position, sine, cosine;
    float displacement, sine_fast, cosine_fast;
};
struct State {
    Grid<W,H> g;
    uint32_t pal[37];
    float surf[W], phase[W], shoal[W];
    double amplitude[W], steepness[W], curl_cos[47], curl_sin[47];
    WaveSample wave[wave_samples];
    Spray spray[50];
};
void reset(void *memory) {
    State &s=*static_cast<State *>(memory); s.g.reset();
    const uint32_t sky[]={0x3a7cc4,0x64a2dc,0x9cc8ea,0xd0e6f4}, cloud[]={0xd4e4f0,0xffffff};
    const uint32_t far[]={0x3a6a94,0x2e5a84,0x244a72};
    const uint32_t sea[]={0x03182e,0x082c52,0x0e4a78,0x1a6c98,0x2a92b4,0x4ab8cc,0x86dcdc};
    const uint32_t foam[]={0x9ad0dc,0xd4f0f4,0xffffff}, sand[]={0x7a5a30,0xb49058,0xdcc08a};
    gradient(s.pal,10,sky); gradient(s.pal+10,2,cloud); gradient(s.pal+12,4,far);
    gradient(s.pal+16,14,sea); gradient(s.pal+30,3,foam); gradient(s.pal+33,4,sand);
    Random r{4};
    for (Spray &p:s.spray) { p.a=r.next(); p.b=r.next(); p.c=r.next(); }
    for (int x=0;x<W;++x) {
        const double sh=std::fmax(0.0,std::fmin(1.0,double(x-4)/(W-30)));
        s.shoal[x]=float(sh); s.amplitude[x]=1.6+sh*5.2; s.steepness[x]=.25+sh*.55;
    }
    // Match the source loop's repeated addition. Its 101st value exceeds 1.
    double sample = -1;
    for (auto &wave : s.wave) {
        const double angle = sample * .5 * TAU;
        wave = {sample, std::sin(angle), std::cos(angle), float(sample * 25), 0, 0};
        wave.sine_fast = float(wave.sine);
        wave.cosine_fast = float(wave.cosine);
        sample += .02;
    }
    int k=0;
    for (double th=PI;th>-.6;th-=.08,++k) { s.curl_cos[k]=std::cos(th); s.curl_sin[k]=std::sin(th); }
}
bool render(void *memory,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(memory);
    const double seconds=us/1000000.0; const float t=float(seconds);
    for (int y=0;y<hz;++y) for (int x=0;x<W;++x) {
        const float c=fbm(x*.04f+t*.04f,y*.3f,3,6);
        const float v=clamp(.15f+float(y)/hz*.8f);
        if (c>.6f && y<hz-2) s.g.put(x,y,c>.67f?full:dark,s.pal[10+(c>.65f?1:0)]);
        else s.g.put(x,y,Glyph(light+band(v*3,2)),s.pal[band(v*10,9)]);
    }
    for (int x=0;x<W;++x) {
        const double column=(x-seconds*9)/50;
        const double sn=std::sin(column*TAU), cs=std::cos(column*TAU);
        const double steep=s.steepness[x]*(50/TAU);
        const float shift_sine=float(steep*sn), shift_cosine=float(steep*cs);
        const auto displacement = [&](const WaveSample &wave) {
            return wave.displacement - shift_sine*wave.cosine_fast - shift_cosine*wave.sine_fast;
        };
        // The derivative of displacement is 25*(1-steepness*cos(angle)),
        // strictly positive. Seek the first plausible sample in float, then
        // check a slightly wider interval with the original double thresholds.
        int low=0, high=wave_samples;
        while (low<high) {
            const int mid=(low+high)/2;
            if (displacement(s.wave[mid])<-.601f) low=mid+1;
            else high=mid;
        }
        const WaveSample *best_sample=nullptr;
        double best_cosine=-2;
        for (int i=low;i<wave_samples;++i) {
            const WaveSample &wave=s.wave[i];
            if (displacement(wave)>.601f) break;
            const double sine=sn*wave.cosine+cs*wave.sine;
            if (std::abs(x+wave.position*25-steep*sine-x)>=.6) continue;
            const double cosine=cs*wave.cosine-sn*wave.sine;
            if (cosine>best_cosine) { best_cosine=cosine; best_sample=&wave; }
        }
        const double best=best_sample?s.amplitude[x]*best_cosine:0;
        const double phase=best_sample?column+best_sample->position*.5:0;
        s.surf[x]=float(still-best-2*double(s.shoal[x]));
        s.phase[x]=float(phase-std::floor(phase));
    }
    for (int y=hz;y<H;++y) for (int x=0;x<W;++x) {
        if (y>=s.surf[x]) continue;
        const float n=noise(x*.3f-t,y*2.0f,3);
        s.g.put(x,y,n>.8f?tilde:y==hz?lower:n>.4f?dark:full,s.pal[12+band(float(y-hz)/3,3)]);
    }
    for (int x=0;x<W;++x) {
        const float surface=s.surf[x], ph=s.phase[x], sh=s.shoal[x];
        const bool front=ph>.5f && ph<.98f;
        for (int y=int(std::fmax(float(hz),std::floor(surface)));y<H;++y) {
            const float depth=y-surface, n=fbm(x*.09f-t*.6f,y*.4f,3,2);
            const float v=clamp(.92f-depth*.045f+(n-.5f)*.35f+(front && depth<5?.12f*sh:0));
            s.g.put(x,y,depth<.8f?lower:n>.6f?approx:n>.45f?tilde:dark,s.pal[16+band(v*14,13)]);
        }
        if (sh>.5f && (ph>.78f || ph<.1f)) {
            const int wash=int(std::floor(1+sh*4+.5f));
            for (int k=0;k<wash;++k) {
                const float n=noise(x*.6f+t*3,k*.8f+t*5,9);
                if (n>.2f) s.g.put(x,int(std::floor(surface))+k,n>.55f?full:dark,s.pal[30+(k<2?2:1)]);
            }
        } else if (ph>.05f && ph<.4f && sh>.4f && noise(x*.5f-t,3,3)<(.4f-ph)*2) {
            s.g.put(x,int(std::floor(surface)),tilde,s.pal[31]);
            s.g.put(x,int(std::floor(surface))+1,dash,s.pal[30]);
        }
    }
    for (int x=1;x<W-1;++x) {
        if (!(s.surf[x]<=s.surf[x-1] && s.surf[x]<s.surf[x+1])) continue;
        const double sh=s.shoal[x]; if (sh<.45) continue;
        const double radius=1+sh*2.8, cx=x+radius*2, cy=s.surf[x]+radius;
        int k=0;
        for (double th=PI;th>-.6;th-=.08,++k) {
            const double lx=cx+s.curl_cos[k]*radius*2, ly=cy-s.curl_sin[k]*radius;
            s.g.point(lx,ly,full,s.pal[th<.6?32:28]);
            s.g.point(lx,ly+1,dark,s.pal[th<.6?31:26]);
        }
        for (int yy=int(std::ceil(cy-radius+1.5));yy<cy+radius;++yy)
            for (int xx=int(std::ceil(cx-radius*2+2));xx<cx+radius*2-1;++xx)
                if (std::hypot((xx-cx)/2.0,yy-cy)<radius-1.2) s.g.put(xx,yy,dark,s.pal[18]);
        for (const Spray &p:s.spray) {
            const double a=std::fmod(seconds*(1+p.c)+p.a,1.0);
            if (p.b>sh) continue;
            s.g.point(cx+radius*2+a*6*(.5+p.b),cy-radius-std::sin(a*PI)*3*(.5+p.c),a<.5?medium:light,s.pal[32]);
        }
    }
    for (int x=W-16;x<W;++x) {
        const int top=H-1-int(std::floor((x-(W-16))*.4));
        for (int y=top;y<H;++y) if (y>s.surf[x]+2 || y>=H-1)
            s.g.put(x,y,noise(float(x),float(y),5)>.5f?dark:full,s.pal[33+(H-y<3?H-y:3)]);
    }
    s.g.finish(out); return true;
}
} // namespace ocean
} // namespace

extern "C" {
extern const iscreen_scene_program_t iscreen_scene_ocean_waves={"ocean-waves",sizeof(ocean::State),ocean::reset,ocean::render};
extern const iscreen_scene_program_t iscreen_scene_tornado={"tornado",sizeof(tornado::State),tornado::reset,tornado::render};
extern const iscreen_scene_program_t iscreen_scene_waterfall={"waterfall",sizeof(waterfall::State),waterfall::reset,waterfall::render};
}
