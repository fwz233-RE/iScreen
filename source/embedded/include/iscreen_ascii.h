#ifndef ISCREEN_ASCII_H
#define ISCREEN_ASCII_H

#include <stdbool.h>
#include <stdint.h>
#include "iscreen_cards.h"
#include "lvgl.h"

typedef enum {
    ISCREEN_ART_DIM,
    ISCREEN_ART_IDLE,
    ISCREEN_ART_LISTENING,
    ISCREEN_ART_THINKING,
    ISCREEN_ART_PLAYING,
} iscreen_art_phase_t;

typedef enum {
    ISCREEN_DISPLAY_MODE_ART = 0,
    ISCREEN_DISPLAY_MODE_PHOTO_DEMO = 1,
} iscreen_display_mode_t;

#define ISCREEN_CARD_ACK_ACCEPTED  1U
#define ISCREEN_CARD_ACK_DISPLAYED 2U
#define ISCREEN_CARD_ACK_COMPLETED 3U
#define ISCREEN_CARD_ACK_DISMISSED 4U
#define ISCREEN_CARD_ACK_DROPPED   5U

bool iscreen_ascii_init(void);
bool iscreen_ascii_start_native(void);
void iscreen_ascii_set_rotation(int32_t tenths);
void iscreen_ascii_set_phase(iscreen_art_phase_t phase);
iscreen_art_phase_t iscreen_ascii_phase(void);
void iscreen_ascii_set_mic_level(unsigned int level);

void iscreen_ascii_set_display_mode(iscreen_display_mode_t mode);
iscreen_display_mode_t iscreen_ascii_display_mode(void);
bool iscreen_ascii_push_card(const iscreen_card_spec_t *spec);
void iscreen_ascii_cancel_cards(uint32_t event_id);
bool iscreen_ascii_pop_card_ack(uint32_t *event_id, uint8_t *ack_status);
bool iscreen_ascii_on_tap(void);
bool iscreen_ascii_on_long_press(void);

#endif
