/* Native Studio landscape ports. Immutable art only is baked; all motion is
 * live. Caller-owned bounded state, C++11, no heap allocation. MIT License
 * @copyright Copyright (c) 2026 ASCII Magic (ascii-magic.com)
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED
 * "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
 * LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
 * WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */
#include "pilot-scene-native.h"
namespace {
using namespace pilot;
constexpr double PI = 3.14159265358979323846;
float nf(float x, float y, int seed = 0) { return noise_fast(x, y, seed); }
struct Random {
  uint32_t a;
  double next() {
    a += 0x6d2b79f5u;
    uint32_t t = (a ^ (a >> 15)) * (a | 1u);
    t ^= t + (t ^ (t >> 7)) * (t | 61u);
    return double(t ^ (t >> 14)) / 4294967296.0;
  }
};
struct Painted {
  Painting f;
  uint8_t mask[N];
  int8_t adj[N];
  void begin() {
    f.begin();
    memset(adj, 0, sizeof adj);
  }
  void add(double xx, double yy, Color c, float a, int only = 0, int lv = 0,
           bool hut = false) {
    int x = roundjs(xx), y = roundjs(yy);
    if (x < 0 || y < 0 || x >= W || y >= H)
      return;
    int i = y * W + x;
    if ((only && mask[i] != only) || (!only && hut && mask[i] == 4))
      return;
    f.add_cell(i, c, a);
    if (lv)
      adj[i] = lv;
  }
  void finish(const float *pal, const uint32_t *packed, int count, int minimum,
              uint8_t *grid) {
    if (f.first_frame) {
      for (int j = 0; j < count; ++j)
        f.palette_luma[j] = float((.2126 * pal[j * 3] + .7152 * pal[j * 3 + 1] +
                                  .0722 * pal[j * 3 + 2]) / 255);
    }
    // Visit dirty cells in source order to preserve the first-use palette
    // cache. A clean cell keeps its existing swatch and histogram count.
    const auto encode = [&](int i, const float *src) {
      float r = src[i * 3], g = src[i * 3 + 1], b = src[i * 3 + 2];
      int key = ((int(r) >> 3) << 10) | ((int(g) >> 3) << 5) | (int(b) >> 3),
          k = f.nearest[key];
      if (k == 255) {
        double best = 1e30;
        for (int j = 0; j < count; ++j) {
          double dr = pal[j * 3] - double(r), dg = pal[j * 3 + 1] - double(g),
                 db = pal[j * 3 + 2] - double(b),
                 d = dr * dr * .3 + dg * dg * .59 + db * db * .11;
          if (d < best) {
            best = d;
            k = j;
          }
        }
        f.nearest[key] = k;
      }
      const float y = (.2126f * r + .7152f * g + .0722f * b) * (1.f / 255.f);
      const float shifted = 5.5f + (y - f.palette_luma[k]) * 12.f;
      const float rounded = floorf(shifted);
      const float fraction = shifted - rounded;
      int lv;
      // Keep the original double rounding at the brightness and ink boundaries.
      if (fabsf(y - .86f) < 1e-6f || fraction < 1e-5f || fraction > 1.f - 1e-5f) {
        const double precise_y = (.2126 * r + .7152 * g + .0722 * b) / 255;
        const double lum = (.2126 * pal[k * 3] + .7152 * pal[k * 3 + 1] +
                            .0722 * pal[k * 3 + 2]) / 255;
        lv = precise_y > .86 ? 7 : int(clamp(roundjs(5 + (precise_y - lum) * 12) + adj[i], minimum, 6));
      } else {
        const int ink = int(rounded) + adj[i];
        lv = y > .86f ? 7 : ink < minimum ? minimum : ink > 6 ? 6 : ink;
      }
      const unsigned swatch = unsigned(k) * 8U + unsigned(lv);
      if (!f.first_frame) {
        const unsigned previous = f.cell_palette_level[i];
        if (previous == swatch)
          return;
        --f.palette_counts[previous];
      }
      f.cell_palette_level[i] = uint16_t(swatch);
      ++f.palette_counts[swatch];
    };
    for (int word = 0; word < N / 32; ++word) {
      const uint32_t active = f.touched[word];
      uint32_t dirty = f.first_frame ? UINT32_MAX : f.previous[word] | active;
      f.previous[word] = active;
      while (dirty) {
        const int bit = __builtin_ctz(dirty);
        const float *src = (active & (UINT32_C(1) << bit)) ? f.rgb : f.background;
        encode(word * 32 + bit, src);
        dirty &= dirty - 1U;
      }
    }
    f.first_frame = false;
    static const float ink[] = {.135f, .257f, .378f, .51f,
                                .635f, .757f, .878f, 1};
    static const iscreen_scene_tone_t tone = {W, H, true, 0, 0, 0, .82f, 0, 0};
    iscreen_scene_halftone_palette(f.cell_palette_level, &tone, packed, count,
                                   ink, f.palette_counts, grid);
  }
};
namespace lantern {
#include "river-lantern-festival.inc"
struct Lantern {
  double x0, P, ph, size, drift, sway;
};
struct Float {
  double y, ph, sp;
};
struct State : Painted {
  Lantern lanterns[27];
  Float floats[8];
};
double deck(double x) { return 66 - 22 * sin(PI * clamp((x - 14) / 164)); }
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
  s.f.reset_layer(base_layer_deflate, sizeof base_layer_deflate, s.mask);
  Random r = {77};
  for (int i = 0; i < 26; ++i) {
    Lantern &l = s.lanterns[i];
    l.x0 = 30 + r.next() * 132;
    l.P = 24 + r.next() * 14;
    l.ph = r.next() * 40;
    l.size = 2.2 + r.next() * 2.2;
    l.drift = 8 + r.next() * 14;
    l.sway = r.next() * 6;
  }
  s.lanterns[26] = {98, 30, 21, 5.5, 6, 1};
  for (auto &a : s.floats) {
    a.y = 76 + r.next() * 30;
    a.ph = r.next() * 400;
    a.sp = 1.2 + r.next() * 1.5;
  }
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  if (!s.f.valid_background)
    return false;
  double t = us / 1e6;
  s.begin();
  for (int y = 61; y < H; ++y) {
    if (sin((30.0 / (y - 57) - t * .4) * 6.28) < .85)
      continue;
    for (int x = 0; x < W; ++x) {
      const int cell = y * W + x;
      if (s.mask[cell] == 3 && nf(x / 7.f + y * 3, 1, 8) > .5f) {
        s.f.add_cell(cell, color(0x3e4e7c), .5f);
        s.adj[cell] = 1;
      }
    }
  }
  for (int i = 0; i < 2; ++i) {
    double sp = i ? 1.8 : 2.4, off = i ? 70 : 0,
           u = fmod(t * sp + off, 170) / 170;
    int x = roundjs(i ? lerp(180, 10, u) : lerp(10, 180, u)),
        top = roundjs(deck(x)) - 1;
    bool step = sin(t * 6 + off) > 0;
    for (int y = top - 6; y <= top - 1; ++y) {
      s.add(x, y, color(0x0a0a18), 1);
      s.add(x + 1, y, color(0x0a0a18), 1);
    }
    s.add(x + (step ? -1 : 0), top, color(0x0a0a18), 1);
    s.add(x + (step ? 2 : 1), top, color(0x0a0a18), 1);
    s.add(x, top - 7, color(0x0a0a18), 1);
    s.add(x + 1, top - 7, color(0x0a0a18), 1);
  }
  for (auto &a : s.floats) {
    double x = fmod(t * a.sp + a.ph, W + 20) - 10, sc = 1 + (a.y - 60) / 30;
    s.add(x, a.y, color(0xffc060), 1, 3);
    if (sc > 1.6)
      s.add(x + 1, a.y, color(0xf89a40), 1, 3);
    s.add(x, a.y + 1, color(0xa85a44), .6f, 3);
  }
  for (int n = 0; n < 27; ++n) {
    auto &l = s.lanterns[n];
    double a = fmod(t + l.ph, l.P) / l.P, start = deck(l.x0) - 9,
           y = start - a * (start + 16),
           x = l.x0 + a * l.drift + sin(a * 6 + l.ph) * l.sway,
           size = l.size * (1 - a * .62),
           fade = clamp(a * 25) * clamp((1 - a) * 6);
    if (fade <= 0)
      continue;
    int w = int(fmax(1, roundjs(size))), h = int(fmax(1, roundjs(size * 1.3)));
    float hr = size * 2.4;
    const int top = int(fmax(0, floor(y - hr)));
    const int bottom = int(fmin(H - 1, floor(y + hr)));
    const int left = int(fmax(0, floor(x - hr)));
    const int right = int(fmin(W - 1, floor(x + hr)));
    for (int yy = top; yy <= bottom; ++yy) {
      const float dy = yy - float(y);
      for (int xx = left; xx <= right; ++xx) {
        const int cell = yy * W + xx;
        if (s.mask[cell] != 1)
          continue;
        const float d = hypotf(xx - float(x), dy);
        if (d < hr)
          s.f.add_cell(cell, color(0xc87870), float((1 - d / hr) * .45f * fade));
      }
    }
    for (int j = 0; j < h; ++j)
      for (int i = 0; i < w; ++i) {
        double v = j / double(h > 1 ? h - 1 : 1);
        bool edge = (i == 0 || i == w - 1) && w > 2;
        uint32_t c = n == 26  ? (edge      ? 0xffc060
                                 : v > .55 ? 0xfff6dc
                                           : 0xffe4a0)
                     : edge   ? 0xc04a20
                     : v > .6 ? 0xffc060
                              : 0xf89a40;
        s.add(roundjs(x - w / 2.0 + i), roundjs(y - h / 2.0 + j), color(c),
              fade, 0, 1);
      }
    double ry = 60 + (60 - y) * .8;
    if (ry < H - 1)
      for (int k = 0; k < fmax(2, size * 2); ++k)
        s.add(x, ry + k, color(0xa85a44), fade * .6 * (1 - k / (size * 2 + 2)),
              3);
  }
  s.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 2,
           grid);
  return true;
}
} // namespace lantern
namespace village {
#include "stilt-village-sunset.inc"
void reset(void *p) {
  Painted &s = *static_cast<Painted *>(p);
  s.f.reset_background(base_rgb_asset, sizeof base_rgb_asset, base_rgb_layout);
  s.f.reset_layer(base_layer_deflate, sizeof base_layer_deflate, s.mask);
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  Painted &s = *static_cast<Painted *>(p);
  if (!s.f.valid_background)
    return false;
  double t = us / 1e6;
  s.begin();
  const double clouds[][6] = {{.15, 70, 14, 1.2, 0, .5},
                              {.7, 90, 24, 1.6, 1, .8},
                              {.45, 60, 36, 1, 2, .65},
                              {.95, 50, 8, .9, 0, .4}};
  const uint32_t cc[] = {0x8e4466, 0xac5468, 0xcc726c};
  for (auto &c : clouds) {
    double L = c[1], cy = c[2], th = c[3], span = W + L * 2,
           cx = fmod(fmod(c[0] * W - t * c[5], span) + span, span) - L;
    const int top = int(fmax(0, floor(cy - th * 3)));
    const int bottom = int(fmin(H - 1, floor(cy + th * 3)));
    const int left = int(fmax(0, floor(cx - L / 2)));
    const int right = int(fmin(W, ceil(cx + L / 2)));
    const Color cloud = color(cc[int(c[4])]);
    // Each cloud writes each cell once. Compute its column terms only once.
    for (int x = left; x < right; ++x) {
      const float along = 1 - fabsf((x - cx) / (L / 2));
      const float wob = sinf(x * .12f + cy) * th;
      const double strength = clamp(along * 2.5);
      const double width = th * 1.4 * (.4 + along);
      for (int y = top; y <= bottom; ++y) {
        const int cell = y * W + x;
        if (s.mask[cell] != 1)
          continue;
        const float a = strength * clamp(1 - fabs(y - cy - wob) / width);
        if (a > .05f)
          s.f.add_cell(cell, cloud, a * .85f);
      }
    }
  }
  for (int y = 61; y < H; ++y) {
    double ph = 40.0 / (y - 56) - t * .5;
    if (sin(ph * 6.28 + nf(0, y, 2) * 2) < .82)
      continue;
    for (int x = 0; x < W; ++x)
      if (nf(x / 9.f + y, t * .4f, 6) >= .45f)
        s.add(x, y, color(0x6e3854), .4f, 3, -1);
  }
  const double boats[][4] = {{40, 92, 1, 0}, {60, 72, .55, 22}};
  for (auto &b : boats) {
    double by = b[1], sc = b[2], off = b[3],
           bx = lerp(W + 30, 60, fmod(t + off, b[0]) / b[0]);
    int L = roundjs(22 * sc);
    for (int k = 1; k < 30 * sc; ++k) {
      int wy = roundjs(by + 1 + k * .12 * sc * 3);
      if (wy >= H)
        break;
      s.add(bx + L / 2.0 + k * 1.6, wy - roundjs(k * .25 * sc), color(0x944a5c),
            .6 * (1 - k / (30 * sc)), 3, 1);
      s.add(bx + L / 2.0 + k * 1.6, by + 1 + roundjs(k * .12 * sc),
            color(0x6e3854), .5 * (1 - k / (30 * sc)), 3);
    }
    for (int x = 0; x < L; ++x) {
      double q = (x - L / 2.0) / (L / 2.0);
      int curve = roundjs(q * q * 2 * sc);
      for (int y = by - roundjs(2 * sc) + curve; y <= by; ++y)
        s.add(bx + x, y, color(0x1a0c16), 1, 0, 0, true);
    }
    double rx = bx + L - 4 * sc;
    int h = roundjs(9 * sc);
    for (int y = by - h; y < by - 1; ++y)
      s.add(rx, y, color(0x1a0c16), 1, 0, 0, true);
    s.add(rx, by - h - 1, color(0x1a0c16), 1, 0, 0, true);
    s.add(rx + 1, by - h, color(0x1a0c16), 1, 0, 0, true);
    s.add(rx - 1, by - h, color(0x1a0c16), 1, 0, 0, true);
    double sw = sin(t * 1.6 + off) * .5;
    for (int j = 0; j < 14 * sc; ++j)
      s.add(rx + 1 + j * (.5 + sw * .3), by - h + 2 + j, color(0x1a0c16), 1, 0,
            0, true);
    for (int y = by - roundjs(4 * sc); y < by - 1; ++y)
      s.add(bx + 5 * sc, y, color(0x1a0c16), 1, 0, 0, true);
  }
  const int chimneys[][2] = {{20, 46}, {56, 49}};
  for (auto &c : chimneys)
    for (int k = 0; k < 16; ++k) {
      double a = fmod(t * .5 + k / 16.0, 1), y = c[1] - a * 30,
             x = c[0] + a * a * 18 + sin(a * 6 + t * .7) * 1.5;
      float r = 1 + a * 3.5, al = (1 - a) * .55;
      for (int yy = floor(y - r); yy <= y + r; ++yy)
        for (int xx = floor(x - r); xx <= x + r; ++xx) {
          float d = hypotf(xx - float(x), yy - float(y));
          if (d < r)
            s.add(xx, yy, color(a < .4 ? 0x9a7a8e : 0xb494a0),
                  al * clamp(r - d), 1);
        }
    }
  const double birds[][3] = {{0, 0, 0},    {-4, -2, 1},  {-4, 2, 2},
                             {-8, -4, .5}, {-8, 4, 1.5}, {-12, 6, 2.5}};
  double bt = fmod(t, 24) / 24, fx = lerp(-20, W + 30, bt),
         fy = 18 + sin(bt * 5) * 3;
  for (auto &b : birds) {
    int x = roundjs(fx + b[0]), y = roundjs(fy + b[1]);
    bool up = sin(t * 8 + b[2]) > 0;
    s.add(x, y, color(0x1a0c16), 1, 1);
    s.add(x - 1, y + (up ? -1 : 0), color(0x1a0c16), 1, 1);
    s.add(x + 1, y + (up ? -1 : 0), color(0x1a0c16), 1, 1);
  }
  s.finish(palette, palette_rgb, sizeof palette_rgb / sizeof *palette_rgb, 2,
           grid);
  return true;
}
} // namespace village
namespace wall {
#include "great-wall-sunset.inc"
// Scene-local specialization: integral coordinates and sparse swatch updates.
struct State : Painted {
  void add(int x,int y,Color c,float a,int only=0) {
    if(x<0||y<0||x>=W||y>=H) return;
    int i=y*W+x;if(only&&mask[i]!=only)return;f.add_cell(i,c,a);
  }
  void finish(uint8_t *grid) {
    constexpr int count=sizeof palette_rgb/sizeof *palette_rgb;
    for(int word=0;word<N/32;++word){
      uint32_t active=f.touched[word], dirty=f.first_frame?UINT32_MAX:(active|f.previous[word]);
      f.previous[word]=active;
      while(dirty){int bit=__builtin_ctz(dirty),i=word*32+bit;dirty&=dirty-1;
        const float *rgb=(active&(1u<<bit))?f.rgb:f.background;
        float r=rgb[i*3],g=rgb[i*3+1],b=rgb[i*3+2];
        int key=((int(r)>>3)<<10)|((int(g)>>3)<<5)|(int(b)>>3),k=f.nearest[key];
        if(k==255){float best=1e30f;for(int j=0;j<count;++j){
          float dr=palette[j*3]-r,dg=palette[j*3+1]-g,db=palette[j*3+2]-b;
          float d=dr*dr*.3f+dg*dg*.59f+db*db*.11f;if(d<best){best=d;k=j;}}
          f.nearest[key]=k;
        }
        float lum=(.2126f*r+.7152f*g+.0722f*b)*(1.f/255.f);
        float pl=(.2126f*palette[k*3]+.7152f*palette[k*3+1]+.0722f*palette[k*3+2])*(1.f/255.f);
        int lv=lum>.86f?7:int(floorf(5.5f+(lum-pl)*12.f));lv=lv<3?3:lv>7?7:lv;
        if(lum<=.86f&&lv>6)lv=6;
        unsigned sw=k*8+lv;
        if(!f.first_frame){unsigned prev=f.cell_palette_level[i];if(prev==sw)continue;--f.palette_counts[prev];}
        f.cell_palette_level[i]=sw;++f.palette_counts[sw];
      }
    }
    f.first_frame=false;
    static const float ink[]={.135f,.257f,.378f,.51f,.635f,.757f,.878f,1};
    static const iscreen_scene_tone_t tone={W,H,true,0,0,0,.82f,0,0};
    iscreen_scene_halftone_palette(f.cell_palette_level,&tone,palette_rgb,count,ink,f.palette_counts,grid);
  }
};
void reset(void *p) {
  State &s = *static_cast<State *>(p);
  s.f.reset_background_compact(base_rgb_asset, sizeof base_rgb_asset, s.mask);
  if(!s.f.valid_background)return;
  s.f.begin();
  double sx = .835 * W, sy = .42 * H;
  for (int y = floor(sy - 22); y < sy + 22; ++y)
    for (int x = floor(sx - 30); x < sx + 30; ++x) {
      float d = hypotf(x - float(sx), y - float(sy));
      if (d < 9.5f)
        s.add(x, y, color(d < 7.5f ? 0xfff6cc : 0xffe39a), 1, 1);
      else
        s.add(x, y, color(0xffc46a), clamp(1 - (d - 9.5) / 20) * .45, 1);
    }
  for(int i=0;i<N;++i)if(s.f.touched[i/32]&(1u<<(i%32)))
    memcpy(s.f.background+i*3,s.f.rgb+i*3,3*sizeof(float));
  s.f.reset_palette();
}
bool render(void *p, uint32_t us, uint8_t *grid) {
  if (!p || !grid)
    return false;
  State &s = *static_cast<State *>(p);
  if (!s.f.valid_background)
    return false;
  double t = us / 1e6;
  s.f.begin();
  const float clouds[][6] = {
      {.2, .42, .21, 2.2, 0, .6},  {.78, .5, .11, 1.1, 1, .7},
      {.82, .28, .17, 1.3, 2, .8}, {.4, .3, .26, 1, 0, .5},
      {.95, .22, .45, .9, 1, .9},  {.1, .25f, .3, .8, 2, .6}};
  const uint32_t cc[] = {0xe9735a, 0xd65e55, 0xffd7a0};
  for (auto &c : clouds) {
    float cx = fmodf(fmodf(c[0] * W - float(t) * c[5] * 1.6f, W * 1.5f) + W * 1.5f,
                     W * 1.5f) -
                W * .25f,
           cy = c[2] * H, L = c[1] * W, th = c[3];
    for (int x = fmaxf(0.f,floorf(cx - L / 2.f)); x < fminf(W,cx + L / 2.f); ++x) {
      float along = 1 - fabsf((x - cx) / (L / 2.f));
      float wob = sinf(x * .11f + c[2] * 40.f) * th;
      for (int y = floorf(cy - th * 3); y <= cy + th * 3; ++y) {
        if(y<0||y>=H||s.mask[y*W+x]!=1)continue;
        float a = fminf(1.f,fmaxf(0.f,along * 2)) *
                  fminf(1.f,fmaxf(0.f,1.f - fabsf(y - cy - wob) / (th * 1.6f * (.4f + along))));
        if (a > .05f)
          s.add(x, y, color(cc[int(c[4])]), a * .9f, 1);
      }
    }
  }
  for (int k = 1; k < 4; ++k)
    for (int x = 0; x < W; ++x) {
      int y0 = floor(ridge_crest[k * W + x]);
      for (int y = y0 - 2; y < y0 + 6; ++y) {
        if(y<0||y>=H||s.mask[y*W+x]!=2)continue;
        float n = fbm3_fast(x / 22.f - float(t) * .12f * k, y / 4.f + k * 7, k),
              a = fminf(1.f,fmaxf(0.f,(n - .48f) * 2.2f)) * .45f * (1 - fabsf(y - y0 - 1) / 6);
        if (a > .02f)
          s.add(x, y, color(0xe0a0a8), a, 2);
      }
    }
  const int windows[][2] = {{57, 65}, {60, 65}, {64, 65}, {51, 53}, {58, 53}};
  for (int i = 0; i < 5; ++i) {
    double f = .55 + .45 * sin(t * (3 + i) + i * 2.1) * sin(t * 1.3 + i);
    Color c = mix(color(0x2a1d28), color(0xffd27a), clamp(.55 + f * .45));
    for (int y = windows[i][1]; y < windows[i][1] + 3; ++y)
      for (int x = windows[i][0]; x < windows[i][0] + 2; ++x)
        s.add(x, y, c, 1);
  }
  double bt = fmod(t, 18) / 18, fx = lerp(W + 10, -40, bt),
         fy = .2 * H + sin(bt * 6) * 4;
  for (int i = 0; i < 7; ++i) {
    double ph = i * .7;
    int x = roundjs(fx + (i % 4) * 5 + (i > 3 ? 2 : 0)),
        y = roundjs(fy + (i / 2) * 2 + i % 2 + sin(t * 2 + ph));
    bool up = sin(t * 9 + ph) > 0;
    s.add(x, y, color(0x2a1d28), 1, 1);
    s.add(x - 1, y + (up ? -1 : 0), color(0x2a1d28), 1, 1);
    s.add(x + 1, y + (up ? -1 : 0), color(0x2a1d28), 1, 1);
  }
  s.finish(grid);
  return true;
}
} // namespace wall
} // namespace
extern "C" {
extern const iscreen_scene_program_t iscreen_scene_river_lantern_festival = {
    "river-lantern-festival", sizeof(lantern::State), lantern::reset,
    lantern::render};
extern const iscreen_scene_program_t iscreen_scene_stilt_village_sunset = {
    "stilt-village-sunset", sizeof(Painted), village::reset, village::render};
extern const iscreen_scene_program_t iscreen_scene_great_wall_sunset = {
    "great-wall-sunset", sizeof(wall::State), wall::reset, wall::render};
}
