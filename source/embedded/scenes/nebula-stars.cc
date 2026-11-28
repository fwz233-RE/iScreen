/*
 * Native ports of ASCII Magic library/pieces/{nebula-drift,spiral-galaxy,solar-flare}.js.
 * Original source grids, palettes, seeds, time in seconds and compositing order.
 * Reuses kit.js noise equivalents from pilot-scene-native.h and the native ABI.
 * Static geometry is cached in bounded caller-owned PSRAM; no frame allocation.
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 *
 * MIT License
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
#include "pilot-scene-native.h"
#include <cmath>

namespace nebula_stars {
constexpr float PI = 3.14159265358979323846f;
constexpr double TAU = 6.28318530717958647692;
constexpr uint32_t SH[] = {0x2591, 0x2592, 0x2593, 0x2588};
inline float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline float sq(float v) { return v * v; }
inline int idx(float v, int last) { return int(v < last ? v : last); }
inline float fbm(float x, float y, int oct, int seed) {
    if (oct == 3) return pilot::fbm3_fast(x, y, seed);
    float sum = 0, amp = .5f, norm = 0;
    for (int i = 0; i < oct; ++i) {
        sum += amp * pilot::noise_fast(x, y, seed + i * 17);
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
struct Star { int x, y; float phase, b; };
void stars(Star *out, int count, int w, int h, Random &r) {
    for (int i = 0; i < count; ++i) {
        out[i].x = int(r.next() * w); out[i].y = int(r.next() * h);
        out[i].phase = float(r.next() * TAU); out[i].b = float(r.next());
    }
}
// JS gradient interpolation and rounding are performed only at reset.
template<size_t N> void gradient(uint32_t *out, int count, const uint32_t (&stops)[N]) {
    for (int i = 0; i < count; ++i) {
        const double t = double(i) / (count - 1) * (N - 1);
        const int j = int(std::fmin(double(N - 2), std::floor(t)));
        uint32_t rgb = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift) & 255, b = (stops[j + 1] >> shift) & 255;
            rgb |= uint32_t(std::floor(a + (b - a) * (t - j) + .5)) << shift;
        }
        out[i] = rgb;
    }
}
template<int W, int H> struct Grid {
    iscreen_scene_cell_t cells[W * H];
    void put(int x, int y, uint32_t glyph, uint32_t rgb) {
        if (x >= 0 && y >= 0 && x < W && y < H)
            cells[x + y * W] = {rgb, iscreen_scene_ink(glyph)};
    }
    void finish(uint8_t *out) {
        static const iscreen_scene_tone_t tone = {W, H, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, out);
    }
};

namespace nebula {
constexpr int W = 100, H = 38;
struct Geometry { float dx, dy, inv; };
struct State {
    Grid<W,H> g;
    Geometry geo[W * H];
    Star stars[150], big[6];
    uint32_t pal[32];
};
void reset(void *ptr) {
    State &s = *static_cast<State *>(ptr);
    const uint32_t teal[] = {0x03060e,0x06223a,0x0a4a5a,0x1a8a8a,0x5ad0c0,0xc8fff0};
    const uint32_t mag[] = {0x06030e,0x2a0a3a,0x6a1a6a,0xb8307a,0xf07a9a,0xffd8e0};
    const uint32_t gold[] = {0x0a0604,0x3a1a0a,0x8a3a14,0xd8702a,0xffb860,0xfff0c8};
    gradient(s.pal,10,teal); gradient(s.pal+10,10,mag); gradient(s.pal+20,10,gold);
    s.pal[30] = 0xa8b8ff; s.pal[31] = 0xffffff;
    Random r{97}; nebula_stars::stars(s.stars,150,W,H,r);
    for (Star &v : s.big) {
        v.x = 4 + int(r.next() * (W - 8)); v.y = 3 + int(r.next() * (H - 6));
        v.phase = float(r.next() * TAU); v.b = 0;
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float dx=float(x-W/2)/W, dy=float((y-H/2)*2)/W;
        s.geo[x+y*W] = {dx*5,dy*5,1/(.3f+std::sqrt(dx*dx+dy*dy))};
    }
}
bool render(void *ptr, uint32_t us, uint8_t *out) {
    State &s = *static_cast<State *>(ptr); const float t = us / 1000000.0f;
    const float swirl=.5f*std::sin(t*.09f), drift=t*.03f;
    for (int i=0;i<W*H;++i) {
        const Geometry &p=s.geo[i];
        const float a=t*.02f+swirl*p.inv, ca=std::cos(a), sa=std::sin(a);
        const float px=p.dx*ca-p.dy*sa+drift, py=p.dx*sa+p.dy*ca;
        const float qx=fbm(px,py,3,1), qy=fbm(px+5.2f,py+1.3f,3,2);
        const float d=fbm(px+3*qx,py+3*qy,4,3);
        const float h=fbm(px*.6f+qx*1.5f+9,py*.6f+4,2,4);
        const float v=clamp(clamp((d-.3f)*2.1f)*(.8f+qy*.5f));
        s.g.cells[i]={s.pal[(h<.42f?0:h<.56f?10:20)+idx(.6f+v*9.5f,9)],
                      iscreen_scene_ink(SH[idx(v*4.4f,3)])};
    }
    const float full=iscreen_scene_ink(0x2588), dense=iscreen_scene_ink(0x2593);
    for (const Star &v:s.stars) {
        const float ink=s.g.cells[v.x+v.y*W].ink;
        if (ink==full || ink==dense) continue;
        const float tw=.5f+.5f*std::sin(t*(.8f+v.b*2)+v.phase);
        if (tw>.3f) s.g.put(v.x,v.y,v.b>.8f&&tw>.7f?'*':tw>.6f?0xb7:'.',s.pal[v.b>.5f?31:30]);
    }
    for (const Star &v:s.big) {
        const float p=.6f+.4f*std::sin(t*1.1f+v.phase);
        s.g.put(v.x,v.y,0x25cf,s.pal[31]);
        if (p>.45f) {
            s.g.put(v.x-1,v.y,0x2500,s.pal[30]); s.g.put(v.x+1,v.y,0x2500,s.pal[30]);
            s.g.put(v.x,v.y-1,0x2502,s.pal[30]); s.g.put(v.x,v.y+1,0x2502,s.pal[30]);
        }
        if (p>.8f) { s.g.put(v.x-2,v.y,0xb7,s.pal[30]); s.g.put(v.x+2,v.y,0xb7,s.pal[30]); }
    }
    s.g.finish(out); return true;
}
}

namespace galaxy {
constexpr int W=104,H=40;
constexpr float S=.52f, CR=.9492354181f, SR=.3145665606f;
struct Geometry { float u,w,phase,bulge,disk,laneScale,haze,rad; };
struct DiskStar { float u,w,phase; };
struct State {
    Grid<W,H> g;
    Geometry geo[W*H];
    Star stars[120]; DiskStar disk[160]; uint32_t pal[33];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr);
    const uint32_t bg[]={0x020309,0x060a1c,0x0e1230,0x181a40};
    const uint32_t core[]={0x3a2410,0x8a5a24,0xd8a050,0xf6d898,0xfff4dc,0xffffff};
    const uint32_t arm[]={0x0a1030,0x1c2c6a,0x3456a8,0x6488d8,0xa8c0f4,0xe8f0ff};
    gradient(s.pal,6,bg); gradient(s.pal+6,10,core); gradient(s.pal+16,12,arm);
    s.pal[28]=0x8a2a6a; s.pal[29]=0xd4509a; s.pal[30]=0xff9ccc;
    s.pal[31]=0x8fa0e0; s.pal[32]=0xffffff;
    Random r{17}; nebula_stars::stars(s.stars,120,W,H,r);
    for (DiskStar &v:s.disk) {
        const double rad=4+r.next()*40, arm0=r.next()<.5?0:TAU/2;
        const double a=arm0+std::log(rad)/.36+(r.next()-.5)*.7;
        v.u=float(std::cos(a)*rad); v.w=float(std::sin(a)*rad); v.phase=float(r.next()*TAU);
    }
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const double dx=x+.5-W/2, dy=(y+.5-H/2)*2;
        const double u=dx*std::cos(.32)+dy*std::sin(.32), w=(-dx*std::sin(.32)+dy*std::cos(.32))/.52;
        const double rad=std::hypot(u,w)+.001;
        s.geo[x+y*W]={float(u),float(w),float(2*(std::atan2(w,u)-std::log(rad)/.36)),
            float(std::exp(-rad/6)*1.4),float(std::exp(-rad/24)),
            .55f*clamp(float(rad/8)),fbm(x*.05f,y*.12f,3,2),float(rad)};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    const float spin=t*.12f, cs=std::cos(spin), ss=std::sin(spin);
    for (int i=0;i<W*H;++i) {
        const Geometry &p=s.geo[i];
        const float gu=p.u*cs+p.w*ss, gw=-p.u*ss+p.w*cs;
        // Polar rotation avoids per-frame hypot/atan2/log; cos is periodic across its branch cut.
        const float phase=p.phase-2*spin;
        const float arm=std::pow(.5f+.5f*std::cos(phase),2.2f);
        const float lane0=.5f+.5f*std::cos(phase+.9f), lane2=lane0*lane0;
        const float lane=lane2*lane2*lane2;
        const float clump=fbm(gu*.18f+40,gw*.18f,3,5);
        const float disk=p.disk*(.22f+1.25f*arm*(.45f+clump))*(1-p.laneScale*lane);
        const float I=clamp(p.bulge+disk);
        uint32_t ch,col;
        if (I<.07f) {
            const float v=clamp(p.haze*.8f-.1f+I*2);
            ch=v>.5f?SH[1]:SH[0]; col=s.pal[idx(v*6,5)];
        } else {
            ch=SH[idx(I*5,3)];
            const float warm=clamp(p.bulge/(p.bulge+disk+.001f)*1.4f-.2f);
            if (warm>.5f) col=s.pal[6+idx(I*10,9)];
            else if (arm>.6f&&clump>.62f&&p.rad>9) col=s.pal[28+idx((clump-.62f)*14,2)];
            else col=s.pal[16+idx(1+I*14+warm*3,11)];
        }
        s.g.cells[i]={col,iscreen_scene_ink(ch)};
    }
    for (const Star &v:s.stars) {
        if (s.g.cells[v.x+v.y*W].ink!=iscreen_scene_ink(SH[0])) continue;
        const float tw=.5f+.5f*std::sin(t*(1+v.b*2)+v.phase);
        s.g.put(v.x,v.y,v.b>.85f&&tw>.5f?'+':tw>.4f?0xb7:'.',s.pal[v.b>.5f?32:31]);
    }
    for (const DiskStar &v:s.disk) {
        const float tw=std::sin(t*2+v.phase);
        if (tw<=-.3f) continue;
        const float u=v.u*cs-v.w*ss, w=(v.u*ss+v.w*cs)*S;
        s.g.put(int(std::floor(W/2+u*CR-w*SR)),int(std::floor(H/2+(u*SR+w*CR)*.5f)),
                tw>.6f?'*':0xb7,s.pal[32]);
    }
    s.g.finish(out); return true;
}
}

namespace solar {
constexpr int W=100,H=36;
struct Geometry { float r,a,base,near,along,spot; };
struct Loop { float sn,cs,height,flow; };
struct State {
    Grid<W,H> g;
    Geometry geo[W*H]; Loop loop[401]; float field[W*H]; uint32_t pal[28];
};
void reset(void *ptr) {
    State &s=*static_cast<State *>(ptr);
    const uint32_t space[]={0x030104,0x0c0408,0x1e060a,0x3a0c0c,0x5a1a0e};
    const uint32_t sun[]={0x3a0602,0x7a1604,0xb83008,0xe8580c,0xff8a1c,0xffb840,0xffe080,0xfff6d0,0xffffff};
    gradient(s.pal,8,space); gradient(s.pal+8,20,sun);
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const float dx=x+.5f-50,dy=(y+.5f)*2-186,r=std::sqrt(dx*dx+dy*dy),a=std::atan2(dx,-dy);
        const float spot=std::exp(-(sq((x-70)/4.0f)+sq((y-31)/1.6f)))*.7f+
                         std::exp(-(sq((x-76)/2.4f)+sq((y-32)/1.2f)))*.5f;
        const float base=r<136?.36f+.2f*std::pow(std::sqrt(1-sq(r/136)),.6f)-spot*.5f:
                                          std::exp(-(r-136)/40)*.13f;
        s.geo[x+y*W]={r,a,base,std::exp(-sq((a-.12f)/.05f)-sq((136-r)/6)),
                      std::sin(a-.12f)*r,std::exp(-(r-136)/9)*.5f};
    }
    for (int i=0;i<=400;++i) {
        const double f=double(i)/400, a=-.3+.2*f;
        s.loop[i]={float(std::sin(a)),float(std::cos(a)),float(std::sin(f*TAU/2)*15),
                   float((f<.5?f:1-f)*40)};
    }
}
bool render(void *ptr,uint32_t us,uint8_t *out) {
    State &s=*static_cast<State *>(ptr); const float t=us/1000000.0f;
    const float ph=std::fmod(t,9.0f)/9, q=clamp((ph-.08f)/.75f),rise=q*q*(3-2*q);
    const float glow=std::exp(-sq((ph-.12f)/.06f))+.25f*std::exp(-sq((ph-.3f)/.2f));
    const float ex=std::sin(.12f)*(136+rise*70),ey=-std::cos(.12f)*(136+rise*70);
    const float shell=8+rise*26, invWidth=1/(3+rise*4), invCore=1/(5+rise*10);
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        const int i=x+y*W; const Geometry &p=s.geo[i];
        float v;
        if (p.r<136) {
            const float gran=fbm(x*.32f+t*.15f,y*.64f-t*.06f,2,4)*.55f+
                             fbm(x*.07f-t*.04f,y*.14f,2,9)*.45f;
            v=p.base+(gran-.5f)*.45f+p.near*glow*.35f;
        } else {
            const float h=p.r-136;
            const float str=.6f+.4f*pilot::noise_fast(p.a*9,h*.03f-t*.15f,3);
            v=p.spot*str+p.base;
            const float sp=pilot::noise_fast(p.a*70,t*.8f,7);
            if (h<4*sp) v=std::fmax(v,.5f*(1-h/(4*sp+.01f)));
            if (ph>.08f) {
                const float dx=x+.5f-50,dy=(y+.5f)*2-186;
                const float rd=std::sqrt(sq(dx-ex)+sq(dy-ey));
                const float ring=std::exp(-sq((rd-shell)*invWidth))*(1-rise)*1.1f;
                const float core=std::exp(-sq(rd*invCore))*(1-rise*.9f);
                const float tex=.5f+fbm(dx*.08f-t*.3f,dy*.08f,3,11);
                const float col=std::exp(-sq(p.along/3))*clamp(1-h/(rise*70+1))*.7f*(1-rise);
                v=std::fmax(v,std::fmax((ring+core)*tex,col));
            }
        }
        s.field[i]=clamp(v);
    }
    const float wob=1+.06f*std::sin(t*.7f);
    for (const Loop &p:s.loop) {
        const float rad=136+p.height*wob, px=50+p.sn*rad, py=(186-p.cs*rad)*.5f;
        const float flow=.5f+.5f*std::sin(p.flow+t*6), power=.42f+.5f*flow*flow;
        // Integer horizontal offsets do not change the subcell distance. Preserve all 15 writes.
        for (int j=-1;j<=1;++j) {
            const int yy=int(std::floor(py+j*.5f+.5f));
            if (yy<0||yy>=H) continue;
            const int xx=int(std::floor(px+.5f));
            const float dd=std::sqrt(sq(px-xx)+sq((py-yy)*2))/3;
            const float v=power*std::fmax(0.0f,1-dd);
            for (int k=-2;k<=2;++k) {
                if (xx+k<0||xx+k>=W) continue;
                float &value=s.field[xx+k+yy*W]; value=std::fmax(value,v);
            }
        }
    }
    for (int i=0;i<W*H;++i) {
        const float v=s.field[i]; const bool inside=s.geo[i].r<136;
        uint32_t ch,col;
        if (!inside&&v<.12f) {
            ch=v>.05f?SH[1]:SH[0]; col=s.pal[idx(v*40+(i/W>H*.6f?2:1),7)];
        } else {
            ch=inside?(v>.4f?SH[3]:SH[2]):SH[idx(v*4.4f,3)]; col=s.pal[8+idx(v*20,19)];
        }
        s.g.cells[i]={col,iscreen_scene_ink(ch)};
    }
    s.g.finish(out); return true;
}
}
static_assert(sizeof(nebula::State)<=80*1024,"nebula bounded state");
static_assert(sizeof(galaxy::State)<=168*1024,"galaxy bounded state");
static_assert(sizeof(solar::State)<=136*1024,"solar bounded state");
}
extern "C" const iscreen_scene_program_t iscreen_scene_nebula_drift = {
    "nebula-drift",sizeof(nebula_stars::nebula::State),nebula_stars::nebula::reset,nebula_stars::nebula::render};
extern "C" const iscreen_scene_program_t iscreen_scene_spiral_galaxy = {
    "spiral-galaxy",sizeof(nebula_stars::galaxy::State),nebula_stars::galaxy::reset,nebula_stars::galaxy::render};
extern "C" const iscreen_scene_program_t iscreen_scene_solar_flare = {
    "solar-flare",sizeof(nebula_stars::solar::State),nebula_stars::solar::reset,nebula_stars::solar::render};
