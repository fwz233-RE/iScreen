// Direct native port of library/pieces/cliff-lighthouse-night.js.
#include "pilot-scene-native.h"
namespace {
using namespace pilot;
#include "cliff-lighthouse-night.inc"
struct State { MaskedPainting f; };
void reset(void *p)
{
    static_cast<State *>(p)->f.reset_background_mask(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout, base_layer_deflate, sizeof base_layer_deflate);
}
bool render(void *p,uint32_t us,uint8_t *grid) {
    if(!p||!grid) return false;
    MaskedPainting &f=static_cast<State *>(p)->f;
    double t=us/1000000.0;
    if (!f.valid_background) return false;
    f.begin();
    const Color cl=color(0x2a3a66),cl2=color(0x3a4c7a),ink=color(0x0a0e1a),warm=color(0xffb860),beam=color(0xfff0b8);
    const double clouds[][5]={{.15,.35,12,3,.9},{.6,.42,22,2.5,.6},{.9,.3,6,2,1.2},{.35,.28,34,2,.8},{.8,.5,44,3,.5}};
    for(const auto &c:clouds) {
        const double length = c[1] * W;
        const double center = fmod(fmod(c[0] * W + t * c[4] * 1.5, W + length) + W + length,
                                   W + length) - length / 2;
        const float v = (float)c[2], th = (float)c[3];
        const int first = (int)fmax(0, floor(center - length / 2));
        const int end = (int)fmin(W, ceil(center + length / 2));
        const float inverse_half = 2.0f / (float)length;
        for (int y = (int)floorf(v - th * 3.0f); y <= (int)(v + th * 3.0f); ++y) {
            const float noise_y = y * (1.0f / 3.0f) + v;
            const float dy = y - v;
            const Color cloud_color = y < v ? cl2 : cl;
            for (int x = first; x < end; ++x) {
                const int cell = y * W + x;
                if (f.layer[cell] != 0) continue;
                const float along = 1.0f - fabsf((x - (float)center) * inverse_half);
                if (along <= .02f) continue;
                const float n = noise_fast(x * (1.0f / 7.0f), noise_y, 4);
                const float edge = 1.2f - fabsf(dy - (n - .5f) * 3.0f) / (th * (.6f + along));
                const float a = fminf(1.0f, along * 2.5f) * fminf(1.0f, edge);
                if (a > .05f) f.add_cell(cell, cloud_color, a * .9f);
            }
        }
    }
    int sx=roundjs(lerp(-40,120,fmod(t+26,64)/64)),sy=69;
    for(int x=-13;x<=13;++x) { f.add(sx+x,sy,ink,1,f.layer,2); if(abs(x)<12) f.add(sx+x,sy-1,ink,1,f.layer,2); }
    for(int x=-4;x<=6;++x) for(int y=2;y<=4;++y) f.add(sx+x,sy-y,ink,1,f.layer,2);
    for(int y=5;y<=9;++y) f.add(sx+3,sy-y,ink,1,f.layer,2);
    for(int y=2;y<=8;++y) f.add(sx-9,sy-y,ink,1,f.layer,2);
    f.add(sx+4,sy-7,ink,1,f.layer,2); f.add(sx+2,sy-6,ink,1,f.layer,2);
    for(int px=-8;px<=10;px+=3) f.add(sx+px,sy-1,warm,.9,f.layer,2);
    f.add(sx-9,sy-9,color(0xffe08a),1,f.layer,2);
    for(int i=0;i<26;++i) {
        double p=fmod(((i*29)%41)/41.0+t*.03,1),len=3+16*p,x0=((i*61)%89)/89.0*(W+20)-10;
        int y=roundjs(72+35*pow(p,1.4));
        for(int x=roundjs(x0-len/2);x<x0+len/2;++x) {
            f.add(x,y,color(0x8aa0c8),.55,f.layer,2); f.add(x,y+1,color(0x1a2c52),.5,f.layer,2);
        }
    }
    for(int y=76;y<H;++y) {
        int fx=-1; for(int x=60;x<W;++x) if(f.layer[y*W+x]==3) { fx=x; break; }
        if(fx<0) continue;
        double p=fmod(t*.6+y*.07,1); int reach=roundjs(2+p*8);
        for(int x=fx-reach;x<fx;++x) f.add(x,y,color(0xa8b8d8),(1-p)*.75*(x==fx-reach?1:.5),f.layer,2);
    }
    for(int i=0;i<2;++i) {
        int x=i?176:166;
        double flicker=.85+.15*sin(t*5.3+i*2)*sin(t*1.7+i);
        Color c=mix(color(0xe89048),warm,flicker);
        for(int yy=48;yy<51;++yy) for(int xx=x;xx<x+3;++xx) f.add(xx,yy,c,1);
    }
    const float cs = (float)cos(t * .8), sn = (float)sin(t * .8);
    const float beam_length = 8.0f + 150.0f * fabsf(cs);
    const float inverse_length = 1.0f / beam_length;
    const int direction = cs >= 0 ? 1 : -1;
    for (int dx = 4; dx < beam_length; ++dx) {
        const int x = 150 + direction * dx;
        if (x < 0 || x >= W) break;
        const float half_height = 1.5f + dx * .19f;
        const float reciprocal_height = 1.0f / half_height;
        const float strength = powf(1.0f - dx * inverse_length, .6f) * (.45f + .35f * fabsf(cs));
        const int first = (int)fmaxf(0.0f, ceilf(16.0f - half_height));
        const int last = (int)fminf(H - 1.0f, floorf(16.0f + half_height));
        for (int y = first; y <= last; ++y) {
            const int cell = y * W + x;
            const float edge = 1.0f - fabsf((float)(y - 16)) * reciprocal_height;
            if (edge > 0.0f && f.layer[cell] != 4) {
                f.add_cell(cell, beam, strength * fminf(1.0f, edge * 1.6f));
            }
        }
    }
    const float glow_radius = 7.0f + 7.0f * (float)clamp(sn);
    const float glow_alpha = .3f + .55f * (float)clamp(sn);
    const float inverse_glow_radius = 1.0f / glow_radius;
    for (int y = 4; y <= 28; ++y) for (int x = 136; x <= 164; ++x) {
        const int dx = x - 150, dy = y - 16;
        const float squared = (float)(dx * dx + dy * dy);
        if (squared < glow_radius * glow_radius) {
            f.add_cell(y * W + x, beam, (1.0f - sqrtf(squared) * inverse_glow_radius) * glow_alpha);
        }
    }
    for(int y=14;y<=18;++y) for(int x=148;x<=152;++x) f.add(x,y,color(0xfffbe8),1);
    f.finish(palette,palette_rgb,sizeof(palette_rgb)/sizeof(*palette_rgb),true,grid);
    return true;
}
}
extern "C" const iscreen_scene_program_t iscreen_scene_cliff_lighthouse_night={"cliff-lighthouse-night",sizeof(State),reset,render};
