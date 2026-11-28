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
// Native port of the MIT Studio library/pieces/underwater-reef.js.
#include "canyon-reef-native.h"
namespace {
using namespace canyon_reef;
constexpr int W=100,H=36,SEA=0,RAY=14,SAND=16,CORAL=22,WEED=29,FISH=32,BUB=39;
struct Fish{float y,sp,off;int dir,f,c;};
struct Axis { int cell; float blend; };
Axis axis(float v) {
 const int cell=(int)v-(v<(int)v); const float f=v-cell;
 return {cell,f*f*(3.0f-2.0f*f)};
}
struct Axes { Axis v[3]; };
Axes axes(float v) { return {{axis(v),axis(v*2),axis(v*4)}}; }
float sample(Axis x,Axis y,int seed) {
 constexpr float scale=1.0f/4294967296.0f;
 const float a=pilot::noise_hash(x.cell,y.cell,seed)*scale,b=pilot::noise_hash(x.cell+1,y.cell,seed)*scale;
 const float c=pilot::noise_hash(x.cell,y.cell+1,seed)*scale,d=pilot::noise_hash(x.cell+1,y.cell+1,seed)*scale;
 const float top=a+(b-a)*x.blend,bottom=c+(d-c)*x.blend;
 return top+(bottom-top)*y.blend;
}
struct State{
 Grid<W,H> g;iscreen_scene_cell_t reef[W*H];int bed[W];Fish fish[9];
 float school[22][3],bubbles[26][4],depthBase[H],rayDepth[H],rayPhase[W],rayOffset[W],rayShimmer[W];
};
// Animated positions use floor (coral generation below uses JS round).
void animated(State &s,float xx,float yy,uint32_t glyph,int color) {
 const int x=(int)floorf(xx),y=(int)floorf(yy);
 if(x>=0&&x<W&&y>=0&&y<H)s.g.cells[y*W+x]={s.g.pal[color],iscreen_scene_ink(glyph)};
}
void put(State &s,double x,double y,uint32_t ch,int co){s.g.set(roundjs(x),roundjs(y),ch,co);}
void branch(State &s,Random &r,double x,double y,double a,double len,int depth,int c){for(int i=0;i<len;++i){x+=cos(a);y-=sin(a)*.6;put(s,x,y,depth>1?0x2588:0x2593,CORAL+c);}put(s,x,y-1,0x25cf,CORAL+(c==3?5:2));if(depth>0){double a1=a+.5+r.next()*.3;branch(s,r,x,y,a1,len*.7,depth-1,c);double a2=a-.5-r.next()*.3;branch(s,r,x,y,a2,len*.7,depth-1,c);}}
void reset(void *p){State &s=*static_cast<State*>(p);auto &g=s.g;g.clear();
 const uint32_t sea[]={0x031432,0x06305e,0x0a5a8a,0x1a8eb4,0x5cc8dc},sand[]={0x4a4a52,0x8a7c62,0xc8b080,0xe8d4a4},coral[]={0xff5a7a,0xff8a5a,0xffb84a,0xc84ac8,0x8a5aff,0xff7ab8,0xe0405a},weed[]={0x1a6a3a,0x2ea05a,0x6ad07a},fish[]={0xffa040,0xffffff,0xffe04a,0x4ac8ff,0xff5a5a,0xb06aff,0x5affc8};
 gradient(g.pal,14,sea);gradient(g.pal+SAND,6,sand);g.pal[RAY]=0x7adcea;g.pal[RAY+1]=0xb8f0f6;memcpy(g.pal+CORAL,coral,sizeof coral);memcpy(g.pal+WEED,weed,sizeof weed);memcpy(g.pal+FISH,fish,sizeof fish);g.pal[BUB]=0xc8f4ff;g.pal[BUB+1]=0xffffff;
 for(int x=0;x<W;++x)s.bed[x]=30+roundjs(fbm(x*.08,2,3,6)*4-1);
 for(int x=0;x<W;++x)for(int y=s.bed[x];y<H;++y){double v=clamp(.7-(y-s.bed[x])*.08+(fbm(x*.3,y*.6,2,1)-.5)*.6);put(s,x,y,v>.6?0x2593:v>.35?0x2592:0x2591,SAND+band(v*6,0,5));}
 const int domes[][3]={{12,6,0},{44,5,2},{78,7,1},{93,4,5}};
 for(auto &d:domes){int cx=d[0],rad=d[1],by=s.bed[cx];for(int y=by-rad;y<=by;++y)for(double x=cx-rad*1.6;x<=cx+rad*1.6;++x){double dist=hypot((x-cx)/(rad*1.6),(y-by)/double(rad));if(dist<1){bool groove=sin(x*1.1+y*2.3+sin(y*1.7)*2)>.3;put(s,x,y,groove?0x2592:dist<.7?0x2588:0x2593,CORAL+(groove&&dist<.8?6:d[2]));}}}
 Random r{21};const int branches[][2]={{26,3},{58,0},{68,4},{35,5}};for(auto &b:branches){double len=4+r.next()*2;branch(s,r,b[0],s.bed[b[0]],3.141592653589793/2,len,3,b[1]);}
 const int fans[]={86,4};for(int fx:fans)for(int y=s.bed[fx]-10;y<s.bed[fx];++y){int w=roundjs(sin((y-(s.bed[fx]-10))/10.0*3.141592653589793)*5);for(int x=fx-w;x<=fx+w;++x)put(s,x,y,(x+y)%2?0x2573:0x253c,CORAL+3);}
 memcpy(s.reef,g.cells,sizeof s.reef);
 for(int i=0;i<9;++i){Fish &f=s.fish[i];f.y=4+floor(r.next()*22);f.sp=3+r.next()*6;f.off=r.next()*200;f.dir=r.next()<.5?1:-1;f.f=i%5;f.c=i%7;}
 for(auto &v:s.school){v[0]=r.next()*10;v[1]=r.next()*4;v[2]=r.next()*6.28;}
 for(auto &v:s.bubbles){v[0]=floor(r.next()*W);v[1]=r.next()*40;v[2]=2+r.next()*3;v[3]=r.next()*6.28;}
 for(int y=0;y<H;++y) { const float depth=y/36.0f;s.depthBase[y]=1-depth*1.05f;s.rayDepth[y]=1-depth; }
 for(int x=0;x<W;++x) { s.rayPhase[x]=x*.22f;s.rayOffset[x]=x*.02f;s.rayShimmer[x]=x*.05f; }
}
uint32_t flip(uint32_t c){switch(c){case '>':return '<';case '<':return '>';case '(':return ')';case ')':return '(';case 0x25b6:return 0x25c0;case 0x25c0:return 0x25b6;case 0x258c:return 0x2590;case 0x2590:return 0x258c;default:return c;}}
bool render(void *p,uint32_t us,uint8_t *out){State &s=*static_cast<State*>(p);auto &g=s.g;const float t=us*.000001f;
 memcpy(g.cells,s.reef,sizeof s.reef);
 Axes noiseX[W];float phase[W],shimmer[W];
 for(int x=0;x<W;++x) {
  noiseX[x]=axes(x*.06f+t*.08f);
  phase[x]=s.rayPhase[x]+sinf(t*.4f+s.rayOffset[x])*1.5f;
  shimmer[x]=.6f+.4f*sinf(t*.7f+s.rayShimmer[x]);
 }
 // The surface and opaque reef cover the water underneath them completely.
 for(int y=1;y<H;++y) {
  const Axes ny=axes(y*.15f-t*.05f);
  for(int x=0;x<W;++x) {
   if(s.reef[y*W+x].rgb!=ISCREEN_SCENE_EMPTY)continue;
   float ray=sinf(phase[x]+y*.121f);ray=ray>0?ray:0;
   const float square=ray*ray;ray=square*square*square*s.rayDepth[y]*shimmer[x];
   uint32_t glyph;int color;
   if(ray>.35f) { glyph=ray>.6f?0x2593:0x2592;color=RAY+(ray>.6f?1:0); }
   else {
    const float n=(4*sample(noiseX[x].v[0],ny.v[0],4)+2*sample(noiseX[x].v[1],ny.v[1],21)+sample(noiseX[x].v[2],ny.v[2],38))*(1.0f/7.0f);
    const float raw=s.depthBase[y]+(n-.5f)*.35f+ray*.25f;
    const float v=raw<0?0:raw>1?1:raw;
    glyph=v>.65f?0x2593:v>.3f?0x2592:0x2591;color=SEA+(int)(v*14>13?13:v*14);
   }
   g.cells[y*W+x]={g.pal[color],iscreen_scene_ink(glyph)};
  }
 }
 for(int x=0;x<W;++x)if(s.reef[x].rgb==ISCREEN_SCENE_EMPTY)animated(s,x,0,sinf(x*.5f+t*3)>0?0x2248:'~',RAY+1);
 const int weeds[][2]={{20,12},{52,14},{64,10},{72,9},{97,11},{8,8},{40,9}};
 for(auto &w:weeds)for(int j=0;j<w[1];++j)animated(s,w[0]+sinf(t*1.5f+j*.35f+w[0])*j*.18f,s.bed[w[0]]-j,j%2?')':'(',WEED+(j>w[1]-3?2:j%2));
 const uint32_t fr[][8]={{'>','<','(','(','(',0xb0,'>',0},{'>','<','>',0},{0x25c0,0x258c,0x2588,0x258c,0x2588,0x25b6,0},{'>','<','(','(',0xb0,'>',0},{'>','<','=','>',0}};
 const int lengths[]={7,3,6,6,4};for(auto &f:s.fish){float x=fmodf(t*f.sp+f.off,120)-10;if(f.dir<0)x=W-x;const float y=f.y+sinf(t*1.2f+f.off)*1.2f;int len=lengths[f.f];for(int i=0;i<len;++i){uint32_t ch=f.dir>0?fr[f.f][i]:flip(fr[f.f][len-1-i]);int c=ch==0xb0?1:f.c==0&&(ch=='('||ch==')')&&i%2?1:f.c;animated(s,x+i,y,ch,FISH+c);}}
 const float scx=50+sinf(t*.3f)*30,scy=13+sinf(t*.5f)*4;const uint32_t direction=cosf(t*.3f)>0?'>':'<';
 for(auto &v:s.school)animated(s,scx+v[0]+sinf(t*2+v[2])*.6f,scy+v[1],direction,FISH+3);
 for(auto &v:s.bubbles){const float y=33-fmodf(t*v[2]+v[1],38),x=v[0]+sinf(t*2+v[3])*.8f;animated(s,x,y,y<8?0x25cb:y<20?'o':0xb0,BUB+(y<10?1:0));}g.finish(out);return true;}
}
extern "C" const iscreen_scene_program_t iscreen_scene_underwater_reef={"underwater-reef",sizeof(State),reset,render};
