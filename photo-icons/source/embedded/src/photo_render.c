#include "photo_render.h"
#include "photo_morph.h"

#include <math.h>
#include <string.h>

enum { ARRIVE_MS = 420, ICON_MS = 1850, MORPH_MS = 1060, EXIT_MS = 480, ONE = 256, CENTER = PHOTO_SIDE / 2 };
static const uint16_t hold_ms[PHOTO_CARD_COUNT] = {4400, 6400, 4400, 4400};
_Static_assert(sizeof(photo_morphs) / sizeof(photo_morphs[0]) == PHOTO_CARD_COUNT, "Each card needs artwork");
_Static_assert(sizeof(photo_route_t) == 12, "Unexpected route padding");

uint32_t photo_card_duration(unsigned int card)
{
    if (card >= PHOTO_CARD_COUNT) return 0;
    return ARRIVE_MS + ICON_MS + MORPH_MS + hold_ms[card] + EXIT_MS;
}

photo_pose_t photo_pose_at(unsigned int card, uint32_t elapsed_ms)
{
    if (card >= PHOTO_CARD_COUNT) return (photo_pose_t){PHOTO_EXIT, ONE};
    const uint16_t durations[] = {ARRIVE_MS, ICON_MS, MORPH_MS, hold_ms[card], EXIT_MS};
    for (unsigned int stage = PHOTO_ARRIVE; stage <= PHOTO_EXIT; ++stage) {
        if (elapsed_ms < durations[stage]) {
            unsigned int progress = (stage == PHOTO_ICON || stage == PHOTO_TEXT) ? ONE : elapsed_ms * ONE / durations[stage];
            return (photo_pose_t){stage, progress};
        }
        elapsed_ms -= durations[stage];
    }
    return (photo_pose_t){PHOTO_EXIT, ONE};
}

typedef struct {
    uint16_t *pixels;
    size_t stride;
    int cosine, sine;
} surface_t;

/* Radial antialiasing in sixteenths of a pixel, shared by icon and letter dots. */
static const uint8_t radius16[16] = {0,12,18,21,25,28,30,33,35,37,39,41,43,45,46,48};
static const uint8_t distance16[4][4] = {{0,16,32,48},{16,23,36,51},{32,36,45,58},{48,51,58,68}};

static int mix(int from, int to, int amount)
{
    return (from * (ONE - amount) + to * amount + ONE / 2) >> 8;
}

static uint16_t mix_rgb565(uint16_t a, uint16_t b, int amount)
{
    return (uint16_t)((mix(a >> 11, b >> 11, amount) << 11) |
                      (mix((a >> 5) & 63, (b >> 5) & 63, amount) << 5) |
                       mix(a & 31, b & 31, amount));
}

static void dot(const surface_t *s, int x, int y, int radius, const uint16_t ink[17])
{
    int dx = x - CENTER, dy = y - CENTER;
    int cx = (CENTER * 4096 + 2048 + dx * s->cosine - dy * s->sine) >> 12;
    int cy = (CENTER * 4096 + 2048 + dx * s->sine + dy * s->cosine) >> 12;
    int extent = (radius + 7) / 16;
    if (cx < extent || cy < extent || cx >= PHOTO_SIDE - extent || cy >= PHOTO_SIDE - extent) return;
    for (int iy = -extent; iy <= extent; ++iy) {
        uint16_t *row = s->pixels + (cy + iy) * s->stride + cx;
        const uint8_t *dist = distance16[iy < 0 ? -iy : iy];
        for (int ix = -extent; ix <= extent; ++ix) {
            int edge = radius + 8 - dist[ix < 0 ? -ix : ix];
            if (edge > 0) row[ix] = ink[edge < 16 ? edge : 16];
        }
    }
}

static int start_position(unsigned int cell)
{
    return ((int)(2 * cell + 1) * PHOTO_SIDE + 64) / 128;
}

static int track_progress(const photo_route_t *route, int progress)
{
    int time = progress - route->delay;
    if (time <= 0) return 0;
    if (time >= route->duration) return ONE;
    return photo_ease[time * ONE / route->duration];
}

void photo_render(unsigned int card, photo_pose_t pose, int32_t angle_tenths, bool swap,
                  uint16_t *pixels, size_t stride_pixels)
{
    if (!pixels || stride_pixels < PHOTO_SIDE || card >= PHOTO_CARD_COUNT || pose.progress > ONE) return;
    memset(pixels, 0, PHOTO_SIDE * stride_pixels * sizeof(*pixels));
    const photo_morph_t *motion = &photo_morphs[card];
    const int progress = pose.stage == PHOTO_REVEAL ? pose.progress : (pose.stage >= PHOTO_TEXT ? ONE : 0);
    int light = ONE;
    if (pose.stage == PHOTO_ARRIVE) light = photo_ease[pose.progress];
    if (pose.stage == PHOTO_EXIT) light = ONE - photo_ease[pose.progress];
    if (!light) return;

    uint16_t inks[3][17];
    for (unsigned int run = 0; run < 3; ++run) {
        uint16_t color = mix_rgb565(motion->source_color, motion->inks[run], photo_ease[progress]);
        for (int alpha = 0; alpha <= 16; ++alpha) {
            uint16_t c = mix_rgb565(0, color, (alpha * light + 8) / 16);
            inks[run][alpha] = swap ? __builtin_bswap16(c) : c;
        }
    }
    float radians = angle_tenths * (3.14159265f / 1800.0f);
    surface_t s = {pixels, stride_pixels, (int)lroundf(cosf(radians) * 4096), (int)lroundf(sinf(radians) * 4096)};
    for (unsigned int i = 0; i < motion->count; ++i) {
        const photo_route_t *r = &motion->routes[i];
        int t = track_progress(r, progress);
        int bend = (t * (ONE - t) + 32) >> 6;  /* 4t(1-t), zero at both ends */
        int x = mix(start_position(r->start & 63), r->x, t) + (r->bend_x * bend + 128) / ONE;
        int y = mix(start_position((r->start >> 6) & 63), r->y, t) + (r->bend_y * bend + 128) / ONE;
        int radius = mix(radius16[r->start >> 12], r->radius, t);
        dot(&s, x, y, radius, inks[r->ink]);
    }
}
