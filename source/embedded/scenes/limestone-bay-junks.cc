// Direct native port of library/pieces/limestone-bay-junks.js (120 second pilot).
#include "pilot-scene-native.h"
namespace {
using namespace pilot;
#include "limestone-bay-junks.inc"
struct State { MaskedPainting f; };
void reset(void *p)
{
    static_cast<State *>(p)->f.reset_background_mask(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout, base_layer_deflate, sizeof base_layer_deflate);
}
void junk(MaskedPainting &f,double x,double y,double s) {
    const Color hull=color(0x3a2a22);
    f.rect(x-9*s,y-2*s,x+9*s,y,hull); f.rect(x+6*s,y-4*s,x+10*s,y-2*s,hull);
    const int dx[]={-5,1,6}, heights[]={12,16,10};
    for(int i=0;i<3;++i) {
        double sx=x+dx[i]*s,top=y-2*s-heights[i]*s;
        f.rect(sx,top,sx+1,y-2*s,hull);
        for(int yy=(int)floor(top);yy<y-3*s;++yy) {
            double w=3*s+(yy-top)*.25;
            bool rib=(int)floor((yy-top)/(2.4*s))%2==0 && fmod(yy-top,2.4*s)<1;
            f.rect(sx-w*.3,yy,sx+w,yy+1,color(rib?0xd8805a:0xe89a72));
        }
    }
    for(int k=1;k<18;++k) f.add(x-9*s-k*1.4,y+(k%3==0?1:0),color(0xf4f4ee),(1-k/18.0)*.5,f.layer,3,true);
}
bool render(void *p,uint32_t us,uint8_t *grid) {
    if(!p||!grid) return false;
    MaskedPainting &f=static_cast<State *>(p)->f;
    const double t=us/1000000.0;
    if (!f.valid_background) return false;
    f.begin();
    const float offset = (float)t * .05f;
    for (int y = 46; y < 66; ++y) {
        const float edge = 1.0f - fabsf((y - 46) * .05f - .5f) * 2.0f;
        const float fade = .55f * fminf(1.0f, edge * 1.6f);
        const float ny = y * (1.0f / 5.2f) + 3.0f;
        for (int x = 0; x < W; ++x) {
            if (f.layer[y * W + x] != 2) continue;
            const float n = fbm3_fast(x * (1.0f / 26.0f) - offset, ny, 3);
            const float a = fminf(1.0f, fmaxf(0.0f, (n - .42f) * 2.4f)) * fade;
            if (a > .02f) f.add_cell(y * W + x, color(0xf4f4ee), a);
        }
    }
    junk(f,fmod(t*1.2+60,W+50)-25,70,.6);
    junk(f,fmod(t*2.2+110,W+70)-35,92,1.1);
    double kx=W+10-fmod(t*4,W+20),dip=sin(t*5);
    f.rect(kx-4,80,kx+4,81,color(0xf2c84a));
    f.put(kx,79,color(0xe86a4a)); f.put(kx,78,color(0xe8c8a0));
    f.line(kx-3,79+dip,kx+3,79-dip,color(0x3a2a22));
    double bt=fmod(t/16,1),fx=lerp(W+12,-30,bt),fy=20+sin(bt*6)*4;
    for(int i=0;i<4;++i) {
        int x=roundjs(fx+i*5), y=roundjs(fy+(i/2)*2+i%2+sin(t*2+i*.7));
        bool up=sin(t*9+i*.7)>0;
        f.add(x,y,color(0x4a5a5a),1,f.layer,1,true);
        f.add(x-1,y+(up?-1:0),color(0x4a5a5a),1,f.layer,1,true);
        f.add(x+1,y+(up?-1:0),color(0x4a5a5a),1,f.layer,1,true);
    }
    f.finish(palette,palette_rgb,sizeof(palette_rgb)/sizeof(*palette_rgb),false,grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_limestone_bay_junks={"limestone-bay-junks",sizeof(State),reset,render};
