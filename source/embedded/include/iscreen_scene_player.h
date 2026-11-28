#ifndef ISCREEN_SCENE_PLAYER_H
#define ISCREEN_SCENE_PLAYER_H

#include "iscreen_scene.h"

typedef enum {
    ISCREEN_SCENE_FIRST,
    ISCREEN_SCENE_FRAME,
    ISCREEN_SCENE_LAST,
    ISCREEN_SCENE_TRANSITION,
    ISCREEN_SCENE_TRANSITION_END,
} iscreen_scene_frame_kind_t;

typedef struct {
    const iscreen_scene_entry_t *entry;
    uint32_t index;
    iscreen_scene_frame_kind_t kind;
    uint32_t generate_ms;
} iscreen_scene_frame_t;

bool iscreen_scene_player_start(void);
/* Single display consumer. The grid remains readable until consume(). */
const uint8_t *iscreen_scene_player_peek(iscreen_scene_frame_t *frame);
void iscreen_scene_player_consume(void);

#endif
