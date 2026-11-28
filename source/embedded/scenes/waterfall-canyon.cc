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
// Native port of the MIT Studio library/pieces/waterfall-canyon.js.
#include "canyon-reef-native.h"
namespace {
using namespace canyon_reef;
constexpr int W=96,H=38,SKY=0,ROCK=6,GREEN=20,FALL=23,POOL=29,MIST=35;
// Cache only scene-owned data; the reef renderer keeps its original helpers.
struct Axis { int cell; float blend; };
Axis axis(float v) {
 const int cell=(int)v-(v<(int)v); float f=v-cell;
 return {cell,f*f*(3.0f-2.0f*f)};
}
float sample(Axis x,Axis y,int seed) {
 constexpr float scale=1.0f/4294967296.0f;
 const float a=pilot::noise_hash(x.cell,y.cell,seed)*scale;
 const float b=pilot::noise_hash(x.cell+1,y.cell,seed)*scale;
 const float c=pilot::noise_hash(x.cell,y.cell+1,seed)*scale;
 const float d=pilot::noise_hash(x.cell+1,y.cell+1,seed)*scale;
 const float top=a+(b-a)*x.blend,bottom=c+(d-c)*x.blend;
 return top+(bottom-top)*y.blend;
}
struct Axes { Axis v[3]; };
Axes axes(float v) { return {{axis(v),axis(v*2.0f),axis(v*4.0f)}}; }
float fractal(const Axes &x,const Axes &y,int seed,int oct=3) {
 const float v=4.0f*sample(x.v[0],y.v[0],seed)+2.0f*sample(x.v[1],y.v[1],seed+17);
 return oct==2?v*(1.0f/6.0f):(v+sample(x.v[2],y.v[2],seed+34))*(1.0f/7.0f);
}
float unit(float v) { return v<0?0:v>1?1:v; }
int level(float v,int hi) { const int i=(int)v; return v<0?0:i>hi?hi:i; }
struct State {
 Grid<W,H> g;
 iscreen_scene_cell_t terrain[W*H];
 int left[H],right[H],top[W],fallLeft[H],fallRight[H];
 float drops[40][3],fallEdge[H][15],poolPhase[9][W],poolBase[9][W];
 float mistX[45],mistY[10];
};
void put(State &s,int x,int y,uint32_t glyph,int color) {
 s.g.cells[y*W+x]={s.g.pal[color],iscreen_scene_ink(glyph)};
}
void reset(void *p) {
 State &s=*static_cast<State*>(p); auto &g=s.g;
 const uint32_t sky[]={0x3a7ac8,0x7ab4e8,0xcfe6f6},rock[]={0x2a120c,0x5a2616,0x8e4424,0xc06a38,0xe09a5c,0xf2c48a},fall[]={0x3a7aa8,0x8ac8ea,0xdff4ff,0xffffff},pool[]={0x06283a,0x0e4a5e,0x1e7a8a,0x5ab0b8};
 gradient(g.pal,6,sky); gradient(g.pal+ROCK,14,rock); gradient(g.pal+FALL,6,fall); gradient(g.pal+POOL,6,pool);
 g.pal[GREEN]=0x1a3a1c;g.pal[GREEN+1]=0x2e5e2a;g.pal[GREEN+2]=0x4a8038;g.pal[MIST]=0xb8d8e4;g.pal[MIST+1]=0xe8f6fa;
 for(int y=0;y<H;++y) { s.left[y]=roundjs(32+y*.22+(fbm(y*.2,1,3,3)-.5)*8); s.right[y]=roundjs(64-y*.22+(fbm(y*.2,7,3,3)-.5)*8); }
 Random r{9}; for(auto &d:s.drops) { d[0]=r.next()*2-1;d[1]=r.next()*6.28;d[2]=.5+r.next(); }
 g.clear();
 // Back wall, stratified faces and greenery are independent of time.
 for(int y=7;y<29;++y) for(int x=s.left[y];x<=s.right[y];++x) {
  const float v=.25f+(fractal(axes(x*.15f),axes(y*.4f),8,2)-.5f)*.4f+(y%4==0?-.08f:0);
  put(s,x,y,0x2593,ROCK+level(v*14,13));
 }
 for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
  const bool inL=x<s.left[y]; if(!inL&&x<=s.right[y])continue;
  const float strata=sinf(y*1.1f+fractal(axes(x*.06f),axes(y*.1f),5,2)*5)*.12f;
  const int face=inL?s.left[y]-x:x-s.right[y];
  const float n=fractal(axes(x*.1f),axes(y*.35f),11);
  const float v=unit(.35f+strata+(inL?.15f:-.05f)+(n-.5f)*.5f-(face<2?.15f:0)-y*.008f);
  put(s,x,y,v>.7f?0x2588:v>.45f?0x2593:v>.25f?0x2592:0x2591,ROCK+level(v*14,13));
  if(y>4&&fractal(axes(x*.25f),axes(y*.8f),40,2)>.7f)
   put(s,x,y,n>.5f?0x2593:0x2592,GREEN+(n>.55f?2:1));
 }
 for(int x=0;x<W;++x) {
  s.top[x]=(x<s.left[2]||x>s.right[2])?2+roundjs(noise(x*.15,0,2)*2):0;
  if(s.top[x])put(s,x,s.top[x],0x2584,GREEN+1);
 }
 for(int x=41;x<=55;++x)put(s,x,7,0x2580,FALL+1);
 memcpy(s.terrain,g.cells,sizeof s.terrain);
 for(int y=8;y<29;++y) {
  const float spread=5+(y-7)*.12f;
  s.fallLeft[y]=(int)ceilf(48-spread); s.fallRight[y]=(int)floorf(48+spread);
  for(int x=s.fallLeft[y];x<=s.fallRight[y];++x)
   s.fallEdge[y][x-s.fallLeft[y]]=(1-fabsf((x-48)/spread))*.5f;
 }
 for(int y=29;y<H;++y)for(int x=s.left[y]-6;x<=s.right[y]+6;++x) {
  const float dx=(x-48)*.5f,dy=y-29,d=sqrtf(dx*dx+dy*dy*2.25f);
  s.poolPhase[y-29][x]=d*.9f;
  s.poolBase[y-29][x]=.35f+expf(-d*.125f)*.5f-dy*.03f;
 }
 for(int x=26;x<=70;++x) { const float dx=(x-48)/14.0f; s.mistX[x-26]=expf(-dx*dx)*1.6f; }
 for(int y=22;y<32;++y) { const float dy=(y-29)*.25f; s.mistY[y-22]=expf(-dy*dy); }
}
bool render(void *p,uint32_t us,uint8_t *out) {
 State &s=*static_cast<State*>(p); auto &g=s.g; const float t=us*.000001f;
 memcpy(g.cells,s.terrain,sizeof s.terrain);
 // Cache noise coordinates once per axis and octave, rather than per cell.
 Axes noiseX[W],noiseY[10]; Axis fallX[15];
 for(int x=0;x<W;++x)noiseX[x]=axes(x*.05f+t*.04f);
 for(int y=0;y<7;++y)noiseY[y]=axes(y*.3f);
 // Sky hidden by terrain is never evaluated. Grass-top sky has its own bands.
 for(int y=0;y<7;++y)for(int x=0;x<W;++x) {
  const bool edge=y<s.top[x];
  if(!edge&&g.cells[y*W+x].rgb!=ISCREEN_SCENE_EMPTY)continue;
  const float c=fractal(noiseX[x],noiseY[y],2),v=y*.1f+(c-.5f)*.8f;
  put(s,x,y,edge?0x2592:c>.6f?0x2588:c>.5f?0x2593:0x2592,
      SKY+level(edge?v*6+1:(unit(v)+(c>.55f?.4f:0))*6,5));
 }
 for(int x=41;x<=55;++x)fallX[x-41]=axis(x*1.3f);
 for(int y=8;y<29;++y) {
  const Axis fy=axis(y*.25f-t*7);
  for(int x=s.fallLeft[y];x<=s.fallRight[y];++x) {
   const float v=unit(sample(fallX[x-41],fy,5)*.7f+s.fallEdge[y][x-s.fallLeft[y]]);
   put(s,x,y,v>.75f?0x2588:v>.55f?0x2593:v>.35f?0x2502:0x2592,FALL+level(v*6,5));
  }
 }
 for(int x=0;x<W;++x)noiseX[x]=axes(x*.1f-t*.2f);
 for(int y=0;y<9;++y)noiseY[y]=axes((y+29)*.4f);
 for(int y=29;y<H;++y)for(int x=s.left[y]-6;x<=s.right[y]+6;++x) {
  const float ring=sinf(s.poolPhase[y-29][x]-t*4);
  const float n=fractal(noiseX[x],noiseY[y-29],6,2);
  const float v=unit(s.poolBase[y-29][x]+ring*.15f+(n-.5f)*.5f);
  put(s,x,y,ring>.75f?'~':v>.6f?0x2593:v>.35f?0x2592:0x2591,POOL+level(v*6,5));
 }
 for(const auto &d:s.drops) {
  const float life=fmodf(t*d[2]+d[1],1.6f)/1.6f;
  put(s,(int)floorf(48+d[0]*11*(.5f+life)),(int)floorf(29-sinf(life*3.141592653589793f)*5),life<.5f?0xb0:0xb7,MIST+1);
 }
 for(int x=26;x<=70;++x)noiseX[x-26]=axes(x*.12f+t*.3f);
 for(int y=22;y<32;++y)noiseY[y-22]=axes(y*.4f-t*.5f);
 for(int y=22;y<32;++y)for(int x=26;x<=70;++x) {
  const float envelope=s.mistX[x-26]*s.mistY[y-22];
  // Normalized fbm is bounded by one, so these cells cannot reach the cutoff.
  if(envelope<=.45f)continue;
  const float a=fractal(noiseX[x-26],noiseY[y-22],17)*envelope;
  if(a>.45f)put(s,x,y,a>.85f?0x2593:a>.6f?0x2592:0x2591,MIST+(a>.7f?1:0));
 }
 g.finish(out);return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_waterfall_canyon={"waterfall-canyon",sizeof(State),reset,render};
