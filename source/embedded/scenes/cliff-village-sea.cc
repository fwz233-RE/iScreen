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
// Native port of the MIT Studio library/pieces/cliff-village-sea.js.
#include "pilot-scene-native.h"
namespace {
using namespace pilot;
#include "cliff-village-sea.inc"
struct State{MaskedPainting f;double waves[40][3];};
double wavehash(int a,int b){uint32_t h=(uint32_t(uint64_t(a)*374761393u+uint64_t(b)*668265263u))*1274126177u;h^=h>>15;return double((h*2246822519u)^(h>>13))/4294967296.0;}
void reset(void *p){State &s=*static_cast<State*>(p);s.f.reset_background_mask(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout, base_layer_deflate, sizeof base_layer_deflate);for(int i=0;i<40;++i){s.waves[i][0]=wavehash(i,1)*W;s.waves[i][1]=46+wavehash(i,2)*60;s.waves[i][2]=3+wavehash(i,3)*6;}}
// This source canvas uses ToInt32/truncation, unlike Painting's rounded put.
void put(MaskedPainting &f,double x,double y,Color c){f.put((int)x,(int)y,c);}
void add(MaskedPainting &f,double x,double y,Color c,double a){f.add((int)x,(int)y,c,a);}
int kind(const MaskedPainting &f,int y,int x){return x>=0&&x<W&&y>=0&&y<H?f.layer[y*W+x]:0;}
bool render(void *p,uint32_t us,uint8_t *out){State &s=*static_cast<State*>(p);MaskedPainting &f=s.f;if(!f.valid_background)return false;const double t=us/1000000.0;f.begin();
 const Color GULL=color(0x30343c),SAIL=color(0xdadad4),HULL=color(0xcfd2d6),WAKE=color(0x8cbeea),SPAR=color(0x3a3230),SAILC=color(0xc8b8a0),FOAM=color(0x80bcee),CLOUD=color(0xe0ecf6);
 const double clouds[][4]={{.1,10,40,.8},{.55,6,30,.6},{.85,16,26,1}};
 for(auto &c:clouds){double cx=fmod(c[0]*W+t*c[3],W+60)-30;for(int y=(int)c[1]-3;y<=c[1]+3;++y)for(int x=(int)floor(cx-c[2]/2);x<cx+c[2]/2;++x){if(kind(f,y,x)!=1)continue;double a=clamp(1-fabs(x-cx)/(c[2]/2))*clamp(1-fabs(y-c[1]+sin(x*.3)*.8)/3);add(f,x,y,CLOUD,a*.85);}}
 for(auto &v:s.waves){double x0=fmod(v[0]+t*1.5,W+10)-5,near=(v[1]-42)/66;for(int k=0;k<v[2]*(.6+near);++k){int x=(int)floor(x0+k),y=(int)floor(v[1]);if(kind(f,y,x)==2)add(f,x,y,FOAM,.6);}}
 double sx=fmod(t*2.2+20,W+40)-20;const int sy=62;
 for(int k=1;k<18;++k){int x=(int)floor(sx-k);if(kind(f,sy,x)==2)add(f,x,sy+1,WAKE,.6-k/34.0);}
 for(int x=0;x<9;++x)if(kind(f,sy,(int)floor(sx+x))==2){put(f,sx+x,sy,HULL);if(x>0&&x<8)put(f,sx+x,sy+1,SPAR);}
 for(int y=1;y<11;++y){put(f,sx+4,sy-y,SPAR);for(int x=5;x<5+(11-y)*.45;++x)put(f,sx+x,sy-y,SAIL);for(int x=3;x>3-(11-y)*.25;--x)put(f,sx+x,sy-y,SAIL);}
 double mx=W-fmod(t*7+110,W+120)+20;const int my=86;
 for(int k=2;k<60;++k){int x=(int)floor(mx+k),sp=k/14;if(kind(f,my,x)==2){add(f,x,my+sp,WAKE,.85-k/75.0);add(f,x,my-sp,WAKE,.6-k/90.0);}}
 for(int x=0;x<12;++x)for(int y=0;y<2;++y)if(x>y){int px=(int)floor(mx+x);if(kind(f,my-y,px)==2)put(f,px,my-y,y?HULL:SAIL);}
 for(int x=5;x<9;++x)put(f,mx+x,my-2,SAILC);
 double top=lerp(66,24,clamp((176-92)/100.0))+(noise(176/7.0,1,3)-.5)*4;int hubx=171,huby=roundjs(top)-18;
 for(int s=0;s<4;++s){double a=t*.9+s*3.141592653589793/2,ca=cos(a),sa=sin(a);for(int r=1;r<13;++r){put(f,hubx+ca*r,huby+sa*r,SPAR);if(r>3)for(int w=1;w<4;++w)put(f,hubx+ca*r-sa*w,huby+sa*r+ca*w,w==3?SPAR:SAILC);}}
 put(f,hubx,huby,SPAR);
 const double gulls[][3]={{0,16,0},{6,19,1.3},{11,14,2.2},{-8,22,.6}};double gx=fmod(t*6,W+80)-40;
 for(auto &v:gulls){int x=roundjs(gx+v[0]),y=roundjs(v[1]+sin(t*.7+v[2])*2);bool up=sin(t*7+v[2]*3)>0;put(f,x,y,GULL);put(f,x-1,y-(up?1:0),GULL);put(f,x+1,y-(up?1:0),GULL);put(f,x-2,y-(up?2:0),GULL);put(f,x+2,y-(up?2:0),GULL);}
 f.finish(palette,palette_rgb,sizeof palette_rgb/sizeof *palette_rgb,true,out);return true;}
}
extern "C" const iscreen_scene_program_t iscreen_scene_cliff_village_sea={"cliff-village-sea",sizeof(State),reset,render};
