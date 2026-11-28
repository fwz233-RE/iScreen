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
// Native port of the MIT Studio library/pieces/golden-gate-fog.js.
#include "canyon-reef-native.h"
namespace {
using namespace canyon_reef;
constexpr int W=100,H=36,DECK=21,TOP=3,HZ=23;
struct State { Grid<W,H> g; float cable[W],hill[W],sky[HZ][W],sx[W],cx[W]; };
int grp(float v,int offset,int n){return offset+(v<=0?0:v>=1?n-1:(int)(v*n));}
// Grid coordinates in this scene are integral except for the static cable.
void set(Grid<W,H> &g,int x,int y,uint32_t glyph,int co){
 if(x>=0&&y>=0&&x<W&&y<H)g.cells[y*W+x]={g.pal[co],iscreen_scene_ink(glyph)};
}
float fog_noise(float x,float y){
 return (8*pilot::noise_fast(x,y,7)+4*pilot::noise_fast(x*2,y*2,24)+
  2*pilot::noise_fast(x*4,y*4,41)+pilot::noise_fast(x*8,y*8,58))*(1.0f/15);
}
void prepare_static(State &s);
void reset(void *p){State &s=*static_cast<State*>(p);auto &g=s.g;
 const uint32_t sky[]={0x2a4a7a,0x5a7aa8,0xc8a8a8,0xf8c890,0xffe4b8},sea[]={0x0e1e30,0x1e3450,0x34506e},fog[]={0x8a90a0,0xb4b8c4,0xdcdee4,0xf6f6f8};
 gradient(g.pal,12,sky);gradient(g.pal+15,5,sea);gradient(g.pal+24,8,fog);
 const uint32_t hill[]={0x2a3448,0x3e4a60,0x5a6478},red[]={0x5a1408,0x8e2412,0xc4381a,0xe8582a};memcpy(g.pal+12,hill,sizeof hill);memcpy(g.pal+20,red,sizeof red);g.pal[32]=0xffd88a;
 for(int x=0;x<W;++x){double u=x<27?x/27.0:x>73?(99-x)/26.0:(x-50)/23.0;s.cable[x]=(float)(x<27||x>73?18-14*u*u:19-15*u*u);s.hill[x]=(float)(22-fmax(0,6*exp(-pow((x-90)/14.0,2))+4*exp(-pow((x-6)/12.0,2)))-fbm(x*.1,1,2,3)*1.5);}prepare_static(s);}
// Static sky terms are independent of animation time.
void prepare_static(State &s){
 for(int y=0;y<HZ;++y)for(int x=0;x<W;++x)
  s.sky[y][x]=(float)(pow(y/23.0,1.2)+exp(-hypot((x-50)/30.0,y-HZ)/3)*.1);
 for(int x=0;x<W;++x){s.sx[x]=sinf(x*.09f);s.cx[x]=cosf(x*.09f);}
}
void tower(Grid<W,H>&g,int tx,bool below){for(int y=TOP;y<H;++y){if(below?y<=DECK+1:y>DECK+1)continue;for(int lx: {tx-2,tx+2}){set(g,lx,y,0x2588,grp(lx>tx?1:2,20,4));set(g,lx+(lx>tx?1:-1),y,0x258c,20);}if(!below&&(y==3||y==8||y==13||y==17))for(int x=tx-1;x<=tx+1;++x)set(g,x,y,y==3?0x2588:0x2580,grp(2,20,4));}if(!below){set(g,tx-2,2,0x2584,23);set(g,tx+2,2,0x2584,23);}}
bool render(void *p,uint32_t us,uint8_t *out){
 State &s=*static_cast<State*>(p);auto &g=s.g;
 const float t=us*0.000001f;
 g.clear();
 for(int y=0;y<HZ;++y)for(int x=0;x<W;++x){
  float v=clamp(s.sky[y][x]+(pilot::fbm3_fast(x*.03f-t*.03f,y*.3f,2)-.5f)*.3f);
  set(g,x,y,v>.35f?0x2588:0x2593,grp(v,0,12));
 }
 for(int x=0;x<W;++x)for(int y=(int)ceilf(s.hill[x]);y<HZ;++y)set(g,x,y,0x2588,14);
 for(int y=HZ;y<H;++y)for(int x=0;x<W;++x){
  float w=pilot::noise_fast(x*.2f-t*.3f,y*.9f,4);
  set(g,x,y,w>.6f?0x2593:0x2588,grp((y-HZ)/12.0f+(w-.5f)*.6f,15,5));
 }
 tower(g,27,true);tower(g,73,true);
 const float drift=sinf(t*.2f)*.3f;
 for(int y=12;y<H;++y){
  const float body=y>DECK?.9f-(y-DECK)*.02f:.9f-(DECK-y)*.11f;
  const float sa=sinf(-t*.6f+y*.2f),ca=cosf(-t*.6f+y*.2f);
  for(int x=0;x<W;++x){
   float n=fog_noise(x*.05f-t*.35f,y*.22f+drift);
   float roll=(s.sx[x]*ca+s.cx[x]*sa)*.12f,f=n*body*1.6f+roll-.62f;
   if(f>0)set(g,x,y,f>.24f?0x2588:f>.12f?0x2593:0x2592,grp(.2f+f*2.2f,24,8));
  }
 }
 tower(g,27,false);tower(g,73,false);
 const int light=(int)(us/125000U)%6;
 for(int x=0;x<W;++x){
  const int cy=(int)s.cable[x];set(g,x,cy,0x2588,23);
  if(x%2==0&&abs(x-27)>2&&abs(x-73)>2)for(int y=cy+1;y<DECK;++y)set(g,x,y,0x2502,23);
  set(g,x,DECK,0x2580,23);set(g,x,DECK+1,0x2588,20);
  if(x%6==light)set(g,x,DECK,0x2580,32);
 }
 set(g,27,1,0x2022,32);set(g,73,1,0x2022,32);
 for(int y=18;y<24;++y)for(int x=0;x<W;++x){
  float n=pilot::fbm3_fast(x*.07f-t*.5f,y*.4f+9,11);
  if(n>.66f)set(g,x,y,n>.72f?0x2593:0x2592,grp((n-.6f)*5,24,8));
 }
 g.finish(out);return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_golden_gate_fog={"golden-gate-fog",sizeof(State),reset,render};
