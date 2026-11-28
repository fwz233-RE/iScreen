/*
 * MIT License
 *
 * Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
// Native port of the MIT Studio library/pieces/autumn-forest.js.
#include "canyon-reef-native.h"
namespace {
using namespace canyon_reef;
constexpr int W=100,H=36,SKY=0,MIST=3,LEAF=7,BARK=19,FLOOR=23,PATH=31,FALL=35;
struct State {
 Grid<W,H> g;
 iscreen_scene_cell_t fixed[W*H];
 float haze[20*W], skyHue[20*W], canopyHue[15*W];
 double leaves[50][5];
};
// Float noise is accurate away from quantization boundaries. Re-evaluate the
// original double expression near every branch/band boundary, never interpolate
// glyphs, palette indices, or the falling leaves' floor/modulo discontinuities.
inline bool near(float a,float b){return fabsf(a-b)<0.00005f;}
inline bool near_integer(float a){return near(a,roundf(a));}
inline int bandf(float a,int lo,int hi){int v=(int)floorf(a);return v<lo?lo:v>hi?hi:v;}
void sky_exact(State &s,int x,int y,double t){
 double n=fbm(x*.07+t*.02,y*.18,3,3),glow=exp(-pow((x-50)/20.0,2)-pow((y-19)/8.0,2)),haze=glow+(y>15?.25:0);
 if(n+haze*.6>.82)s.g.set(x,y,haze>.5?0x2588:0x2593,SKY+(haze>.5?2:1));
 else if(haze>.3||n<.42)s.g.set(x,y,n>.5?0x2593:0x2592,MIST+band(n*3+haze*2,0,3));
 else{double hue=fbm(x*.04,y*.08,2,33);s.g.set(x,y,n>.58?0x2588:0x2593,LEAF+band(hue*10+(n-.5)*6,2,11));}
}
void canopy_exact(State &s,int x,int y,double t){
 double sway=sin(t*.8+y*.3)*.6,n=fbm((x+sway)*.09,y*.22,4,11),thick=n-y*.03+(abs(x-50)>26?.15:0);
 if(thick>.36){double hue=fbm(x*.05,y*.1,2,29),v=clamp(hue*.9+(n-.5)*.8+(y<3?-.15:0));s.g.set(x,y,n>.6?0x2588:n>.5?0x2593:0x2592,LEAF+band(v*12,0,11));}
}
void reset(void *p){State &s=*static_cast<State*>(p);auto &g=s.g;
 const uint32_t sky[]={0xf6d9a0,0xfbecc8},mist[]={0xc89a6a,0xe2b888,0xf0d0a0},leaf[]={0x5a1408,0x9a2a10,0xd24a14,0xf07a1e,0xf8a830,0xfcd25a},floorc[]={0x3a1a0c,0x6a2e12,0xa04a1a,0xd07a2a},path[]={0x7a5a3a,0xb08a5a,0xd8b480},bark[]={0x1e120c,0x3a2416,0x5a3a22,0x7a5434},fall[]={0xff6a1a,0xffb030,0xe83a1a,0xffd84a};
 gradient(g.pal,3,sky);gradient(g.pal+MIST,4,mist);gradient(g.pal+LEAF,12,leaf);gradient(g.pal+FLOOR,8,floorc);gradient(g.pal+PATH,4,path);memcpy(g.pal+BARK,bark,sizeof bark);memcpy(g.pal+FALL,fall,sizeof fall);
 g.clear();
 Random r{52};for(int i=0;i<9;++i){int bx=(int)floor(r.next()*W);for(int y=8;y<=20;++y)g.set(bx,y,0x2502,BARK+2);}
 for(auto &l:s.leaves){l[0]=r.next()*W;l[1]=r.next()*40;l[2]=2+r.next()*3;l[3]=r.next()*6.28;l[4]=floor(r.next()*4);}
 // Cache the static layers in their Studio order: back trunks, floor, path,
 // foreground trunks. Empty upper cells leave the animated sky untouched.
 for(int y=20;y<H;++y)for(int x=0;x<W;++x){double n=fbm(x*.15,y*.5,3,7),v=clamp(.3+(y-19)/17.0*.4+(n-.5)*.8);g.set(x,y,n>.62||v>.55?0x2593:0x2592,n>.62?LEAF+8+(int)floor(n*10)%4:FLOOR+band(v*8,0,7));}
 for(int y=20;y<H;++y){double d=(y-19)/17.0,c=50+sin(d*3+.5)*6*d,hw=1+d*16;for(int x=(int)floor(c-hw);x<=c+hw;++x){bool edge=fabs(x-c)>hw-1.5;double n=fbm(x*.3,y*.7,2,19);if(n>.66)g.set(x,y,0x2022,LEAF+9);else g.set(x,y,edge?0x2592:n>.45?0x2593:0x2592,PATH+band(d*2+n*2,0,3));}}
 const int trunks[][2]={{4,7},{17,4},{80,5},{93,8},{30,3},{68,3}};
 for(auto &tr:trunks){int tx=tr[0],w=tr[1];for(int y=0;y<H;++y){int flare=y>32?y-32:0;for(int x=tx-flare;x<tx+w+flare;++x){int lx=x-tx,lit=lx==0?3:lx==w-1?0:(lx+y/3)%3==0?1:2;g.set(x,y,lx==0?0x2590:(lx+y)%5==0?0x2551:0x2588,BARK+lit);}}}
 memcpy(s.fixed,g.cells,sizeof s.fixed);
 for(int y=0;y<20;++y)for(int x=0;x<W;++x){int i=y*W+x;s.haze[i]=exp(-pow((x-50)/20.0,2)-pow((y-19)/8.0,2))+(y>15?.25:0);s.skyHue[i]=fbm(x*.04,y*.08,2,33);if(y<15)s.canopyHue[i]=fbm(x*.05,y*.1,2,29);}
}
bool render(void *p,uint32_t us,uint8_t *out){State &s=*static_cast<State*>(p);auto &g=s.g;
 const double t=us/1000000.0;const float tf=(float)t;
 for(int y=0;y<20;++y)for(int x=0;x<W;++x){
  int i=y*W+x;float n=pilot::fbm3_fast(x*.07f+tf*.02f,y*.18f,3),h=s.haze[i];
  float mist=n*3+h*2,leaf=s.skyHue[i]*10+(n-.5f)*6;
  if(near(n+h*.6f,.82f)||near(h,.5f)||near(h,.3f)||near(n,.42f)||near(n,.5f)||near(n,.58f)||near_integer(mist)||near_integer(leaf)){sky_exact(s,x,y,t);continue;}
  if(n+h*.6f>.82f)g.set(x,y,h>.5f?0x2588:0x2593,SKY+(h>.5f?2:1));
  else if(h>.3f||n<.42f)g.set(x,y,n>.5f?0x2593:0x2592,MIST+bandf(mist,0,3));
  else g.set(x,y,n>.58f?0x2588:0x2593,LEAF+bandf(leaf,2,11));
 }
 for(int i=0;i<20*W;++i)if(s.fixed[i].rgb!=ISCREEN_SCENE_EMPTY)g.cells[i]=s.fixed[i];
 memcpy(g.cells+20*W,s.fixed+20*W,sizeof(iscreen_scene_cell_t)*(H-20)*W);
 for(int y=0;y<15;++y){
  const float sway=(float)(sin(t*.8+y*.3)*.6);
  for(int x=0;x<W;++x){
   const float xx=(x+sway)*.09f,yy=y*.22f;
   float n=(8*pilot::noise_fast(xx,yy,11)+4*pilot::noise_fast(xx*2,yy*2,28)+2*pilot::noise_fast(xx*4,yy*4,45)+pilot::noise_fast(xx*8,yy*8,62))*(1.0f/15);
   float thick=n-y*.03f+(abs(x-50)>26?.15f:0),v=(s.canopyHue[y*W+x]*.9f+(n-.5f)*.8f+(y<3?-.15f:0))*12;
   if(near(thick,.36f)||near(n,.6f)||near(n,.5f)||near_integer(v)){canopy_exact(s,x,y,t);continue;}
   if(thick>.36f)g.set(x,y,n>.6f?0x2588:n>.5f?0x2593:0x2592,LEAF+bandf(v,0,11));
  }
 }
 for(auto &l:s.leaves){double y=fmod(t*l[2]+l[1],40)-2,x=fmod(l[0]+sin(t*1.4+l[3])*3+t*1.5,W),flick=sin(t*5+l[3]);g.set(x,y,flick>.3?0x25c6:flick>-.3?0x25aa:0x25c7,FALL+(int)l[4]);}
 g.finish(out);return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_autumn_forest={"autumn-forest",sizeof(State),reset,render};
