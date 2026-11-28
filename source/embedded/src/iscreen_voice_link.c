#include "iscreen_voice_link.h"
#include "iscreen_ascii.h"
#include "iscreen_cards.h"

#include <string.h>
#include "tal_api.h"
#include "tal_uart.h"
#include "tkl_uart.h"

#define USB_UART TUYA_UART_NUM_0
#define HEADER_BYTES 16U
#define CRC_BYTES 4U
#define MAX_AUDIO_BYTES 640U
#define MAX_RX_PAYLOAD 240U
#define MAX_SYS_MIC_LEASE_MS 15000U

#define AUDIO_START  0x01U
#define AUDIO_CHUNK  0x02U
#define AUDIO_END    0x03U
#define AUDIO_CANCEL 0x04U

#define HELLO        0x10U
#define READY        0x11U
#define CAPS_QUERY   0x12U
#define CAPS_REPLY   0x13U

#define CARD_PUSH          0x30U
#define CARD_CANCEL        0x31U
#define CARD_ACK           0x32U
#define DISPLAY_MODE       0x33U
#define CARD_CUSTOM_BEGIN  0x34U
#define CARD_CUSTOM_CHUNK  0x35U
#define CARD_CUSTOM_COMMIT 0x36U

#define MIC_STREAM_CTRL    0x40U
#define MIC_STREAM_CHUNK   0x41U

static const uint8_t magic[] = {'I', 'S', '2', 0};
static uint8_t input[HEADER_BYTES + MAX_RX_PAYLOAD + CRC_BYTES];
static size_t used;
static SYS_TIME_T last_hello;
static uint32_t session, sequence, turn, sys_mic_seq;
static uint8_t status;
static bool voice_wake, active, caps_negotiated;
static unsigned int sys_mic_active_flag;
static SYS_TIME_T sys_mic_deadline;

static uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint32_t read_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | (uint32_t)data[1] << 8 |
           (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

static void put_u16(uint8_t *data, uint16_t n)
{
    data[0] = (uint8_t)(n & 0xFFU);
    data[1] = (uint8_t)(n >> 8);
}

static void put_u32(uint8_t *data, uint32_t n)
{
    for (unsigned int i = 0; i < 4; ++i) data[i] = (uint8_t)(n >> (8U * i));
}

static uint32_t crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = UINT32_MAX;
    while (length--) {
        crc ^= *data++;
        for (unsigned int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

static bool send_frame(uint8_t type, uint32_t id, const uint8_t *payload, uint32_t length)
{
    if (length > MAX_AUDIO_BYTES) return false;
    uint8_t frame[HEADER_BYTES + MAX_AUDIO_BYTES + CRC_BYTES] = {0};
    memcpy(frame, magic, sizeof(magic));
    frame[4] = type;
    put_u32(frame + 8, length);
    put_u32(frame + 12, id);
    if (length) memcpy(frame + HEADER_BYTES, payload, length);
    put_u32(frame + HEADER_BYTES + length, crc32(frame + 4, HEADER_BYTES - 4U + length));
    uint16_t bytes = (uint16_t)(HEADER_BYTES + length + CRC_BYTES);
    return tkl_uart_write(USB_UART, frame, bytes) == bytes;
}

bool iscreen_voice_link_init(void)
{
    TAL_UART_CFG_T uart = {
        .rx_buffer_size = 1024,
        .base_cfg = {.baudrate = 921600, .databits = TUYA_UART_DATA_LEN_8BIT,
                     .stopbits = TUYA_UART_STOP_LEN_1BIT, .parity = TUYA_UART_PARITY_TYPE_NONE},
    };
    return tal_uart_init(USB_UART, &uart) == OPRT_OK;
}

static void handle_frame(uint8_t type, uint32_t id, const uint8_t *payload, uint32_t length)
{
    if (type == HELLO && id && length == 1U && payload[0] <= 1U) {
        if (session != id) {
            active = false;
            status = 0;
            caps_negotiated = false;
            __atomic_store_n(&sys_mic_active_flag, 0U, __ATOMIC_RELEASE);
            iscreen_ascii_cancel_cards(0U);
        }
        session = id;
        voice_wake = payload[0] != 0;
        last_hello = tal_system_get_millisecond();
        send_frame(READY, id, NULL, 0);
        return;
    }
    if (!session) return;

    if (type == CAPS_QUERY && length <= 8U) {
        caps_negotiated = true;
        uint8_t reply[8] = {0};
        reply[0] = 2U; /* IS2 protocol extension v2 */
        reply[1] = ISCREEN_USB_CAP_CARDS | ISCREEN_USB_CAP_PHOTO_DEMO |
                   ISCREEN_USB_CAP_CUSTOM_ROUTES | ISCREEN_USB_CAP_SYS_MIC;
        put_u16(reply + 2, ISCREEN_MAX_CUSTOM_ROUTES);
        send_frame(CAPS_REPLY, id ? id : session, reply, sizeof(reply));
    } else if (active && id == turn && length == 0U &&
               type >= ISCREEN_USB_STATUS_THINKING && type <= ISCREEN_USB_STATUS_ERROR) {
        status = type;
        if (type >= ISCREEN_USB_STATUS_DONE) active = false;
    } else if (type == CARD_PUSH && length == 12U) {
        const iscreen_card_spec_t spec = {
            .event_id = id,
            .template_id = payload[0],
            .icon_id = payload[1],
            .count = payload[2],
            .flags = payload[3],
            .hold_ms = read_u16(payload + 4U),
            .accent_rgb565 = read_u16(payload + 6U),
            .sub_rgb565 = read_u16(payload + 8U),
        };
        if (!iscreen_ascii_push_card(&spec)) {
            uint8_t dropped = ISCREEN_CARD_ACK_DROPPED;
            send_frame(CARD_ACK, id, &dropped, 1U);
        }
    } else if (type == CARD_CANCEL && length == 0U) {
        iscreen_ascii_cancel_cards(id);
    } else if (type == DISPLAY_MODE && length == 1U) {
        iscreen_ascii_set_display_mode(payload[0] == 1U
                                       ? ISCREEN_DISPLAY_MODE_PHOTO_DEMO
                                       : ISCREEN_DISPLAY_MODE_ART);
    } else if (type == CARD_CUSTOM_BEGIN && length == 12U) {
        const uint16_t inks[3] = {read_u16(payload + 6U), read_u16(payload + 8U), read_u16(payload + 10U)};
        (void)iscreen_cards_custom_begin(read_u16(payload), read_u16(payload + 2U),
                                         read_u16(payload + 4U), inks);
    } else if (type == CARD_CUSTOM_CHUNK && length > 0U && length <= MAX_RX_PAYLOAD) {
        (void)iscreen_cards_custom_append(payload, length);
    } else if (type == CARD_CUSTOM_COMMIT && length == 4U) {
        uint16_t hold_ms = 4400U;
        if (iscreen_cards_custom_ready(&hold_ms)) {
            const iscreen_card_spec_t spec = {
                .event_id = id,
                .template_id = ISCREEN_CARD_CUSTOM_ID,
                .icon_id = 3U,
                .count = 0U,
                .flags = (uint8_t)read_u16(payload + 2U),
                .hold_ms = hold_ms,
                .accent_rgb565 = read_u16(payload),
                .sub_rgb565 = 0U,
            };
            (void)iscreen_ascii_push_card(&spec);
        } else {
            uint8_t dropped = ISCREEN_CARD_ACK_DROPPED;
            send_frame(CARD_ACK, id, &dropped, 1U);
        }
    } else if (type == MIC_STREAM_CTRL && length == 4U) {
        uint32_t lease_ms = read_u32(payload);
        if (lease_ms == 0U) {
            __atomic_store_n(&sys_mic_active_flag, 0U, __ATOMIC_RELEASE);
        } else {
            if (lease_ms > MAX_SYS_MIC_LEASE_MS) lease_ms = MAX_SYS_MIC_LEASE_MS;
            sys_mic_deadline = tal_system_get_millisecond() + lease_ms;
            __atomic_store_n(&sys_mic_active_flag, 1U, __ATOMIC_RELEASE);
        }
    }
}

static void receive_byte(uint8_t value)
{
    if (used < sizeof(magic)) {
        if (value == magic[used]) input[used++] = value;
        else used = value == magic[0] ? 1U : 0U;
        return;
    }
    input[used++] = value;
    if (used < HEADER_BYTES) return;
    const uint32_t length = read_u32(input + 8);
    if (length > MAX_RX_PAYLOAD || input[5] || input[6] || input[7]) {
        used = 0;
        return;
    }
    if (used < HEADER_BYTES + length + CRC_BYTES) return;
    used = 0;
    if (read_u32(input + HEADER_BYTES + length) != crc32(input + 4, HEADER_BYTES - 4U + length)) return;
    handle_frame(input[4], read_u32(input + 12), input + HEADER_BYTES, length);
}

void iscreen_voice_link_poll(void)
{
    uint8_t bytes[128];
    int count;
    while ((count = tal_uart_read(USB_UART, bytes, sizeof(bytes))) > 0) {
        for (int i = 0; i < count; ++i) receive_byte(bytes[i]);
    }
    const SYS_TIME_T now = tal_system_get_millisecond();
    if (session && now - last_hello >= 4000U) {
        session = 0;
        active = false;
        status = 0;
        used = 0;
        caps_negotiated = false;
        __atomic_store_n(&sys_mic_active_flag, 0U, __ATOMIC_RELEASE);
        iscreen_ascii_cancel_cards(0U);
        iscreen_ascii_set_display_mode(ISCREEN_DISPLAY_MODE_ART);
    }
    if (__atomic_load_n(&sys_mic_active_flag, __ATOMIC_ACQUIRE) &&
        (!session || (int32_t)(now - sys_mic_deadline) >= 0)) {
        __atomic_store_n(&sys_mic_active_flag, 0U, __ATOMIC_RELEASE);
    }
    if (session && caps_negotiated) {
        uint32_t ack_id;
        uint8_t ack_status;
        while (iscreen_ascii_pop_card_ack(&ack_id, &ack_status)) {
            (void)send_frame(CARD_ACK, ack_id, &ack_status, 1U);
        }
    }
}

uint32_t iscreen_voice_link_session(void) { return session; }
bool iscreen_voice_link_wake_enabled(void) { return voice_wake; }

bool iscreen_voice_link_sys_mic_active(void)
{
    return session != 0U && __atomic_load_n(&sys_mic_active_flag, __ATOMIC_ACQUIRE) != 0U;
}

bool iscreen_voice_link_send_sys_mic(const uint8_t *pcm, size_t bytes)
{
    if (!iscreen_voice_link_sys_mic_active() || active || bytes > MAX_AUDIO_BYTES) return false;
    return send_frame(MIC_STREAM_CHUNK, ++sys_mic_seq, pcm, (uint32_t)bytes);
}

bool iscreen_voice_link_start(void)
{
    const uint8_t format[] = {0x80, 0x3e, 0, 0, 16, 0, 1, 0};
    turn = ++sequence;
    status = 0;
    active = session && send_frame(AUDIO_START, turn, format, sizeof(format));
    return active;
}

bool iscreen_voice_link_audio(const uint8_t *pcm, size_t bytes)
{
    return active && bytes <= MAX_AUDIO_BYTES && send_frame(AUDIO_CHUNK, ++sequence, pcm, (uint32_t)bytes);
}

bool iscreen_voice_link_end(void)
{
    return active && send_frame(AUDIO_END, ++sequence, NULL, 0);
}

void iscreen_voice_link_cancel(void)
{
    if (active) send_frame(AUDIO_CANCEL, ++sequence, NULL, 0);
    active = false;
    status = 0;
}

uint8_t iscreen_voice_link_status(uint32_t timeout_ms)
{
    const SYS_TIME_T started = tal_system_get_millisecond();
    do {
        iscreen_voice_link_poll();
        if (status) {
            uint8_t result = status;
            status = 0;
            return result;
        }
        if (!session) return ISCREEN_USB_STATUS_ERROR;
        if (!timeout_ms) break;
        tal_system_sleep(5);
    } while (tal_system_get_millisecond() - started < timeout_ms);
    return 0;
}
