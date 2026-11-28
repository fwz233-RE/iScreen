#ifndef ISCREEN_CARDS_H
#define ISCREEN_CARDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ISCREEN_CARD_SIDE 466U
#define ISCREEN_DEMO_CARD_COUNT 4U
#define ISCREEN_CARD_CUSTOM_ID 7U
#define ISCREEN_MAX_CUSTOM_ROUTES 1024U
#define ISCREEN_MAX_DYNAMIC_ROUTES 2400U

typedef enum {
    ISCREEN_CARD_STAGE_ARRIVE = 0,
    ISCREEN_CARD_STAGE_ICON = 1,
    ISCREEN_CARD_STAGE_REVEAL = 2,
    ISCREEN_CARD_STAGE_TEXT = 3,
    ISCREEN_CARD_STAGE_EXIT = 4,
} iscreen_card_stage_t;

typedef struct {
    uint16_t stage;
    uint16_t progress; /* 0..256 within stage */
} iscreen_card_pose_t;

typedef struct {
    uint16_t start;
    uint16_t x;
    uint16_t y;
    uint8_t radius;
    uint8_t ink;
    uint8_t delay;
    uint8_t duration;
    int8_t bend_x;
    int8_t bend_y;
} iscreen_card_route_t;

typedef struct {
    uint32_t event_id;
    uint8_t template_id;
    uint8_t icon_id;
    uint8_t count;
    uint8_t flags;
    uint16_t hold_ms;
    uint16_t accent_rgb565;
    uint16_t sub_rgb565;
} iscreen_card_spec_t;

bool iscreen_cards_init(void);
bool iscreen_cards_prepare(const iscreen_card_spec_t *spec);
uint32_t iscreen_cards_duration_ms(uint16_t hold_ms);
iscreen_card_pose_t iscreen_cards_pose_at(uint16_t hold_ms, uint32_t elapsed_ms);
void iscreen_cards_render_prepared(iscreen_card_pose_t pose, int32_t angle_tenths,
                                   bool swap_bytes, uint16_t *pixels, size_t stride_pixels);
void iscreen_cards_render_demo(unsigned int demo_index, iscreen_card_pose_t pose,
                               int32_t angle_tenths, bool swap_bytes,
                               uint16_t *pixels, size_t stride_pixels);
uint16_t iscreen_cards_demo_hold_ms(unsigned int demo_index);

/* Host-computed bounded custom route staging in PSRAM */
bool iscreen_cards_custom_begin(uint16_t total_routes, uint16_t hold_ms,
                                uint16_t source_color, const uint16_t inks[3]);
bool iscreen_cards_custom_append(const uint8_t *packed_routes, size_t byte_len);
bool iscreen_cards_custom_ready(uint16_t *out_hold_ms);

#endif
