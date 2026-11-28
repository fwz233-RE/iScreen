#ifndef ISCREEN_SCENE_H
#define ISCREEN_SCENE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ISCREEN_SCENE_FPS 30U
#define ISCREEN_SCENE_GRID 64U
#define ISCREEN_SCENE_BYTES (ISCREEN_SCENE_GRID * ISCREEN_SCENE_GRID * 3U)
#define ISCREEN_SCENE_FADE_FRAMES 8U

/* Source cell coverage is a fraction from 0 to 1. A zero-coverage cell still participates in
 * tone mapping unless its RGB value is ISCREEN_SCENE_EMPTY. */
#define ISCREEN_SCENE_EMPTY UINT32_C(0xffffffff)
typedef struct {
    uint32_t rgb;
    float ink;
} iscreen_scene_cell_t;

typedef struct {
    unsigned int cols;
    unsigned int rows;
    bool square;
    float size;
    float gamma;
    float curve;
    float saturation;
    float lo;
    float hi;
} iscreen_scene_tone_t;

/* Initialize once per scene using caller-owned storage of the indicated size.
 * Render receives increasing times (microseconds), starting at zero. Output
 * is packed diameter and little-endian RGB565 on a fixed 64×64 grid. */
typedef struct {
    const char *id;
    size_t state_bytes;
    void (*reset)(void *state);
    bool (*render)(void *state, uint32_t time_us, uint8_t *grid);
} iscreen_scene_program_t;

typedef struct {
    const iscreen_scene_program_t *program;
    uint32_t duration_ms;
} iscreen_scene_entry_t;

/* Convert a source-cell grid using the existing fixed Halftone configuration.
 * All numeric tone fields except saturation accept zero for the JS default.
 * Use -1.0f for the default saturation or provide a value in [0, 1]. */
void iscreen_scene_halftone(const iscreen_scene_cell_t *cells, const iscreen_scene_tone_t *tone,
                            uint8_t *grid);
/* Each source cell stores a swatch index (color * 8 + ink level). Palette
 * scenes supply the count for each swatch, with up to 64 opaque colors. */
#define ISCREEN_SCENE_PALETTE_COLORS 64U
void iscreen_scene_halftone_palette(const uint16_t *swatches, const iscreen_scene_tone_t *tone,
                                    const uint32_t *palette, size_t colors, const float ink[8],
                                    const uint16_t *counts, uint8_t *grid);
float iscreen_scene_ink(uint32_t glyph);

extern const iscreen_scene_entry_t iscreen_scenes[];
extern const size_t iscreen_scene_count;
extern const char iscreen_scene_manifest_hash[];

#ifdef __cplusplus
}
#endif
#endif
