#include "iscreen_local_wake.h"

#include <string.h>

#include "tal_api.h"
#include "tkl_memory.h"
#include "tutuClear.h"

#define WAKE_FRAME_SAMPLES 320U
/* The bundled SDK model maps result 2 to 小智同学 in tkl_kws.c. */
#define XIAOZHI_TONGXUE 2

static void *model_memory;
static void *model;
static W16 samples[WAKE_FRAME_SAMPLES];
static size_t buffered;

static struct {
    SYS_TIME_T started;
    unsigned int frames;
    unsigned int mean_sum;
    unsigned int peak;
    unsigned int clipped;
    unsigned int errors;
} wake_stats;

static void log_wake_frame(W16 result, W32 word)
{
    unsigned int magnitude_sum = 0;
    for (size_t i = 0; i < WAKE_FRAME_SAMPLES; ++i) {
        const int sample = samples[i];
        const unsigned int magnitude = sample < 0 ? -sample : sample;
        magnitude_sum += magnitude;
        if (magnitude > wake_stats.peak) wake_stats.peak = magnitude;
        if (magnitude >= 32760U) ++wake_stats.clipped;
    }
    ++wake_stats.frames;
    wake_stats.mean_sum += magnitude_sum / WAKE_FRAME_SAMPLES;
    if (result != TUTU_OK) ++wake_stats.errors;
    if (word != 0) PR_NOTICE("iScreen KWS result: word=%d status=%d", (int)word, (int)result);

    const SYS_TIME_T now = tal_system_get_millisecond();
    const SYS_TIME_T elapsed = now - wake_stats.started;
    if (elapsed < 4000) return;
    PR_INFO("iScreen KWS audio: frames=%u ms=%u mean=%u peak=%u clipped=%u errors=%u",
            wake_stats.frames, (unsigned int)elapsed, wake_stats.mean_sum / wake_stats.frames,
            wake_stats.peak, wake_stats.clipped, wake_stats.errors);
    memset(&wake_stats, 0, sizeof(wake_stats));
    wake_stats.started = now;
}

bool iscreen_local_wake_reset(void)
{
    const bool first_init = !model_memory;
    if (first_init) {
        const size_t bytes = TUTUClear_QueryMemSz();
        if (!bytes) return false;
        model_memory = tkl_system_psram_malloc(bytes);
        if (!model_memory) return false;
    }

    buffered = 0;
    memset(&wake_stats, 0, sizeof(wake_stats));
    wake_stats.started = tal_system_get_millisecond();
    model = NULL;
    if (TUTUClear_Init(model_memory, &model) != TUTU_OK || !model) {
        model = NULL;
        return false;
    }
    if (first_init) PR_NOTICE("iScreen KWS: SDK TutuClear ready (Xiaozhi Tongxue, word=%d)", XIAOZHI_TONGXUE);
    return true;
}

bool iscreen_local_wake_feed(const uint8_t *pcm, size_t bytes)
{
    if (!model) return false;
    while (bytes) {
        size_t take = sizeof(samples) - buffered;
        if (take > bytes) take = bytes;
        memcpy((uint8_t *)samples + buffered, pcm, take);
        buffered += take;
        pcm += take;
        bytes -= take;
        if (buffered == sizeof(samples)) {
            W32 word = 0;
            buffered = 0;
            const W16 result = TUTUClear_OneFrame(model, samples, &word);
            log_wake_frame(result, word);
            if (result == TUTU_OK && word == XIAOZHI_TONGXUE) return true;
        }
    }
    return false;
}
