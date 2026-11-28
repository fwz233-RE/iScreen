#ifndef ISCREEN_PILOT_SCENE_NATIVE_H
#define ISCREEN_PILOT_SCENE_NATIVE_H
#include "iscreen_scene.h"
#include "iscreen_art_format.h"
#include "asset-inflate.h"
#include <math.h>
#include <string.h>

// Native equivalents of library/lib/kit.js and scene.js used by these ports.
namespace pilot {
constexpr int W = 192, H = 108, N = W * H;
inline double clamp(double v, double a = 0, double b = 1) { return v < a ? a : v > b ? b : v; }
inline double lerp(double a, double b, double t) { return a + (b-a)*t; }
inline int roundjs(double v) { return (int)floor(v + 0.5); }
inline uint32_t noise_hash(int x, int y, int seed) {
    uint32_t h = uint32_t(x)*374761393u + uint32_t(y)*668265263u + uint32_t(seed)*2147483647u;
    h = (h ^ (h >> 13))*1274126177u;
    return h ^ (h >> 16);
}
inline double hash(int x, int y, int seed) {
    return double(noise_hash(x, y, seed)) / 4294967296.0;
}
inline double noise(double x, double y, int seed) {
    int xi = (int)floor(x), yi = (int)floor(y);
    double u=x-xi, v=y-yi; u=u*u*(3-2*u); v=v*v*(3-2*v);
    return lerp(lerp(hash(xi,yi,seed),hash(xi+1,yi,seed),u),lerp(hash(xi,yi+1,seed),hash(xi+1,yi+1,seed),u),v);
}
inline double fbm(double x, double y, int oct, int seed) {
    double v=0, amp=0.5, norm=0;
    for(int i=0;i<oct;++i) { v+=amp*noise(x,y,seed+i*17); norm+=amp; amp*=0.5; x*=2; y*=2; }
    return v/norm;
}
// The Cortex-M33 FPU accelerates float; keep the per-cell noise math there.
inline float noise_fast(float x, float y, int seed) {
    const int xi = (int)x - (x < (int)x), yi = (int)y - (y < (int)y);
    float u = x - xi, v = y - yi;
    u *= u * (3.0f - 2.0f * u);
    v *= v * (3.0f - 2.0f * v);
    constexpr float scale = 1.0f / 4294967296.0f;
    const float a = (float)noise_hash(xi, yi, seed) * scale;
    const float b = (float)noise_hash(xi + 1, yi, seed) * scale;
    const float c = (float)noise_hash(xi, yi + 1, seed) * scale;
    const float d = (float)noise_hash(xi + 1, yi + 1, seed) * scale;
    const float top = a + (b - a) * u, bottom = c + (d - c) * u;
    return top + (bottom - top) * v;
}
inline float fbm3_fast(float x, float y, int seed) {
    return (4.0f * noise_fast(x, y, seed) + 2.0f * noise_fast(2.0f * x, 2.0f * y, seed + 17) +
            noise_fast(4.0f * x, 4.0f * y, seed + 34)) * (1.0f / 7.0f);
}
struct Color { double r,g,b; };
inline Color color(uint32_t c) { return {double((c>>16)&255), double((c>>8)&255), double(c&255)}; }
inline Color mix(Color a, Color b, double t) { return {lerp(a.r,b.r,t),lerp(a.g,b.g,t),lerp(a.b,b.b,t)}; }
struct Painting {
    float rgb[N * 3];
    uint8_t nearest[32768];
    static_assert(N % 32 == 0, "Painting dirty masks require complete words");
    uint32_t touched[N / 32], previous[N / 32];
    uint16_t cell_palette_level[N];
    uint16_t palette_counts[ISCREEN_SCENE_PALETTE_COLORS * 8];
    float palette_luma[ISCREEN_SCENE_PALETTE_COLORS];
    float ink_threshold[ISCREEN_SCENE_PALETTE_COLORS][5];
    float background[N * 3];
    bool valid_background;
    bool first_frame;

    static bool unpack_background(const uint8_t *asset, size_t bytes, uint8_t *output, size_t capacity) {
        if (bytes < 2) return false;
        switch (asset[0]) {
        case 0: return iscreen_art_decompress(asset + 1, bytes - 1, output, capacity);
        case 1: case 2: case 3: case 4:
            return iscreen_scene_inflate(asset + 1, bytes - 1, output, capacity);
        default: return false;
        }
    }
    static void restore_plane(uint8_t *plane, bool horizontal) {
        for (int y = 0; y < H; ++y) {
            unsigned int difference = 0;
            for (int x = 0; x < W; ++x) {
                const int pixel = y * W + x;
                if (horizontal) difference += plane[pixel];
                else difference = plane[pixel];
                plane[pixel] = uint8_t(difference + (y ? plane[pixel - W] : 0));
            }
        }
    }
    void reset_background(const uint8_t *packed, size_t bytes, unsigned layout) {
        if (layout >= 160 && layout <= 163) {
            const unsigned int predictor = layout - 160;
            auto *scratch = reinterpret_cast<uint8_t *>(rgb);
            valid_background = bytes >= 2 && packed[0] == 1 && unpack_background(packed, bytes, scratch, 6 * N);
            if (valid_background) {
                // The integer and six fractional bits of each channel are
                // stored in two byte planes to make prediction reversible.
                for (int c = 0; c < 6; ++c) {
                    uint8_t *plane = scratch + c * N;
                    if (predictor >= 2) restore_plane(plane, predictor == 3);
                    else if (predictor == 1) {
                        for (int y = 0; y < H; ++y) {
                            for (int x = 1; x < W; ++x) {
                                const int i = y * W + x;
                                plane[i] = uint8_t(plane[i] + plane[i - 1]);
                            }
                        }
                    }
                }
                for (int i = 0; i < N; ++i) {
                    for (int c = 0; c < 3; ++c) {
                        const unsigned int q = scratch[2 * c * N + i] | (unsigned(scratch[(2 * c + 1) * N + i]) << 8);
                        background[3 * i + c] = q >= 255U * 64U ? 255.0f : (float(q) + 0.5f) * (1.0f / 64.0f);
                    }
                }
            }
            reset_palette();
            return;
        }
        // The generator stores IEEE 754 float32 in the target's little-endian order.
        static_assert(sizeof(float) == 4, "Landscape assets require float32");
        auto *dest = reinterpret_cast<uint8_t *>(background);
        auto *scratch = reinterpret_cast<uint8_t *>(rgb);
        constexpr int channels = 3 * N;
        constexpr int fractional_bytes = channels + (channels + 1) / 2;
        const bool fractional = layout == 3 || layout == 4;
        valid_background = bytes >= 2 && packed[0] <= 1 && layout <= 6 && unpack_background(packed, bytes,
            layout ? scratch : dest, fractional ? fractional_bytes : sizeof background);
        if (valid_background && fractional) {
            // Integer channels followed by packed four-bit fractions.
            for (int y = 0; y < H; ++y) {
                uint8_t integer = 0;
                for (int x = 0; x < 3 * W; ++x) {
                    const int i = y * 3 * W + x;
                    integer = layout == 3 ? scratch[i] : uint8_t(integer + scratch[i]);
                    const unsigned fraction = (scratch[channels + i / 2] >> (4 * (i & 1))) & 15U;
                    background[i] = integer == 255 ? 255.0f : integer + (fraction + 0.5f) * (1.0f / 16.0f);
                }
            }
        } else if (valid_background && layout) {
            constexpr int stride = 3 * sizeof(float);
            for (int channel = 0; channel < stride; ++channel) {
                uint8_t *plane = scratch + channel * N;
                if (layout >= 5) restore_plane(plane, layout == 6);
                for (int y = 0; y < H; ++y) {
                    uint8_t previous_byte = 0;
                    for (int x = 0; x < W; ++x) {
                        const int pixel = y * W + x;
                        const uint8_t value = layout == 2 ? uint8_t(plane[pixel] + previous_byte) : plane[pixel];
                        dest[pixel * stride + channel] = value;
                        previous_byte = value;
                    }
                }
            }
        }
        reset_palette();
    }
    void reset_layer(const uint8_t *packed, size_t bytes, uint8_t (&layer)[N]) {
        // Always decode even after RGB failure; never expose a partial mask.
        const bool decoded = iscreen_scene_inflate(packed, bytes, layer, N);
        if (!decoded) memset(layer, 0, N);
        valid_background = valid_background && decoded;
    }
    void reset_background_compact(const uint8_t *packed, size_t bytes, uint8_t *layer) {
        // The decoded block contains RGB bytes followed by the full mask.
        uint8_t *scratch = reinterpret_cast<uint8_t *>(rgb);
        valid_background = unpack_background(packed, bytes, scratch, 4 * N);
        if (valid_background) {
            // Bin midpoints preserve the original integer palette lookup.
            const auto midpoint = [](uint8_t channel) { return channel < 255 ? channel + 0.5f : 255.0f; };
            if (packed[0] < 2) {
                for (int i = 0; i < 3 * N; ++i) background[i] = midpoint(scratch[i]);
            } else {
                if (packed[0] >= 3) {
                    for (int c = 0; c < 3; ++c) restore_plane(scratch + c * N, packed[0] == 4);
                }
                for (int i = 0; i < N; ++i) {
                    const uint8_t green = scratch[i];
                    background[i * 3] = midpoint(uint8_t(green + scratch[N + i]));
                    background[i * 3 + 1] = midpoint(green);
                    background[i * 3 + 2] = midpoint(uint8_t(green + scratch[2 * N + i]));
                }
            }
            memcpy(layer, scratch + 3 * N, N);
        }
        reset_palette();
    }
    void reset_palette() {
        memset(nearest, 255, sizeof nearest);
        memset(previous, 0, sizeof previous);
        memset(palette_counts, 0, sizeof palette_counts);
        first_frame = true;
    }
    void begin() {
        memset(touched, 0, sizeof touched);
    }
    void put(double xx,double yy,Color c) {
        int x=roundjs(xx),y=roundjs(yy); if(x<0||y<0||x>=W||y>=H) return;
        const int i = y * W + x, k = i * 3;
        touched[i / 32] |= UINT32_C(1) << (i % 32);
        rgb[k] = (float)c.r; rgb[k + 1] = (float)c.g; rgb[k + 2] = (float)c.b;
    }
    void rect(double x0,double y0,double x1,double y1,Color c) {
        for(int y=(int)fmax(0,floor(y0));y<fmin(H,ceil(y1));++y)
            for(int x=(int)fmax(0,floor(x0));x<fmin(W,ceil(x1));++x) put(x,y,c);
    }
    void add_cell(int i, Color color, float alpha) {
        const int at = i * 3;
        uint32_t &word = touched[i / 32];
        const uint32_t bit = UINT32_C(1) << (i % 32);
        const float *source = word & bit ? rgb : background;
        word |= bit;
        rgb[at] = source[at] + ((float)color.r - source[at]) * alpha;
        rgb[at + 1] = source[at + 1] + ((float)color.g - source[at + 1]) * alpha;
        rgb[at + 2] = source[at + 2] + ((float)color.b - source[at + 2]) * alpha;
    }
    void add(double xx,double yy,Color c,double a,const uint8_t *layer=nullptr,int limit=255,bool exact=false) {
        int x=roundjs(xx),y=roundjs(yy); if(x<0||y<0||x>=W||y>=H||a<=0) return;
        int i=y*W+x; if(layer && (exact ? layer[i]!=limit : layer[i]>limit)) return;
        add_cell(i, c, (float)fmin(1.0, a));
    }
    void line(double x0,double y0,double x1,double y1,Color c) {
        int n=(int)fmax(1,ceil(hypot(x1-x0,y1-y0)*2));
        for(int i=0;i<=n;++i) put(lerp(x0,x1,double(i)/n),lerp(y0,y1,double(i)/n),c);
    }
    static float channel(float v) { return v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v; }
    void finish(const float *pal,const uint32_t *packed,int count,bool cliff,uint8_t *grid) {
        static const float coverage[] = {.135f, .257f, .378f, .51f, .635f, .757f, .878f, 1.0f};
        if (first_frame) {
            for (int k = 0; k < count; ++k) {
                const float lum = (.2126f * pal[k * 3] + .7152f * pal[k * 3 + 1] +
                                   .0722f * pal[k * 3 + 2]) * (1.0f / 255.0f);
                palette_luma[k] = lum;
                if (cliff) continue;
                for (int level = 3; level <= 7; ++level) {
                    const float ratio = (coverage[level] + coverage[level - 1]) * 0.5f;
                    float edge = INFINITY;
                    if (lum > 0) {
                        // Find the first representable brightness that passes
                        // the original rounded float division comparison.
                        edge = lum * ratio;
                        while (edge / lum < ratio) edge = nextafterf(edge, INFINITY);
                        for (float below = nextafterf(edge, 0.0f); below / lum >= ratio;
                             below = nextafterf(edge, 0.0f)) edge = below;
                    }
                    ink_threshold[k][level - 3] = edge;
                }
            }
        }
        const auto encode = [&](int i, const float *source) {
            const float r = channel(source[i * 3]);
            const float g = channel(source[i * 3 + 1]);
            const float b = channel(source[i * 3 + 2]);
            const int key = (((int)r >> 3) << 10) | (((int)g >> 3) << 5) | ((int)b >> 3);
            int k = nearest[key];
            if (k == 255) {
                // Preserve JavaScript's palette selection on the first use of a bin.
                double best = 1e30;
                const double rr = cliff ? r : (int)r, gg = cliff ? g : (int)g, bb = cliff ? b : (int)b;
                for (int j = 0; j < count; ++j) {
                    const double dr = pal[j * 3] - rr, dg = pal[j * 3 + 1] - gg, db = pal[j * 3 + 2] - bb;
                    const double distance = dr * dr * .3 + dg * dg * .59 + db * db * .11;
                    if (distance < best) { best = distance; k = j; }
                }
                nearest[key] = (uint8_t)k;
            }
            const float y = (.2126f * r + .7152f * g + .0722f * b) * (1.0f / 255.0f);
            const float lum = palette_luma[k];
            int level = 7;
            if (cliff && y <= .86f) {
                level = (int)fminf(6.0f, fmaxf(3.0f, floorf(5.5f + (y - lum) * 12.0f)));
            } else if (!cliff) {
                const float *edges = ink_threshold[k];
                if (y >= edges[2]) level = y >= edges[4] ? 7 : y >= edges[3] ? 6 : 5;
                else level = y >= edges[1] ? 4 : y >= edges[0] ? 3 : 2;
            }
            const unsigned int swatch = (unsigned int)k * 8U + (unsigned int)level;
            if (!first_frame) {
                const unsigned int prior = cell_palette_level[i];
                // Moving paint often changes RGB within one Halftone swatch.
                if (prior == swatch) return;
                --palette_counts[prior];
            }
            ++palette_counts[swatch];
            cell_palette_level[i] = (uint16_t)swatch;
        };
        for (int word = 0; word < N / 32; ++word) {
            const uint32_t active = touched[word];
            uint32_t dirty = first_frame ? UINT32_MAX : previous[word] | active;
            if (!dirty) continue;
            previous[word] = active;
            // Visit changed cells in the original row-major order so that the
            // first use of every nearest-color bin remains deterministic.
            while (dirty) {
                const int bit = __builtin_ctz(dirty);
                const float *source = active & (UINT32_C(1) << bit) ? rgb : background;
                encode(word * 32 + bit, source);
                dirty &= dirty - 1U;
            }
        }
        first_frame = false;
        // The fixed-grid desktop painter reads nested tone.sat. Its gamma and
        // percentile settings use defaults for both of these landscape sources.
        static const iscreen_scene_tone_t tone = {W, H, true, 0, 0, 0, .82f, 0, 0};
        iscreen_scene_halftone_palette(cell_palette_level, &tone, packed, (size_t)count, coverage, palette_counts, grid);
    }
};

// Only precise scenes that directly read a mask need this extra state.
struct MaskedPainting : Painting {
    uint8_t layer[N];
    void reset_background_mask(const uint8_t *rgb_asset, size_t rgb_bytes, unsigned layout,
                               const uint8_t *mask_asset, size_t mask_bytes) {
        reset_background(rgb_asset, rgb_bytes, layout);
        reset_layer(mask_asset, mask_bytes, layer);
    }
};
}
#endif
