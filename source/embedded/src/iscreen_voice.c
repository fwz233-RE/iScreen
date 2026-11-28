#include "iscreen_voice.h"

#include <string.h>

#include "iscreen_ascii.h"
#include "iscreen_local_wake.h"
#include "iscreen_voice_link.h"
#include "mbedtls/platform_util.h"
#include "tal_api.h"
#include "tdl_audio_manage.h"

/* T5AI SDK audio adapter exports this before declaring it in the public header. */
extern void tkl_ai_disable_vendor_vad(void);

#define FRAME_BYTES 640U
#define MIC_QUEUE_FRAMES 16U
#define MIC_STATS_INTERVAL_MS 5000U
#define SPEECH_START_BYTES (FRAME_BYTES * 3U)
#define MIN_VOICED_BYTES (FRAME_BYTES * 8U)
#define SILENCE_BYTES (FRAME_BYTES * 75U)
#define PREROLL_BYTES (FRAME_BYTES * 10U)

struct audio_frame {
    uint32_t length;
    uint32_t sequence;
    bool recording;
    uint8_t pcm[FRAME_BYTES];
};

static QUEUE_HANDLE mic_queue;
static TDL_AUDIO_HANDLE_T audio;
static THREAD_HANDLE worker;
static unsigned int capture_enabled;
static unsigned int request_start;
static unsigned int request_cancel;
static unsigned int wake_armed;
static uint32_t mic_frames;
static uint32_t mic_drops;
static uint32_t next_wake_sequence;
static SYS_TIME_T mic_stats_started;
static bool wake_input_seen;
static bool wake_voice_seen;

void iscreen_voice_tap(void)
{
    const iscreen_art_phase_t phase = iscreen_ascii_phase();
    if (phase == ISCREEN_ART_IDLE) {
        __atomic_store_n(&request_start, 1U, __ATOMIC_RELEASE);
    } else if (phase == ISCREEN_ART_LISTENING || phase == ISCREEN_ART_THINKING) {
        __atomic_store_n(&request_cancel, 1U, __ATOMIC_RELEASE);
    }
}

static void disarm_local_wake(void)
{
    __atomic_store_n(&wake_armed, 0U, __ATOMIC_RELEASE);
}

static void show_idle(bool voice_wake)
{
    struct audio_frame frame;
    while (tal_queue_fetch(mic_queue, &frame, 0) == OPRT_OK) {}
    const bool enabled = voice_wake && iscreen_local_wake_reset();
    if (voice_wake && !enabled) PR_ERR("iScreen: failed to initialize local wake model");
    wake_input_seen = false;
    wake_voice_seen = false;
    mic_stats_started = tal_system_get_millisecond();
    __atomic_store_n(&wake_armed, enabled ? 1U : 0U, __ATOMIC_RELEASE);
    iscreen_ascii_set_phase(ISCREEN_ART_IDLE);
}

static void mic_frame(TDL_AUDIO_FRAME_FORMAT_E format, TDL_AUDIO_STATUS_E status,
                      uint8_t *data, uint32_t size)
{
    if (format != TDL_AUDIO_FRAME_FORMAT_PCM || status != TDL_AUDIO_STATUS_RECEIVING) return;
    const bool armed = __atomic_load_n(&wake_armed, __ATOMIC_ACQUIRE) != 0;
    const bool recording = __atomic_load_n(&capture_enabled, __ATOMIC_ACQUIRE) != 0;
    const bool sys_mic = iscreen_voice_link_sys_mic_active();
    if (!recording && !armed && !sys_mic) return;
    struct audio_frame frame = {.recording = recording};
    for (uint32_t offset = 0; offset < (size & ~1U); offset += frame.length) {
        frame.length = (size & ~1U) - offset;
        if (frame.length > FRAME_BYTES) frame.length = FRAME_BYTES;
        frame.sequence = __atomic_fetch_add(&mic_frames, 1U, __ATOMIC_RELAXED);
        memcpy(frame.pcm, data + offset, frame.length);
        if (tal_queue_post(mic_queue, &frame, 0) != OPRT_OK) {
            const uint32_t remaining = (size & ~1U) - offset - frame.length;
            const uint32_t skipped = remaining / FRAME_BYTES + (remaining % FRAME_BYTES != 0);
            __atomic_add_fetch(&mic_frames, skipped, __ATOMIC_RELAXED);
            __atomic_add_fetch(&mic_drops, 1U + skipped, __ATOMIC_RELAXED);
            return;
        }
    }
}

static unsigned int speech_level(const struct audio_frame *frame)
{
    uint32_t magnitude = 0;
    for (uint32_t i = 0; i < frame->length; i += 2) {
        const int32_t value = (int16_t)((uint16_t)frame->pcm[i] | (uint16_t)frame->pcm[i + 1] << 8);
        magnitude += value < 0 ? -value : value;
    }
    return magnitude / (frame->length / 2U);
}

static bool poll_local_wake_or_sys_mic(void)
{
    const bool sys_mic = iscreen_voice_link_sys_mic_active();
    const bool armed = __atomic_load_n(&wake_armed, __ATOMIC_ACQUIRE) != 0;
    if (!armed && !sys_mic) {
        tal_system_sleep(20);
        return false;
    }

    const SYS_TIME_T now = tal_system_get_millisecond();
    if (now - mic_stats_started >= MIC_STATS_INTERVAL_MS) {
        PR_INFO("iScreen mic: frames=%u dropped=%u (since boot)",
                (unsigned int)__atomic_load_n(&mic_frames, __ATOMIC_RELAXED),
                (unsigned int)__atomic_load_n(&mic_drops, __ATOMIC_RELAXED));
        mic_stats_started = now;
    }

    struct audio_frame frame;
    if (tal_queue_fetch(mic_queue, &frame, 20) != OPRT_OK || frame.recording) return false;

    if (sys_mic) {
        /* Mutually exclusive stream: forward 16 kHz mono PCM to host virtual mic while leased */
        (void)iscreen_voice_link_send_sys_mic(frame.pcm, frame.length);
        wake_input_seen = false;
        return false;
    }

    if (wake_input_seen && frame.sequence != next_wake_sequence) {
        PR_WARN("iScreen mic: standby gap of %u frames", (unsigned int)(frame.sequence - next_wake_sequence));
        if (!iscreen_local_wake_reset()) {
            PR_ERR("iScreen: failed to reset local wake model after microphone gap");
            disarm_local_wake();
            return false;
        }
    }
    next_wake_sequence = frame.sequence + 1U;
    if (!wake_input_seen) {
        wake_input_seen = true;
        PR_NOTICE("iScreen: onboard wake receiving microphone frames");
    }
    if (!wake_voice_seen && speech_level(&frame) >= 300U) {
        wake_voice_seen = true;
        PR_NOTICE("iScreen: on-device microphone picked up sound in standby");
    }
    return iscreen_local_wake_feed(frame.pcm, frame.length);
}

static bool cancelled(void)
{
    return __atomic_load_n(&request_cancel, __ATOMIC_ACQUIRE) != 0;
}

static bool record(uint32_t session, bool tapped)
{
    struct audio_frame frame;
    uint8_t preroll[PREROLL_BYTES + FRAME_BYTES];
    size_t buffered = 0, candidate = 0, voiced = 0, silence = 0;
    uint32_t next_sequence = 0;
    bool seen = false, sent = false, complete = false;
    __atomic_store_n(&capture_enabled, 1U, __ATOMIC_RELEASE);
    disarm_local_wake();
    const SYS_TIME_T started = tal_system_get_millisecond();
    SYS_TIME_T last_frame = started;
    while (!cancelled()) {
        iscreen_voice_link_poll();
        if (session != iscreen_voice_link_session() || iscreen_voice_link_status(0)) break;
        const SYS_TIME_T now = tal_system_get_millisecond();
        if ((!sent && now - started >= 6500U) || now - last_frame >= 1500U) break;
        if (tal_queue_fetch(mic_queue, &frame, 25) != OPRT_OK ||
            (tapped && !frame.recording)) {
            continue;
        }
        last_frame = now;
        if (seen && frame.sequence != next_sequence) {
            PR_WARN("iScreen: USB recording aborted after microphone gap");
            break;
        }
        seen = true;
        next_sequence = frame.sequence + 1U;
        const unsigned int level = speech_level(&frame);
        iscreen_ascii_set_mic_level(level);
        if (!sent) {
            if (buffered > PREROLL_BYTES) {
                memmove(preroll, preroll + buffered - PREROLL_BYTES, PREROLL_BYTES);
                buffered = PREROLL_BYTES;
            }
            memcpy(preroll + buffered, frame.pcm, frame.length);
            buffered += frame.length;
            candidate = level >= 300U ? candidate + frame.length : 0;
            if (candidate < SPEECH_START_BYTES) continue;
            if (!iscreen_voice_link_start()) break;
            sent = true;
            voiced = candidate;
            for (size_t offset = 0; offset < buffered; offset += FRAME_BYTES) {
                size_t length = buffered - offset;
                if (length > FRAME_BYTES) length = FRAME_BYTES;
                if (!iscreen_voice_link_audio(preroll + offset, length)) goto finish;
            }
            PR_NOTICE("iScreen: streaming command audio over USB");
            continue;
        }
        if (!iscreen_voice_link_audio(frame.pcm, frame.length)) break;
        if (level >= 300U) {
            if (voiced < MIN_VOICED_BYTES) voiced += frame.length;
            silence = 0;
        } else if ((silence += frame.length) >= SILENCE_BYTES) {
            complete = voiced >= MIN_VOICED_BYTES && !cancelled() && iscreen_voice_link_end();
            break;
        }
    }
finish:
    __atomic_store_n(&capture_enabled, 0U, __ATOMIC_RELEASE);
    mbedtls_platform_zeroize(preroll, sizeof(preroll));
    if (!complete && sent) iscreen_voice_link_cancel();
    return complete;
}

static bool audio_init(void)
{
    TDL_AUDIO_INFO_T info;
    if (tdl_audio_find(AUDIO_CODEC_NAME, &audio) != OPRT_OK ||
        tdl_audio_get_info(audio, &info) != OPRT_OK || info.sample_rate != ISCREEN_PCM_RATE ||
        info.sample_bits != 16 || info.sample_ch_num != 1) return false;
    tkl_ai_disable_vendor_vad();
    if (tdl_audio_open(audio, mic_frame) != OPRT_OK) return false;
    PR_NOTICE("iScreen: microphone initialized");
    return true;
}

static void voice_worker(void *arg)
{
    (void)arg;
    if (!iscreen_voice_link_init()) {
        PR_ERR("iScreen: USB voice link initialization failed");
        iscreen_ascii_set_phase(ISCREEN_ART_DIM);
        return;
    }
    if (tal_queue_create_init(&mic_queue, sizeof(struct audio_frame), MIC_QUEUE_FRAMES) != OPRT_OK ||
        !audio_init()) {
        PR_ERR("iScreen: audio initialization failed");
        iscreen_ascii_set_phase(ISCREEN_ART_DIM);
        return;
    }
    uint32_t session = 0;
    show_idle(true);
    for (;;) {
        iscreen_voice_link_poll();
        const uint32_t current = iscreen_voice_link_session();
        if (current != session) {
            session = current;
            show_idle(!session || iscreen_voice_link_wake_enabled());
            if (session) PR_NOTICE("iScreen: USB host session ready");
        }
        const bool tapped = __atomic_exchange_n(&request_start, 0U, __ATOMIC_ACQ_REL) != 0;
        if (!tapped) {
            if (!poll_local_wake_or_sys_mic()) continue;
            PR_NOTICE("iScreen: onboard wake phrase matched");
        }
        if (!session) {
            show_idle(true);
            continue;
        }
        __atomic_store_n(&request_cancel, 0U, __ATOMIC_RELEASE);
        iscreen_ascii_set_phase(ISCREEN_ART_LISTENING);
        uint8_t result = 0;
        if (record(session, tapped)) {
            iscreen_ascii_set_phase(ISCREEN_ART_THINKING);
            const SYS_TIME_T started = tal_system_get_millisecond();
            while (!cancelled() && session == iscreen_voice_link_session() &&
                   tal_system_get_millisecond() - started < 180000U) {
                result = iscreen_voice_link_status(50U);
                if (result >= ISCREEN_USB_STATUS_DONE) break;
                if (result == ISCREEN_USB_STATUS_PLAYING) iscreen_ascii_set_phase(ISCREEN_ART_PLAYING);
                if (result == ISCREEN_USB_STATUS_THINKING) iscreen_ascii_set_phase(ISCREEN_ART_THINKING);
            }
            if (result == ISCREEN_USB_STATUS_DONE) PR_NOTICE("iScreen: desktop playback completed (USB)");
            else if (result == ISCREEN_USB_STATUS_NO_SPEECH) PR_NOTICE("iScreen: desktop reported no recognized speech");
            else if (result == ISCREEN_USB_STATUS_ERROR) PR_WARN("iScreen: desktop reported a voice error");
            else if (!cancelled()) PR_WARN("iScreen: desktop turn ended without a final status");
            iscreen_voice_link_cancel();
        } else if (!cancelled()) {
            PR_NOTICE("iScreen: capture ended without submitting a complete command");
        }
        if (result != ISCREEN_USB_STATUS_DONE && !cancelled()) {
            iscreen_ascii_set_phase(ISCREEN_ART_DIM);
            tal_system_sleep(1200);
        }
        show_idle(iscreen_voice_link_wake_enabled());
    }
}

void iscreen_voice_start(void)
{
    const THREAD_CFG_T cfg = {
        .stackDepth = 12 * 1024,
        .priority = THREAD_PRIO_2,
        .thrdname = "iscreen_voice",
    };
    THREAD_CFG_T thread_config = cfg;
    if (tal_thread_create_and_start(&worker, NULL, NULL, voice_worker, NULL, &thread_config) != OPRT_OK) {
        PR_ERR("iScreen: voice worker creation failed");
        iscreen_ascii_set_phase(ISCREEN_ART_DIM);
    }
}
