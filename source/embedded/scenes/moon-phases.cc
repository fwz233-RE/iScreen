// Direct native port of library/pieces/moon-phases.js and Grid glyph semantics.
#include "pilot-scene-native.h"
#include <stdio.h>
namespace {
using namespace pilot;
#include "moon-phases.inc"
constexpr int MW=90,MH=38,MN=MW*MH;
struct State {
    iscreen_scene_cell_t cells[MN];
    uint32_t glyphs[MN];
    float surface[3][MN];
    bool ready;
};
const char *const names[]={"NEW MOON","WAXING CRESCENT","FIRST QUARTER","WAXING GIBBOUS","FULL MOON","WANING GIBBOUS","LAST QUARTER","WANING CRESCENT"};
void reset(void *p) {
    State &s = *static_cast<State *>(p);
    static_assert(sizeof(float) == 4, "Moon surface requires float32");
    s.ready = iscreen_scene_inflate(moon_surface_deflate, sizeof moon_surface_deflate,
                                   reinterpret_cast<uint8_t *>(s.surface), sizeof s.surface);
}
void set(State &s,int x,int y,uint32_t glyph,int palette_index=-1) {
    if(x<0||x>=MW||y<0||y>=MH) return;
    int i=y*MW+x; s.glyphs[i]=glyph;
    s.cells[i].ink=iscreen_scene_ink(glyph);
    if (glyph == ' ') s.cells[i].rgb = ISCREEN_SCENE_EMPTY;
    else if (palette_index >= 0) s.cells[i].rgb = palette_rgb[palette_index];
}
void text(State &s,int x,int y,const char *v,int pal) {
    for(;*v;++v,++x) set(s,x,y,(unsigned char)*v,pal);
}
bool render(void *p,uint32_t us,uint8_t *grid) {
    if(!p||!grid) return false;
    State &s=*static_cast<State *>(p);
    if (!s.ready) return false;
    const auto &alb = s.surface[0], &nzs = s.surface[1], &nxs = s.surface[2];
    const double t = us / 1000000.0, ph = fmod(t / 18, 1) * 6.283185307179586;
    const float lx_light = (float)sin(ph), lz_light = (float)-cos(ph);
    const float glow_scale = (.5f + .5f * lz_light) * .55f;
    for(int y=0;y<MH;++y) for(int x=0;x<MW;++x) {
        int i=y*MW+x;
        if(nzs[i]<0) {
            const float dx = x + .5f - 45.0f, dy = (y - 16) * 2.0f;
            const float glow = expf((30.0f - sqrtf(dx * dx + dy * dy)) * (1.0f / 9.0f)) * glow_scale;
            const float v = fminf(1.0f, fmaxf(0.0f, fbm3_fast(x * .04f, y * .1f + (float)t * .01f, 4) * .7f - .12f + glow));
            set(s, x, y, v > .45f ? 0x2592 : 0x2591, (int)fminf(5.0f, v * 6.0f));
        } else {
            const float lum = nxs[i] * lx_light + nzs[i] * lz_light;
            if (lum > 0.0f) {
                const float v = fminf(1.0f, alb[i] * (.35f + .75f * powf(lum, .6f)));
                set(s, x, y, v > .35f ? 0x2588 : 0x2593, 8 + (int)fminf(11.0f, v * 12.0f));
            } else {
                int e=alb[i]>.6?2:alb[i]>.45?1:0;
                set(s,x,y,lum>-.08?0x2592:0x2591,20+e);
            }
        }
    }
    for(int i=0;i<120;++i) {
        int x=(int)stars[i*4],y=(int)stars[i*4+1],j=x+y*MW;
        if(s.glyphs[j]!=0x2591||nzs[j]>=0) continue;
        double b=stars[i*4+3],tw=.5+.5*sin(t*(1+b*2)+stars[i*4+2]);
        set(s,x,y,b>.85&&tw>.5?'+':tw>.35?0xb7:'.',6+(b>.5?1:0));
    }
    int idx=(int)floor(ph/6.283185307179586*8+.5)%8,lit=roundjs((1-cos(ph))*.5*100);
    // One cell per JS character, including the middle dot and leading padding.
    int name_len=(int)strlen(names[idx]), label_len=name_len+13,lx=(MW-label_len)/2;
    for(int x=lx-2;x<lx+label_len+2;++x) set(s,x,35,' ');
    text(s,lx,35,names[idx],24);
    text(s,lx+name_len,35,"  ",23); set(s,lx+name_len+2,35,0xb7,23);
    char suffix[20]; snprintf(suffix,sizeof suffix,"  %3d%% lit",lit);
    text(s,lx+name_len+3,35,suffix,23);
    for(int k=0;k<8;++k) {
        int x=(int)floor(45-16+k*4.5);
        for(int xx=x-1;xx<=x+1;++xx) set(s,xx,33,' ');
        set(s,x,33,k==idx?0x25cf:0x25cb,k==idx?24:23);
    }
    const iscreen_scene_tone_t tone={MW,MH,false,0,0,0,-1,0,0};
    iscreen_scene_halftone(s.cells,&tone,grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_moon_phases={"moon-phases",sizeof(State),reset,render};
