/* Fixed-grid port of ASCII Magic canvas.js (MIT, see source/host/ascii_magic/LICENSE). */
#include "iscreen_scene.h"

#include <math.h>
#include <string.h>

#define BINS 512U
#define PALETTE_CACHE 128U
#define NO_COLOR UINT32_C(0xffffffff)

typedef struct {
    unsigned int first, next, nearest;
    float fraction;
} sample_axis_t;

typedef struct {
    uint32_t rgb;
    uint16_t color;
} color_cache_t;

/* One scene worker owns this scratch space. Nothing here is needed by DMA. */
static struct {
    iscreen_scene_tone_t tone;
    sample_axis_t x[ISCREEN_SCENE_GRID], y[ISCREEN_SCENE_GRID];
    color_cache_t palette[PALETTE_CACHE];
    float swatch_value[ISCREEN_SCENE_PALETTE_COLORS * 8U];
    uint16_t swatch_color[ISCREEN_SCENE_PALETTE_COLORS];
    uint16_t hist[BINS];
    uint8_t diameters[4];
    float threshold[16][4];
    float saturation;
} scratch;

static float clampf(float x, float max)
{
    return x < 0.0f ? 0.0f : x > max ? max : x;
}

static float value(const iscreen_scene_cell_t *cell)
{
    const uint32_t rgb = cell->rgb;
    if (rgb == ISCREEN_SCENE_EMPTY) return 0.0f;
    const float lum = 0.2126f * (float)((rgb >> 16) & 255U) +
                      0.7152f * (float)((rgb >> 8) & 255U) +
                      0.0722f * (float)(rgb & 255U);
    return (lum * (1.0f / 255.0f)) * cell->ink;
}

static sample_axis_t axis(float position, unsigned int extent)
{
    const float max = (float)(extent - 1U);
    position = clampf(position, max);
    const unsigned int first = (unsigned int)position;
    return (sample_axis_t){first, first + (first + 1U < extent),
                           (unsigned int)(position + 0.5f), position - (float)first};
}

static void prepare(const iscreen_scene_tone_t *tone)
{
    const iscreen_scene_tone_t *cached = &scratch.tone;
    if (cached->cols == tone->cols && cached->rows == tone->rows && cached->square == tone->square &&
        cached->size == tone->size && cached->gamma == tone->gamma && cached->curve == tone->curve &&
        cached->saturation == tone->saturation) return;
    scratch.tone = *tone;
    const float aspect = tone->square ? 1.0f : 1.0f / 0.602f;
    const float rows = (float)tone->rows * aspect;
    const float cw = 466.0f / fminf((float)tone->cols, rows), ch = cw * aspect;
    const float x = (466.0f - cw * (float)tone->cols) * 0.5f;
    const float y = (466.0f - ch * (float)tone->rows) * 0.5f;
    const float spacing = 466.0f / (float)ISCREEN_SCENE_GRID;
    const float size = tone->size > 0.0f ? tone->size : 0.51f;
    const float curve = tone->curve > 0.0f ? tone->curve : 1.1f;
    const float gamma = curve * fmaxf(1.0f, tone->gamma / 0.35f);
    static const float scales[] = {0.20f, 0.50f, 0.85f, 1.32f};
    for (unsigned int i = 0; i < ISCREEN_SCENE_GRID; ++i) {
        const float p = ((float)i + 0.5f) * spacing;
        scratch.x[i] = axis((p - x) / cw - 0.5f, tone->cols);
        scratch.y[i] = axis((p - y) / ch - 0.5f, tone->rows);
    }
    for (unsigned int level = 0; level < 4U; ++level) {
        const float diameter = fminf(cw, ch) * (size / 0.85f) * scales[level];
        scratch.diameters[level] = diameter < 0.6f ? 0U :
            (uint8_t)fminf(63.0f, fmaxf(1.0f, floorf(diameter + 0.5f)));
        for (unsigned int i = 0; i < 16U; ++i) {
            const float limit = ((float)level - 0.5f + ((float)i + 0.5f) / 16.0f) * 0.25f;
            scratch.threshold[i][level] = limit < 0.0f ? -1.0f : powf(limit, 1.0f / gamma);
        }
    }
    scratch.saturation = tone->saturation < 0.0f ? 0.85f : tone->saturation;
    for (unsigned int i = 0; i < PALETTE_CACHE; ++i) scratch.palette[i].rgb = NO_COLOR;
}

static uint16_t brighten(uint32_t rgb)
{
    const unsigned int hash = ((rgb ^ (rgb >> 8) ^ (rgb >> 16)) * UINT32_C(2654435761)) >> 25;
    color_cache_t *entry = &scratch.palette[hash];
    if (entry->rgb == rgb) return entry->color;
    const unsigned int r = (rgb >> 16) & 255U, g = (rgb >> 8) & 255U, b = rgb & 255U;
    const unsigned int max_rg = r > g ? r : g;
    const unsigned int max = max_rg > b ? max_rg : b;
    const float k = scratch.saturation;
    const float factor = (255.0f / (float)(max ? max : 1U)) * k + (1.0f - k);
    const unsigned int red = (unsigned int)(fminf(255.0f, (float)r * factor) + 0.5f);
    const unsigned int green = (unsigned int)(fminf(255.0f, (float)g * factor) + 0.5f);
    const unsigned int blue = (unsigned int)(fminf(255.0f, (float)b * factor) + 0.5f);
    entry->rgb = rgb;
    entry->color = (uint16_t)(((red & 0xf8U) << 8) | ((green & 0xfcU) << 3) | (blue >> 3));
    return entry->color;
}

static float percentile(float maximum, float target)
{
    unsigned int count = 0;
    for (unsigned int i = 0; i < BINS; ++i) {
        count += scratch.hist[i];
        if ((float)count >= target) return ((float)i + 0.5f) * (1.0f / BINS) * maximum;
    }
    return maximum;
}

static bool begin_frame(const iscreen_scene_tone_t *tone, uint8_t *grid)
{
    memset(grid, 0, ISCREEN_SCENE_BYTES);
    if (!tone->cols || !tone->rows || tone->cols > UINT16_MAX / tone->rows) return false;
    prepare(tone);
    memset(scratch.hist, 0, sizeof(scratch.hist));
    return true;
}

static inline void draw_grid(const iscreen_scene_cell_t *cells, const uint16_t *swatches,
                             const iscreen_scene_tone_t *tone, float maximum,
                             unsigned int visible, uint8_t *grid)
{
    static const uint8_t bayer[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    const float lo = percentile(maximum, (tone->lo > 0.0f ? tone->lo : 0.04f) * (float)visible);
    const float hi = percentile(maximum, (tone->hi > 0.0f ? tone->hi : 0.985f) * (float)visible);
    const float normalize = 1.0f / fmaxf(0.0001f, hi - lo);
    const unsigned int cols = tone->cols;
    for (unsigned int y = 0; y < ISCREEN_SCENE_GRID; ++y) {
        const sample_axis_t sy = scratch.y[y];
        const unsigned int a = sy.first * cols, b = sy.next * cols, near = sy.nearest * cols;
        const float up = 1.0f - sy.fraction;
        const int cy = (int)(2U * y + 1U) - (int)ISCREEN_SCENE_GRID;
        for (unsigned int x = 0; x < ISCREEN_SCENE_GRID; ++x) {
            const int cx = (int)(2U * x + 1U) - (int)ISCREEN_SCENE_GRID;
            if (cx * cx + cy * cy > (int)(ISCREEN_SCENE_GRID * ISCREEN_SCENE_GRID)) continue;
            const sample_axis_t sx = scratch.x[x];
            uint32_t rgb = ISCREEN_SCENE_EMPTY;
            float a0, a1, b0, b1;
            if (swatches) {
                a0 = scratch.swatch_value[swatches[a + sx.first]];
                a1 = scratch.swatch_value[swatches[a + sx.next]];
                b0 = scratch.swatch_value[swatches[b + sx.first]];
                b1 = scratch.swatch_value[swatches[b + sx.next]];
            } else {
                rgb = cells[near + sx.nearest].rgb;
                if (rgb == ISCREEN_SCENE_EMPTY) rgb = cells[a + sx.first].rgb;
                if (rgb == ISCREEN_SCENE_EMPTY) continue;
                a0 = value(&cells[a + sx.first]);
                a1 = value(&cells[a + sx.next]);
                b0 = value(&cells[b + sx.first]);
                b1 = value(&cells[b + sx.next]);
            }
            const float left = 1.0f - sx.fraction;
            const float v = (a0 * left + a1 * sx.fraction) * up +
                            (b0 * left + b1 * sx.fraction) * sy.fraction;
            const float t = clampf((v - lo) * normalize, 1.0f);
            const float *threshold = scratch.threshold[bayer[(y & 3U) * 4U + (x & 3U)]];
            unsigned int level = 4U;
            while (level && t <= threshold[level - 1U]) --level;
            if (!level || !scratch.diameters[level - 1U]) continue;
            uint8_t *out = grid + (y * ISCREEN_SCENE_GRID + x) * 3U;
            const uint16_t color = swatches ? scratch.swatch_color[swatches[near + sx.nearest] / 8U] : brighten(rgb);
            out[0] = scratch.diameters[level - 1U];
            out[1] = (uint8_t)color;
            out[2] = (uint8_t)(color >> 8);
        }
    }
}

static void add_to_histogram(float brightness, float scale, unsigned int count)
{
    const unsigned int bin = (unsigned int)(brightness * scale);
    scratch.hist[bin < BINS ? bin : BINS - 1U] += (uint16_t)count;
}

void iscreen_scene_halftone(const iscreen_scene_cell_t *cells, const iscreen_scene_tone_t *tone,
                            uint8_t *grid)
{
    if (!begin_frame(tone, grid)) return;
    const unsigned int count = tone->cols * tone->rows;
    float maximum = 0.0f;
    for (unsigned int i = 0; i < count; ++i) {
        const float v = value(&cells[i]);
        if (v > maximum) maximum = v;
    }
    if (maximum == 0.0f) return;
    const float scale = (float)BINS / maximum;
    unsigned int visible = 0;
    for (unsigned int i = 0; i < count; ++i) {
        if (cells[i].rgb == ISCREEN_SCENE_EMPTY) continue;
        add_to_histogram(value(&cells[i]), scale, 1U);
        ++visible;
    }
    draw_grid(cells, NULL, tone, maximum, visible, grid);
}

void iscreen_scene_halftone_palette(const uint16_t *swatches, const iscreen_scene_tone_t *tone,
                                    const uint32_t *palette, size_t colors, const float ink[8],
                                    const uint16_t *counts, uint8_t *grid)
{
    if (!begin_frame(tone, grid) || colors > ISCREEN_SCENE_PALETTE_COLORS) return;
    float maximum = 0.0f;
    for (size_t i = 0; i < colors * 8U; ++i) {
        if (!counts[i]) continue;
        const iscreen_scene_cell_t swatch = {palette[i / 8U], ink[i % 8U]};
        const float v = value(&swatch);
        scratch.swatch_value[i] = v;
        if (v > maximum) maximum = v;
    }
    if (maximum == 0.0f) return;
    const float scale = (float)BINS / maximum;
    unsigned int visible = 0;
    for (size_t i = 0; i < colors * 8U; ++i) {
        if (!counts[i]) continue;
        add_to_histogram(scratch.swatch_value[i], scale, counts[i]);
        visible += counts[i];
    }
    for (size_t i = 0; i < colors; ++i) scratch.swatch_color[i] = brighten(palette[i]);
    draw_grid(NULL, swatches, tone, maximum, visible, grid);
}

#include "glyph_ink.inc"

float iscreen_scene_ink(uint32_t glyph)
{
    if (glyph >= 0x2800U && glyph <= 0x28ffU) {
        return __builtin_popcount(glyph - 0x2800U) * .07f;
    }
    unsigned int low = 0, high = sizeof(glyph_ink) / sizeof(glyph_ink[0]);
    while (low < high) {
        const unsigned int middle = (low + high) / 2U;
        if (glyph_ink[middle].glyph < glyph) low = middle + 1U;
        else high = middle;
    }
    return low < sizeof(glyph_ink) / sizeof(glyph_ink[0]) && glyph_ink[low].glyph == glyph
        ? glyph_ink[low].ink : .3f;
}
