/* Native ports of Studio library/pieces/{paddy-buffalo-sunrise,moonlit-mausoleum}.js.
 * Immutable original paintings are baked; all moving layers run live.
 * Durations from Studio durations.json: 114000 and 20000 ms.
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
#include "pilot-scene-native.h"
namespace {
using namespace pilot;
constexpr double PI=3.14159265358979323846;
namespace paddy {
#include "paddy-buffalo-sunrise.inc"
struct State { Painting f; uint8_t layer[N]; };
void reset(void *m) { State &s=*static_cast<State *>(m); s.f.reset_background_compact(base_rgb_asset,sizeof base_rgb_asset,s.layer); }
void figure(Painting &f,const uint8_t *base_layer,double x0,double y0,bool flip,Color col,double t) {
    const auto P=[&](double x,double y) {
        const int xi=int(floor(x)), yi=int(floor(flip?y0+(y0-y)+2:y));
        if(xi<0||xi>=W||yi<0||yi>=H||(flip&&base_layer[yi*W+xi]!=2)) return;
        f.put(xi,yi,col);
    };
    const double step=sin(t*3),bx=x0+16,by=y0;
    for(int x=-9;x<=9;++x) for(int y=0;y<6+(x<-3?1:0)-fabs(x)*.08;++y) P(bx+x,by-4-y);
    for(int x=9;x<14;++x) for(int y=0;y<4;++y) if(!(x>12&&y>2)) P(bx+x,by-6-y+floor((x-9)/3.));
    for(int k=0;k<4;++k) { P(bx+10-k,by-11-(k>1?1:0)); P(bx+12+k*.5,by-11-k*.6); }
    const double legs[][2]={{-7,0},{-4,PI},{5,PI},{8,0}};
    for(const auto &l:legs) { const double sw=sin(t*3+l[1])*1.2; for(int y=0;y<4;++y) P(bx+l[0]+sw*(y/4.),by-y); }
    for(int y=0;y<5;++y) P(bx-10-y*.2,by-8+y);
    for(int y=0;y<3;++y) for(int x=-3+y;x<=3-y;++x) P(x0+x,y0-13-(2-y));
    for(int y=0;y<7;++y) { P(x0,y0-12+y); P(x0+1,y0-12+y); }
    P(x0+2,y0-9); P(x0+3,y0-8);
    for(int y=0;y<5;++y) { P(x0+step*(y/5.)*1.5,y0-5+y); P(x0+1-step*(y/5.)*1.5,y0-5+y); }
    for(int x=4;x<7;++x) P(x0+x,y0-8+(x-4)*.3);
}
bool render(void *m,uint32_t us,uint8_t *grid) {
    State &s=*static_cast<State *>(m); Painting &f=s.f; if(!f.valid_background) return false;
    const double t=us/1e6; f.begin();
    const double x=fmod(t*2.4+60,W+80)-40;
    const double y=roundjs(79+sin(x/76+6.8)*2.6+sin(x/(76*.37)+13.6)*2.6*.3)-1;
    figure(f,s.layer,x,y,true,color(0x5a6880),t); figure(f,s.layer,x,y,false,color(0x1c2224),t);
    const Color white=color(0xf2eee6),grey=color(0xc8c4bc);
    for(int i=0;i<4;++i) {
        const int xi=roundjs(W+20-fmod(t*5+i*9,W+60)), yi=roundjs(40+i*2+sin(t*.6+i)*1.5);
        const int wy=sin(t*4+i*1.3)>0?-2:1;
        f.put(xi,yi,white); f.put(xi+1,yi,white); f.put(xi-1,yi,white); f.put(xi-2,yi-1,grey);
        for(int w=1;w<4;++w) { f.put(xi-w+1,yi+roundjs(wy*w/3.),white); f.put(xi+w-1,yi+roundjs(wy*w/3.),grey); }
    }
    f.finish(palette,palette_rgb,sizeof palette_rgb/sizeof *palette_rgb,true,grid); return true;
}
}
namespace moon {
#include "moonlit-mausoleum.inc"
// The original encoder uses fractional channels, a persistent nearest cache,
// and a per-cell -2 ripple adjustment. Keep those distinct from Painting::finish.
struct State { MaskedPainting f; int8_t adj[N]; };
void reset(void *m) { State &s=*static_cast<State *>(m);s.f.reset_background_mask(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout, base_layer_deflate, sizeof base_layer_deflate);
    for(unsigned k=0;k<sizeof palette_rgb/sizeof *palette_rgb;++k)
      s.f.palette_luma[k]=float((.2126*palette[k*3]+.7152*palette[k*3+1]+.0722*palette[k*3+2])/255); }
bool render(void *m,uint32_t us,uint8_t *grid) {
    State &s=*static_cast<State *>(m); MaskedPainting &f=s.f; if(!f.valid_background) return false;
    const double t=us/1e6; f.begin(); memset(s.adj,0,sizeof s.adj);
    const Color water=color(0x2a3e70);
    for(int y=64;y<H;++y) {
        const double sine=sin((70./(y-58)-t*.9)*6.28);
        const int dx=roundjs(sine*(.4+(y-64)*.035)); const float dark=sine>.8?.45f:0.f;
        for(int x=0;x<W;++x) { const int i=y*W+x; if(f.layer[i]!=5) continue;
            int sx=x+dx; if(sx<0 || sx>=W || f.layer[y*W+sx]!=5) sx=x;
            const int j=(y*W+sx)*3;
            f.touched[i/32]|=1u<<(i%32);
            memcpy(f.rgb+i*3,f.background+j,3*sizeof(float));
            if(dark) { f.add_cell(i,water,dark); s.adj[i]=-2; }
        }
    }
    const double clouds[][6]={{.1,50,14,1.4,0x5e74a8,.9},{.6,70,34,1.1,0x4a6098,.6},{.35,40,8,.9,0x4a6098,.5}};
    for(const auto &c:clouds) {
        const double len=c[1],cy=c[2],th=c[3],span=W+len*2;
        const double cx=fmod(fmod(c[0]*W+t*c[5]*1.4,span)+span,span)-len;
        const Color col=color(uint32_t(c[4]));
        for(int x=int(floor(cx-len/2));x<cx+len/2;++x) {
            const double along=1-fabs((x-cx)/(len/2)),wob=sin(x*.13+cy)*th;
            for(int y=int(floor(cy-th*3));y<=cy+th*3;++y) {
            const float a=float(clamp(along*2)*clamp(1-fabs(y-cy-wob)/(th*1.5*(.4+along))));
            if(a>.05f&&x>=0&&x<W&&y>=0&&y<H&&f.layer[y*W+x]==1) f.add_cell(y*W+x,col,a*.75f);
          }
        }
    }
    const double bt=fmod(t,20)/20,fx=lerp(-30,W+10,bt),fy=24-bt*10;
    const double birds[][3]={{0,0,0},{6,2,1.1},{11,-1,2.3},{17,3,.6},{23,1,1.7}};
    for(const auto &b:birds) {
        const int x=roundjs(fx+b[0]),y=roundjs(fy+b[1]+sin(t*1.6+b[2])*.8),dy=sin(t*8+b[2])>0?-1:0;
        f.add(x,y,color(0x0a1024),1,f.layer,1,true); f.add(x-1,y+dy,color(0x0a1024),1,f.layer,1,true); f.add(x+1,y+dy,color(0x0a1024),1,f.layer,1,true);
    }
    const int count=sizeof palette_rgb/sizeof *palette_rgb;
    for(int word=0;word<N/32;++word) {
      const uint32_t active=f.touched[word];
      uint32_t dirty=f.first_frame?UINT32_MAX:active|f.previous[word];
      f.previous[word]=active;
      while(dirty) {
        const int bit=__builtin_ctz(dirty),i=word*32+bit;
        dirty&=dirty-1;
        const float *v=(f.touched[i/32]&(1u<<(i%32)))?f.rgb:f.background;
        const float r=v[i*3],g=v[i*3+1],b=v[i*3+2];
        const int key=((int(r)>>3)<<10)|((int(g)>>3)<<5)|(int(b)>>3); int k=f.nearest[key];
        if(k==255) { double best=1e9; for(int j=0;j<count;++j) { const double dr=palette[j*3]-r,dg=palette[j*3+1]-g,db=palette[j*3+2]-b,d=dr*dr*.3+dg*dg*.59+db*db*.11; if(d<best) { best=d;k=j; } } f.nearest[key]=uint8_t(k); }
        const float Y=(.2126f*r+.7152f*g+.0722f*b)*(1.f/255.f),lum=f.palette_luma[k];
        const int lv=Y>.86?7:int(clamp(int(floorf(5.5f+(Y-lum)*12.f))+s.adj[i],2,6));
        const unsigned sw=k*8+lv;
        if(!f.first_frame){const unsigned prior=f.cell_palette_level[i];if(prior==sw)continue;--f.palette_counts[prior];}
        f.cell_palette_level[i]=sw;++f.palette_counts[sw];
    }
    }
    f.first_frame=false;
    static const float ink[]={.135f,.257f,.378f,.51f,.635f,.757f,.878f,1};
    const iscreen_scene_tone_t tone={W,H,true,0,0,0,.82f,0,0}; iscreen_scene_halftone_palette(f.cell_palette_level,&tone,palette_rgb,count,ink,f.palette_counts,grid); return true;
}
}
}
extern "C" {
extern const iscreen_scene_program_t iscreen_scene_paddy_buffalo_sunrise={"paddy-buffalo-sunrise",sizeof(paddy::State),paddy::reset,paddy::render};
extern const iscreen_scene_program_t iscreen_scene_moonlit_mausoleum={"moonlit-mausoleum",sizeof(moon::State),moon::reset,moon::render};
}
