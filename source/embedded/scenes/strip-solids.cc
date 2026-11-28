/* Native ports of Studio library/pieces/{double-helix,mobius-strip,klein-bottle}.js.
 * Original sample counts/order, palettes, glyph coverage and Float32 depth buffer.
 * Static surface positions/normals are calculated at reset in caller-owned PSRAM;
 * rotation, projection, lighting and rasterization remain live on the board.
 * No animation frames, heap allocations or mutable globals. Render time is the
 * ABI microsecond timestamp in seconds, with no accumulated 33 ms timing error.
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

namespace {
constexpr double TAU = 6.28318530717958647692;
constexpr char RAMP[] = ".:-=+*#%@";
constexpr uint32_t BLOCKS[] = {0x2591, 0x2592, 0x2593, 0x2588};
template<typename T> struct Vec {
    T x, y, z;
    Vec operator+(Vec b) const { return {x+b.x,y+b.y,z+b.z}; }
    Vec operator-(Vec b) const { return {x-b.x,y-b.y,z-b.z}; }
    Vec operator*(T k) const { return {x*k,y*k,z*k}; }
    T dot(Vec b) const { return x*b.x+y*b.y+z*b.z; }
    Vec cross(Vec b) const { return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x}; }
    Vec unit() const { const T l = std::sqrt(dot(*this)); return *this*(l ? T(1)/l : T(1)); }
};
using V = Vec<float>;
using D = Vec<double>;
V narrow(D p) { return {float(p.x),float(p.y),float(p.z)}; }
struct Point { V p, n; };
struct View {
    V x, y, z;
    V apply(V p) const { return {x.dot(p),y.dot(p),z.dot(p)}; }
};
// Rx(rock) * Ry(spin), followed by Rz(lean) for the bottle.
View view(double spin, double rock, double lean = 0)
{
    const float a = float(std::cos(spin)), b = float(std::sin(spin));
    const float c = float(std::cos(rock)), d = float(std::sin(rock));
    const float e = float(std::cos(lean)), f = float(std::sin(lean));
    return {{e*a-f*d*b,-f*c,e*b+f*d*a},
            {f*a+e*d*b,e*c,f*b-e*d*a},{-c*b,d,c*a}};
}
float light(V n, bool bottle, bool helix = false)
{
    const V lt = bottle ? V{-0.5498625515f,0.6198450581f,-0.5598600525f}
                        : V{-0.7209739723f,0.5507440066f,-0.4205681505f};
    const float d = n.dot(lt), rz = 2*d*n.z-lt.z;
    float spec = 0;
    if (d > 0 && rz < 0) {
        const float r2 = rz*rz, r4 = r2*r2, r8 = r4*r4, r16 = r8*r8;
        spec = bottle ? r16*r8 : r16*r4;
    }
    const float ambient = bottle ? .2f : helix ? .22f : .26f;
    return std::min(1.0f,ambient+std::max(0.0f,d)*(1-ambient)*(bottle ? .88f : .78f)
                    +spec*(bottle ? .6f : helix ? .48f : .42f));
}
void gradient(uint32_t *out, int count, const uint32_t *stops, int stop_count)
{
    for (int i = 0; i < count; ++i) {
        const double t = double(i)/(count-1)*(stop_count-1);
        const int j = std::min(stop_count-2,int(t));
        out[i] = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift)&255, b = (stops[j+1] >> shift)&255;
            out[i] |= uint32_t(a+(b-a)*(t-j)+.5) << shift;
        }
    }
}
template<int Cols, int Rows> struct Raster {
    iscreen_scene_cell_t cells[Cols*Rows];
    float depth[Cols*Rows];
    uint32_t palette[26];
    float ink[9];
    void clear(bool bottle = false) {
        const float dot = bottle ? iscreen_scene_ink(0xb7) : 0;
        for (int y = 0; y < Rows; ++y) for (int x = 0; x < Cols; ++x) {
            const int i = x+y*Cols;
            cells[i] = {bottle && (x+y*3)%7 == 0 ? palette[24] : ISCREEN_SCENE_EMPTY,
                        bottle && (x+y*3)%7 == 0 ? dot : 0};
            depth[i] = -INFINITY;
        }
    }
    // Compare the incoming depth before narrowing it, as Grid.setZ does.
    template<typename T>
    void put(T x, T y, T z, uint32_t color, float coverage) {
        if (x < 0 || x >= Cols || y < 0 || y >= Rows) return;
        const int i = int(x)+int(y)*Cols;
        if (z <= depth[i]) return;
        depth[i] = float(z);
        cells[i] = {color,coverage};
    }
    void finish(uint8_t *grid) const {
        const iscreen_scene_tone_t tone = {Cols,Rows,false,0,0,0,-1,0,0};
        iscreen_scene_halftone(cells,&tone,grid);
    }
    void ramp_ink() { for (int i = 0; i < 9; ++i) ink[i] = iscreen_scene_ink(RAMP[i]); }
};

struct SurfaceBasis {
    D base, horizontal, vertical;
};

SurfaceBasis mobius_basis(double u)
{
    const double cu = std::cos(u), su = std::sin(u);
    const double twist_cos = std::cos(u / 2), twist_sin = std::sin(u / 2);
    return {{cu, 0, su}, {cu * twist_cos, twist_sin, su * twist_cos}, {0, 0, 0}};
}

SurfaceBasis bottle_basis(double u)
{
    const double cu = std::cos(u), su = std::sin(u);
    const double c2 = cu * cu, c3 = c2 * cu, c4 = c2 * c2, c5 = c4 * cu, c6 = c4 * c2, c7 = c6 * cu;
    const double x_scale = -(2.0 / 15) * cu, y_scale = -(1.0 / 15) * su;
    return {
        {x_scale * su * (-30 + 90 * c4 - 60 * c6), y_scale * -60 * su, 0},
        {x_scale * (3 + 5 * cu * su), y_scale * (3 - 3 * c2 - 48 * c4 + 48 * c6 +
                                                (5 * cu - 5 * c3 - 80 * c5 + 80 * c7) * su), 0},
        {0, 0, (2.0 / 15) * (3 + 5 * cu * su)},
    };
}
template<bool Bottle> struct Surface {
    static constexpr int NU = Bottle ? 230 : 640;
    static constexpr int NV = Bottle ? 70 : 25;
    static constexpr int COLS = Bottle ? 72 : 66;
    static constexpr int ROWS = Bottle ? 36 : 30;
    struct State {
        Raster<COLS,ROWS> raster;
        Point points[NU*NV];
        uint8_t bands[NU];
    };
    static void reset(void *ptr) {
        State &s = *static_cast<State *>(ptr);
        const uint32_t teal[] = {0x04161a,0x0d4a52,0x1fa39a,0x7ff0c8,0xeafff6};
        const uint32_t violet[] = {0x14061f,0x45156b,0x8e3bd1,0xd39bff,0xf8efff};
        const uint32_t outer[] = {0x140620,0x3c1260,0x7a2aa8,0xc46ae0,0xf4c8ff,0xffffff};
        const uint32_t inner[] = {0x04161a,0x0c3e48,0x1a7a84,0x4cc4c4,0xb8f4ee,0xffffff};
        if (Bottle) {
            gradient(s.raster.palette,12,outer,6);
            gradient(s.raster.palette+12,12,inner,6);
            s.raster.palette[24] = 0x0a0612;
            s.raster.palette[25] = 0x120a1e;
            for (int i = 0; i < 4; ++i) s.raster.ink[i] = iscreen_scene_ink(BLOCKS[i]);
        } else {
            gradient(s.raster.palette,10,teal,5);
            gradient(s.raster.palette+10,10,violet,5);
            s.raster.ramp_ink();
        }
        float along[NV], rise[NV];
        for (int j = 0; j < NV; ++j) {
            const double v = Bottle ? double(j) / NV * TAU : -0.48 + 0.96 * j / 24;
            along[j] = Bottle ? float(std::cos(v)) : float(v);
            rise[j] = Bottle ? float(std::sin(v)) : 0;
        }
        V minimum{1e9f, 1e9f, 1e9f}, maximum{-1e9f, -1e9f, -1e9f};
        for (int i = 0; i < NU; ++i) {
            const double u = Bottle ? (i + 0.5) / NU * (TAU / 2) : double(i) / NU * TAU;
            const auto basis = Bottle ? bottle_basis : mobius_basis;
            const SurfaceBasis here = basis(u), before = basis(u - 0.001), after = basis(u + 0.001);
            // Subtract nearby coefficients before narrowing to keep the normal
            // stable at small parameter increments.
            const V base = narrow(here.base), horizontal = narrow(here.horizontal), vertical = narrow(here.vertical);
            const V base_du = narrow(after.base - before.base);
            const V horizontal_du = narrow(after.horizontal - before.horizontal);
            const V vertical_du = narrow(after.vertical - before.vertical);
            const double twist = Bottle ? 0 : std::sin(u * 0.5);
            s.bands[i] = uint8_t(Bottle ? int(std::floor(u / (TAU / 2) * 18)) & 1 : twist * twist > 0.5);
            for (int j = 0; j < NV; ++j) {
                const V position = base + horizontal * along[j] + vertical * rise[j];
                const V du = base_du + horizontal_du * along[j] + vertical_du * rise[j];
                const V dv = Bottle ? horizontal * -rise[j] + vertical * along[j] : horizontal;
                s.points[i * NV + j] = {position, du.cross(dv).unit()};
                if (Bottle) {
                    minimum = {std::min(minimum.x, position.x), std::min(minimum.y, position.y),
                               std::min(minimum.z, position.z)};
                    maximum = {std::max(maximum.x, position.x), std::max(maximum.y, position.y),
                               std::max(maximum.z, position.z)};
                }
            }
        }
        if (Bottle) {
            const V center = (minimum + maximum) * 0.5f;
            const V span = maximum - minimum;
            const float scale = 2 / std::max(span.x, std::max(span.y, span.z));
            for (Point &point : s.points) point.p = (point.p - center) * scale;
        }
    }
    static bool render(void *ptr, uint32_t time_us, uint8_t *grid) {
        State &s = *static_cast<State *>(ptr);
        Raster<COLS,ROWS> &r = s.raster;
        r.clear(Bottle);
        const double t = time_us/1000000.0;
        const View m = Bottle ? view(t*.6,.22+.1*std::sin(t*.4),.08*std::sin(t*.31))
                              : view(t*.5,.62+.18*std::sin(t*.35));
        constexpr float distance = Bottle ? 6.0f : 5.5f, scale = Bottle ? 31.0f : 23.0f;
        const float border_ink = Bottle ? 0 : iscreen_scene_ink('#');
        for (int i = 0; i < NU; ++i) for (int j = 0; j < NV; ++j) {
            const Point &q = s.points[i*NV+j];
            const V p = m.apply(q.p);
            V n = m.apply(q.n);
            const bool back = n.z > 0;
            if (back) n = n*-1.0f;
            const float k = distance/(p.z+distance), l = light(n,Bottle);
            int color;
            float ink;
            if (Bottle) {
                const float band = s.bands[i] ? .9f : 1.0f, shade = l*band;
                color = (back ? 12 : 0)+std::min(11,int((.06f+shade*.94f)*12));
                ink = r.ink[shade < .2f ? 0 : shade < .42f ? 1 : shade < .68f ? 2 : 3];
            } else {
                const bool stripe = j == 0 || j == NV-1;
                const float shade = .1f+l*.9f;
                color = s.bands[i]*10+(stripe ? 9 : std::min(9,int(shade*10)));
                ink = stripe ? border_ink : r.ink[std::min(8,int(shade*9))];
            }
            r.put(COLS*.5f+p.x*k*scale,ROWS*.5f-p.y*k*scale*.5f,k,r.palette[color],ink);
        }
        r.finish(grid);
        return true;
    }
};

struct Helix {
    static constexpr int NS = 520, NR = 14;
    struct Angle { double c, s; };
    struct State {
        Raster<52,36> raster;
        Angle sections[2][NS+1];
        Angle ring[NR];
    };
    static void reset(void *ptr) {
        State &s = *static_cast<State *>(ptr);
        const uint32_t blue[] = {0x071a33,0x174f8f,0x3d9bff,0xbfe2ff};
        const uint32_t orange[] = {0x331407,0x8f3f17,0xff8a3d,0xffe0bf};
        const uint32_t pairs[] = {0x7ee787,0xff7b72,0xffd166,0xd2a8ff};
        gradient(s.raster.palette,10,blue,4);
        gradient(s.raster.palette+10,10,orange,4);
        std::copy(pairs,pairs+4,s.raster.palette+20);
        s.raster.ramp_ink();
        for (int strand = 0; strand < 2; ++strand) for (int i = 0; i <= NS; ++i) {
            const double a = (-2.05+4.1*i/NS)*1.75+strand*(TAU/2)*.82;
            s.sections[strand][i] = {std::cos(a),std::sin(a)};
        }
        for (int j = 0; j < NR; ++j) {
            const double b = double(j)/NR*TAU;
            s.ring[j] = {std::cos(b),std::sin(b)};
        }
    }
    template<typename T> static Vec<T> lean(Vec<T> p) {
        const T c = T(0.99280863585386625), s = T(0.11971220728891936);
        return {p.x*c-p.y*s,p.x*s+p.y*c,p.z};
    }
    template<typename T> static Vec<T> project(Vec<T> p) {
        const T k = 6/(p.z+6);
        return {26+p.x*k*16,18-p.y*k*8,k};
    }
    static bool render(void *ptr, uint32_t time_us, uint8_t *grid) {
        State &s = *static_cast<State *>(ptr);
        Raster<52,36> &r = s.raster;
        r.clear();
        const double spin = time_us/1000000.0*.9, cs = std::cos(spin), sn = std::sin(spin);
        const float spin_cos = float(cs), spin_sin = float(sn);
        const float inv = 1.0f / std::sqrt(1.0f + (.85f * 1.75f) * (.85f * 1.75f));
        for (int strand = 0; strand < 2; ++strand) for (int i = 0; i <= NS; ++i) {
            const Angle a = s.sections[strand][i];
            const float ca = float(a.c) * spin_cos - float(a.s) * spin_sin;
            const float sa = float(a.s) * spin_cos + float(a.c) * spin_sin;
            const float y = -2.05f + (4.1f / NS) * i;
            const V center{ca * .85f, y, sa * .85f};
            const V radial{ca, 0, sa}, bin{sa * inv, .85f * 1.75f * inv, -ca * inv};
            for (int j = 0; j < NR; ++j) {
                const V normal = radial * float(s.ring[j].c) + bin * float(s.ring[j].s);
                const V n = lean(normal);
                if (n.z > .3f) continue;
                const V p = project(lean(center + normal * .17f));
                const float shade = .1f + light(n, false, true) * .9f;
                const int color = strand*10+std::min(9,int(shade*10));
                r.put(p.x,p.y,p.z,r.palette[color],r.ink[std::min(8,int(shade*9))]);
            }
        }
        const float ink = iscreen_scene_ink('=');
        for (int i = 0; i < 18; ++i) {
            const double y = -2.05+.11+i*.225, a = y*1.75+spin, b = a+(TAU/2)*.82;
            const D p = project(lean(D{std::cos(a)*.85,y,std::sin(a)*.85}));
            const D q = project(lean(D{std::cos(b)*.85,y,std::sin(b)*.85}));
            const int steps = std::max(2,int(std::ceil(std::abs(q.x-p.x)*1.5)));
            const int kind = (i*7+3)%4;
            for (int j = 1; j < steps; ++j) {
                const double f = double(j)/steps;
                r.put(p.x+(q.x-p.x)*f,p.y+(q.y-p.y)*f,p.z+(q.z-p.z)*f-.004,
                      r.palette[20+(f < .5 ? kind : kind^1)],ink);
            }
        }
        r.finish(grid);
        return true;
    }
};
} // namespace

extern "C" const iscreen_scene_program_t iscreen_scene_double_helix = {
    "double-helix",sizeof(Helix::State),Helix::reset,Helix::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_mobius_strip = {
    "mobius-strip",sizeof(Surface<false>::State),Surface<false>::reset,Surface<false>::render
};
extern "C" const iscreen_scene_program_t iscreen_scene_klein_bottle = {
    "klein-bottle",sizeof(Surface<true>::State),Surface<true>::reset,Surface<true>::render
};
