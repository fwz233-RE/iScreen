#ifndef PHOTO_RENDER_H
#define PHOTO_RENDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PHOTO_SIDE 466
#define PHOTO_CARD_COUNT 4

typedef enum { PHOTO_ARRIVE, PHOTO_ICON, PHOTO_REVEAL, PHOTO_TEXT, PHOTO_EXIT } photo_stage_t;

typedef struct {
    uint16_t stage;
    uint16_t progress; /* 0..256 within this stage. */
} photo_pose_t;

uint32_t photo_card_duration(unsigned int card);
photo_pose_t photo_pose_at(unsigned int card, uint32_t elapsed_ms);
void photo_render(unsigned int card, photo_pose_t pose, int32_t angle_tenths, bool swap,
                  uint16_t *pixels, size_t stride_pixels);

#endif
