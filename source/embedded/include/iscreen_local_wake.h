#ifndef ISCREEN_LOCAL_WAKE_H
#define ISCREEN_LOCAL_WAKE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Initialize the model or reset its streaming state after a gap. */
bool iscreen_local_wake_reset(void);
/* Input is 16 kHz, mono, signed little-endian PCM. */
bool iscreen_local_wake_feed(const uint8_t *pcm, size_t bytes);

#endif
