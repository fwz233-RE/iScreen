#ifndef ISCREEN_VOICE_LINK_H
#define ISCREEN_VOICE_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ISCREEN_PCM_RATE 16000U
#define ISCREEN_USB_STATUS_THINKING 0x20U
#define ISCREEN_USB_STATUS_PLAYING 0x21U
#define ISCREEN_USB_STATUS_DONE 0x22U
#define ISCREEN_USB_STATUS_NO_SPEECH 0x23U
#define ISCREEN_USB_STATUS_ERROR 0x24U

#define ISCREEN_USB_CAP_CARDS         0x01U
#define ISCREEN_USB_CAP_PHOTO_DEMO    0x02U
#define ISCREEN_USB_CAP_CUSTOM_ROUTES 0x04U
#define ISCREEN_USB_CAP_SYS_MIC       0x08U

bool iscreen_voice_link_init(void);
void iscreen_voice_link_poll(void);
uint32_t iscreen_voice_link_session(void);
bool iscreen_voice_link_wake_enabled(void);
bool iscreen_voice_link_start(void);
bool iscreen_voice_link_audio(const uint8_t *pcm, size_t bytes);
bool iscreen_voice_link_end(void);
void iscreen_voice_link_cancel(void);
uint8_t iscreen_voice_link_status(uint32_t timeout_ms);

/* On-demand bounded lease 16 kHz mono system microphone stream */
bool iscreen_voice_link_sys_mic_active(void);
bool iscreen_voice_link_send_sys_mic(const uint8_t *pcm, size_t bytes);

#endif
