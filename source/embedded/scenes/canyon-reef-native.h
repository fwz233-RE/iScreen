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
// Bounded native equivalents of the MIT Studio library/lib/kit.js helpers.
#ifndef ISCREEN_CANYON_REEF_NATIVE_H
#define ISCREEN_CANYON_REEF_NATIVE_H
#include "pilot-scene-native.h"
#include <cstdlib>
#include <initializer_list>
namespace canyon_reef {
using pilot::clamp; using pilot::lerp; using pilot::noise; using pilot::fbm; using pilot::roundjs;
struct Random { uint32_t a; double next() { a+=0x6d2b79f5u; uint32_t t=(a^(a>>15))*(a|1u); t^=t+(t^(t>>7))*(t|61u); return double(t^(t>>14))/4294967296.0; } };
template<size_t C> void gradient(uint32_t *out,int n,const uint32_t (&stops)[C]) {
 for(int i=0;i<n;++i) { double t=double(i)/(n-1)*(C-1); int j=(int)fmin(C-2,floor(t)); out[i]=0;
 for(int shift=0;shift<=16;shift+=8) { int a=(stops[j]>>shift)&255,b=(stops[j+1]>>shift)&255; out[i]|=uint32_t(roundjs(a+(b-a)*(t-j)))<<shift; } }
}
inline int band(double v,int lo,int hi) { return (int)clamp(floor(v),lo,hi); }
template<int W,int H> struct Grid {
 iscreen_scene_cell_t cells[W*H]; uint32_t pal[64];
 void clear() { for(auto &c:cells) c={ISCREEN_SCENE_EMPTY,0}; }
 void set(double xx,double yy,uint32_t glyph,int co) { int x=(int)floor(xx),y=(int)floor(yy); if(x>=0&&y>=0&&x<W&&y<H) cells[y*W+x]={pal[co],iscreen_scene_ink(glyph)}; }
 void finish(uint8_t *out) { static const iscreen_scene_tone_t tone={W,H,false,0,0,0,-1,0,0}; iscreen_scene_halftone(cells,&tone,out); }
};
}
#endif
