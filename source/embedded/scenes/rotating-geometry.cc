/* Native ports of ASCII Magic wireframe-globe.js and gyroscope-rings.js.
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
constexpr double tau = 6.2831853071795864769;
struct Vec { float x, y, z; };
struct Angle { float c, s; };
struct Matrix { float v[9]; };
Angle angle(double a) { return {float(std::cos(a)), float(std::sin(a))}; }
Matrix matrix(double ax, double ay, double az)
{
    const Angle x = angle(ax), y = angle(ay), z = angle(az);
    const float a = x.c, b = x.s, c = y.c, d = y.s, e = z.c, f = z.s;
    return {{e*c, e*d*b-f*a, e*d*a+f*b, f*c, f*d*b+e*a, f*d*a-e*b, -d, c*b, c*a}};
}
Matrix mul(const Matrix &m, const Matrix &n)
{
    Matrix r;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
        r.v[i*3+j] = m.v[i*3]*n.v[j]+m.v[i*3+1]*n.v[3+j]+m.v[i*3+2]*n.v[6+j];
    return r;
}
Vec app(const Matrix &m, Vec p)
{
    return {m.v[0]*p.x+m.v[1]*p.y+m.v[2]*p.z,
            m.v[3]*p.x+m.v[4]*p.y+m.v[5]*p.z,
            m.v[6]*p.x+m.v[7]*p.y+m.v[8]*p.z};
}
// Integer exponentiation avoids a software pow call for each surface sample.
float power26(float x)
{
    const float x2 = x*x, x4 = x2*x2, x8 = x4*x4, x16 = x8*x8;
    return x16*x8*x2;
}
void gradient(uint32_t *out, const uint32_t *stops, int count, int n)
{
    for (int i = 0; i < n; ++i) {
        const double t = double(i)/(n-1)*(count-1);
        const int j = std::min(count-2, int(t));
        const double f = t-j;
        uint32_t rgb = 0;
        for (int shift = 0; shift <= 16; shift += 8) {
            const int a = (stops[j] >> shift)&255, b = (stops[j+1] >> shift)&255;
            rgb |= uint32_t(std::floor(a+(b-a)*f+0.5)) << shift;
        }
        out[i] = rgb;
    }
}
template<int C, int R> struct Canvas {
    iscreen_scene_cell_t cells[C*R];
    float depth[C*R];
    void clear() {
        std::fill_n(cells, C*R, iscreen_scene_cell_t{ISCREEN_SCENE_EMPTY, 0});
        std::fill_n(depth, C*R, -INFINITY);
    }
    void put(float x, float y, float z, uint32_t co, float ink) {
        if (x < 0 || y < 0 || x >= C || y >= R) return;
        const int i = int(y)*C+int(x);
        if (z <= depth[i]) return;
        depth[i] = z; cells[i] = {ink > 0 ? co : ISCREEN_SCENE_EMPTY, ink};
    }
    void finish(uint8_t *grid) {
        static const iscreen_scene_tone_t tone = {C, R, false, 0, 0, 0, -1, 0, 0};
        iscreen_scene_halftone(cells, &tone, grid);
    }
};
struct Globe {
    Canvas<60,30> canvas;
    Angle latitude[5], longitude[6], parallels[5][280], meridian[260];
    uint32_t colors[12];
    float horizontal, vertical, descending, rising, dot, shade;
};
void globe_reset(void *memory)
{
    Globe &s = *static_cast<Globe *>(memory);
    const uint32_t stops[] = {0x1f6f5a,0x3fbf8f,0x9ff5cf,0xeafff5};
    gradient(s.colors, stops, 4, 8);
    s.colors[8]=0x173a4a; s.colors[9]=0x0e2230; s.colors[10]=0x0a1820; s.colors[11]=0xffd166;
    for (int i=0;i<5;++i) {
        s.latitude[i]=angle((i*30-60)*tau/360);
        const int n=int(std::ceil(260*std::cos((i*30-60)*tau/360)))+20;
        for (int j=0;j<n;++j) s.parallels[i][j]=angle(j*tau/n);
    }
    for (int i=0;i<6;++i) s.longitude[i]=angle(i*tau/12);
    for (int i=0;i<260;++i) s.meridian[i]=angle(i*tau/260);
    s.horizontal=iscreen_scene_ink(0x2500); s.vertical=iscreen_scene_ink(0x2502);
    s.descending=iscreen_scene_ink(0x2572); s.rising=iscreen_scene_ink(0x2571);
    s.dot=iscreen_scene_ink(0xb7); s.shade=iscreen_scene_ink(0x2591);
}
void wire(Globe &s, Vec p, Vec tangent, bool equator, Angle spin)
{
    const Angle tilt = {0.9171208228f,0.398609328f};
    const float x0=p.x*spin.c+p.z*spin.s, z=-p.x*spin.s+p.z*spin.c;
    const float x=x0*tilt.c-p.y*tilt.s, y=x0*tilt.s+p.y*tilt.c;
    const float tx0=tangent.x*spin.c+tangent.z*spin.s;
    const float tx=tx0*tilt.c-tangent.y*tilt.s, ty=tx0*tilt.s+tangent.y*tilt.c;
    if (z < 0) {
        // Equivalent to atan2(dy*2, dx), without per-sample trigonometry.
        const float dx=tx*26.8f, dy=-ty*26.8f, length=std::sqrt(dx*dx+dy*dy);
        const float ink=std::abs(dy)<0.38f*length ? s.horizontal :
            std::abs(dx)<0.38f*length ? s.vertical : (dx>0)==(dy>0) ? s.descending : s.rising;
        const int color=equator ? 11 : std::min(7,int((-z*0.75f+0.25f)*8));
        s.canvas.put(30+x*26.8f,15-y*13.4f,2-z,s.colors[color],ink);
    } else s.canvas.put(30+x*26.8f,15-y*13.4f,1-z,s.colors[8],s.dot);
}
bool globe_render(void *memory, uint32_t us, uint8_t *grid)
{
    Globe &s=*static_cast<Globe *>(memory); s.canvas.clear();
    const float norm=std::sqrt(0.72f*0.72f+0.55f*0.55f+0.42f*0.42f);
    for (int y=0;y<30;++y) for (int x=0;x<60;++x) {
        const float nx=(x+0.5f-30)/26.8f, ny=-(y+0.5f-15)/13.4f, r2=nx*nx+ny*ny;
        if (r2<1) {
            const float l=std::max(0.0f,(-nx*0.72f+ny*0.55f+std::sqrt(1-r2)*0.42f)/norm)*0.78f;
            s.canvas.put(x,y,-1,s.colors[l>0.6f?9:10],l>0.45f?s.shade:0);
        }
    }
    const Angle spin=angle(us/1000000.0*0.6);
    for (int la=0;la<5;++la) {
        const Angle phi=s.latitude[la];
        // The JS count is computed in double (not from the rounded table).
        const int n=int(std::ceil(260*std::cos((la*30-60)*tau/360)))+20;
        for (int i=0;i<n;++i) {
            const Angle a=s.parallels[la][i];
            wire(s,{phi.c*a.c,phi.s,phi.c*a.s},{-a.s,0,a.c},la==2,spin);
        }
    }
    for (const Angle &th:s.longitude) for (const Angle &b:s.meridian)
        wire(s,{b.c*th.c,b.s,b.c*th.s},{-b.s*th.c,b.c,-b.s*th.s},false,spin);
    s.canvas.finish(grid); return true;
}
struct Gyro {
    Canvas<70,36> canvas;
    Angle outer[360], middle[300], inner[240], tube[14], rotor[64], rim[80];
    uint32_t colors[37];
    float blocks[4], top;
};
void gyro_reset(void *memory)
{
    Gyro &s=*static_cast<Gyro *>(memory);
    const uint32_t gold[]={0x1c1204,0x5a3c0c,0xb07a1c,0xf0c050,0xfff2c0,0xffffff};
    const uint32_t steel[]={0x0c1016,0x2a3440,0x5c6c80,0xa8b8cc,0xeef4fa,0xffffff};
    const uint32_t copper[]={0x1a0a06,0x5a2412,0xb0552c,0xf09a6a,0xffe0cc,0xffffff};
    gradient(s.colors,gold,6,12); gradient(s.colors+12,steel,6,12); gradient(s.colors+24,copper,6,12);
    s.colors[36]=0x0a0c12;
    for (int i=0;i<360;++i) s.outer[i]=angle(i*tau/360);
    for (int i=0;i<300;++i) s.middle[i]=angle(i*tau/300);
    for (int i=0;i<240;++i) s.inner[i]=angle(i*tau/240);
    for (int i=0;i<14;++i) s.tube[i]=angle(i*tau/14);
    for (int i=0;i<64;++i) s.rotor[i]=angle(i*tau/64);
    for (int i=0;i<80;++i) s.rim[i]=angle(i*tau/80);
    for (int i=0;i<3;++i) s.blocks[i]=iscreen_scene_ink(0x2591+i);
    s.blocks[3]=iscreen_scene_ink(0x2588);
    s.top=iscreen_scene_ink(0x2580);
}
void sample(Gyro &s, const Matrix &m, Vec p, Vec n, int family, bool stripe)
{
    p=app(m,p); n=app(m,n);
    if (n.z>0) { n.x=-n.x; n.y=-n.y; n.z=-n.z; }
    const float norm=std::sqrt(0.55f*0.55f+0.62f*0.62f+0.56f*0.56f);
    const float d=(-n.x*0.55f+n.y*0.62f-n.z*0.56f)/norm;
    const float rz=2*d*n.z+0.56f/norm;
    const float spec=d>0 && rz<0 ? power26(-rz):0;
    float l=std::min(1.0f,0.16f+std::max(0.0f,d)*0.84f*0.88f+spec*0.7f);
    if (stripe) l*=0.62f;
    const float k=6/(p.z+6);
    const int shade=l<0.2f?0:l<0.42f?1:l<0.68f?2:3;
    s.canvas.put(35+p.x*k*16,18-p.y*k*8,k,
        s.colors[family*12+std::min(11,int((0.05f+l*0.95f)*12))],s.blocks[shade]);
}
template<int N> void ring(Gyro &s, const Matrix &m, const Angle (&angles)[N], float radius, int family)
{
    for (const Angle &u:angles) for (const Angle &v:s.tube) {
        const Vec n={u.c*v.c,u.s*v.c,v.s};
        sample(s,m,{u.c*radius+n.x*0.09f,u.s*radius+n.y*0.09f,n.z*0.09f*1.6f},n,family,false);
    }
}
bool gyro_render(void *memory, uint32_t us, uint8_t *grid)
{
    Gyro &s=*static_cast<Gyro *>(memory); s.canvas.clear();
    for (int y=0;y<36;++y) for (int x=0;x<70;++x) {
        const float dx=(x-35)/36.0f,dy=(y-18)/18.0f;
        if (dx*dx+dy*dy>0.81f && ((x+y)&1)) s.canvas.cells[y*70+x]={s.colors[36],s.blocks[0]};
    }
    const double t=us/1000000.0;
    const Matrix outer=mul(matrix(0.35,0,0),matrix(0,t*0.5,0));
    const Matrix middle=mul(outer,matrix(t*0.83,tau/4,0));
    const Matrix inner=mul(middle,matrix(0,t*1.21*0.6+0.6,0));
    const Matrix rotor=mul(inner,matrix(0,tau/4,t*9));
    ring(s,outer,s.outer,1.55f,0); ring(s,middle,s.middle,1.22f,1); ring(s,inner,s.inner,0.9f,2);
    for (int i=0;i<64;++i) for (int j=0;j<14;++j) {
        const float rr=0.1f+j/13.0f*0.55f;
        for (int side=-1;side<=1;side+=2)
            sample(s,rotor,{s.rotor[i].c*rr,s.rotor[i].s*rr,side*0.06f},{0,0,float(side)},0,((i/8)&1)!=0);
    }
    for (const Angle &a:s.rim) for (int j=0;j<4;++j)
        sample(s,rotor,{a.c*0.65f,a.s*0.65f,-0.06f+j*0.04f},{a.c,a.s,0},1,false);
    for (int j=0;j<40;++j) sample(s,rotor,{0,0,-0.95f+j*0.0475f},{0.7f,0.7f,0},1,false);
    const int yb=int(std::floor(18+1.62*8*std::cos(0.35)+0.5));
    for (int y=yb;y<34;++y) {
        s.canvas.put(35,y,-1,s.colors[16],s.blocks[3]); s.canvas.put(34,y,-1,s.colors[15],s.blocks[2]);
    }
    for (int x=-9;x<=9;++x) {
        s.canvas.put(35+x,34,-1,s.colors[std::abs(x)<6?17:15],s.top);
        s.canvas.put(35+x,35,-1,s.colors[14],s.top);
    }
    s.canvas.finish(grid); return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_wireframe_globe = {
    "wireframe-globe", sizeof(Globe), globe_reset, globe_render
};
extern "C" const iscreen_scene_program_t iscreen_scene_gyroscope_rings = {
    "gyroscope-rings", sizeof(Gyro), gyro_reset, gyro_render
};
