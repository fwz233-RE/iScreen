#ifndef ISCREEN_KEFU_WAKE_H
#define ISCREEN_KEFU_WAKE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Input is 16 kHz mono PCM16. The model evaluates complete speech segments. */
bool iscreen_kefu_wake_reset(void);
void iscreen_kefu_wake_gap(void);
bool iscreen_kefu_wake_feed(const uint8_t *pcm, size_t bytes);
uint32_t iscreen_kefu_wake_command_bytes(void);

#ifdef __cplusplus
}
#endif

#endif
