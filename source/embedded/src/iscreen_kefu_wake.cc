#include "iscreen_kefu_wake.h"

#include <cmath>
#include <cstring>
#include <new>

#include "signal/src/kiss_fft_wrappers/kiss_fft_float.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "tal_api.h"
#include "tkl_memory.h"

extern const uint8_t iscreen_kefu_model[];

namespace {

constexpr unsigned int kSampleRate = 16000;
constexpr unsigned int kBlock = 320;
constexpr unsigned int kFft = 512;
constexpr unsigned int kHop = 256;
constexpr unsigned int kFrames = 99;
constexpr unsigned int kBands = 32;
constexpr unsigned int kBins = kFft / 2 + 1;
// Match utterance_windows() in tools/train_wake.py. The model consumes
// a complete speech candidate, resampled to kFrames after feature extraction.
constexpr unsigned int kPreBlocks = 2;
constexpr unsigned int kPostBlocks = 3;
constexpr unsigned int kEndQuietBlocks = 9;
constexpr unsigned int kSpeechLimit = 90;
constexpr unsigned int kMinSpeechBlocks = 8;
constexpr unsigned int kRingBlocks = kPreBlocks + kSpeechLimit + 1;
constexpr unsigned int kMaxSamples = kRingBlocks * kBlock;
constexpr unsigned int kMaxFeatureFrames = (kMaxSamples - kFft) / kHop + 1;
constexpr unsigned int kArenaBytes = 160 * 1024;

struct WakeJob {
    int16_t samples[kMaxSamples];
    unsigned int count, generation;
    uint32_t speech_end;
};
constexpr int kWakeThreshold = 64;
constexpr float kPi = 3.14159265358979323846f;

using namespace kiss_fft_float;
using Resolver = tflite::MicroMutableOpResolver<6>;

struct State {
    alignas(16) uint8_t arena[kArenaBytes];
    alignas(Resolver) unsigned char resolver_storage[sizeof(Resolver)];
    alignas(tflite::MicroInterpreter) unsigned char interpreter_storage[sizeof(tflite::MicroInterpreter)];
    int16_t samples[kMaxSamples];
    // The producer keeps one latest pending window while the worker runs inference.
    WakeJob pending_job;
    WakeJob active_job;
    unsigned int generation, matched_generation, replaced_segments;
    uint32_t stream_bytes, matched_speech_end;
    bool pending_valid;
    MUTEX_HANDLE job_mutex;
    SEM_HANDLE pending;
    THREAD_HANDLE worker;
    int16_t block[kBlock];
    float hann[kFft];
    float window[kFft];
    kiss_fft_cpx bins[kBins];
    float power[kBins];
    float mel[kBands][kBins];
    unsigned int left[kBands], end[kBands];
    float energy[kMaxFeatureFrames][kBands];
    uint8_t activity[kRingBlocks];
    float noise;
    unsigned int buffered, ring_blocks, ring_write, quiet_blocks, speech_blocks;
    bool speech_active;
    kiss_fftr_cfg fft;
    void *fft_memory;
    tflite::MicroInterpreter *interpreter;
    TfLiteTensor *input, *output;
    int threshold;
};

State *state;

float mel_scale(float hz)
{
    return 1127.0f * log1pf(hz / 700.0f);
}

void initialize_frontend(State &s)
{
    for (unsigned int i = 0; i < kFft; ++i) {
        s.hann[i] = 0.5f - 0.5f * cosf(2.0f * kPi * i / kFft);
    }
    const float low = mel_scale(60.0f), high = mel_scale(7600.0f);
    const float step = (high - low) / (kBands + 1);
    for (unsigned int band = 0; band < kBands; ++band) {
        s.left[band] = kBins;
        for (unsigned int bin = 1; bin < kBins; ++bin) {
            const float offset = (mel_scale(float(bin * kSampleRate) / kFft) - low) / step - band;
            const float weight = fmaxf(0.0f, fminf(offset, 2.0f - offset));
            if (weight > 0.0f) {
                s.mel[band][bin] = weight;
                if (s.left[band] == kBins) s.left[band] = bin;
                s.end[band] = bin + 1;
            }
        }
    }
}

bool configure(State &s)
{
    size_t fft_bytes = 0;
    kiss_fftr_alloc(kFft, 0, nullptr, &fft_bytes);
    s.fft_memory = tkl_system_psram_malloc(fft_bytes);
    if (!s.fft_memory) return false;
    s.fft = kiss_fftr_alloc(kFft, 0, s.fft_memory, &fft_bytes);
    if (!s.fft) return false;

    const auto *model = tflite::GetModel(iscreen_kefu_model);
    auto *resolver = new (s.resolver_storage) Resolver{};
    if (resolver->AddConv2D() != kTfLiteOk || resolver->AddDepthwiseConv2D() != kTfLiteOk ||
        resolver->AddAveragePool2D() != kTfLiteOk || resolver->AddReshape() != kTfLiteOk ||
        resolver->AddFullyConnected() != kTfLiteOk || resolver->AddSoftmax() != kTfLiteOk ||
        model->version() != TFLITE_SCHEMA_VERSION) return false;
    s.interpreter = new (s.interpreter_storage)
        tflite::MicroInterpreter(model, *resolver, s.arena, sizeof(s.arena));
    if (s.interpreter->AllocateTensors() != kTfLiteOk) return false;
    s.input = s.interpreter->input(0);
    s.output = s.interpreter->output(0);
    if (!s.input || !s.output || s.input->type != kTfLiteInt8 || s.output->type != kTfLiteInt8 ||
        s.input->bytes != kFrames * kBands || s.output->bytes != 2 ||
        s.input->params.scale <= 0.0f || s.output->params.scale <= 0.0f) return false;
    const auto *dims = s.input->dims;
    if (dims->size != 4 || dims->data[0] != 1 || dims->data[1] != kFrames ||
        dims->data[2] != kBands || dims->data[3] != 1) return false;
    s.threshold = kWakeThreshold;
    initialize_frontend(s);
    PR_NOTICE("iScreen: local Kefu Xiaoxiang wake model ready (arena %u bytes)",
              (unsigned int)s.interpreter->arena_used_bytes());
    return true;
}

bool recognize(State &s, const WakeJob &job)
{
    const unsigned int samples = job.count;
    const SYS_TIME_T started = tal_system_get_millisecond();
    const unsigned int count = (samples - kFft) / kHop + 1;
    float peak = 1.0e-4f;
    for (unsigned int frame = 0; frame < count; ++frame) {
        for (unsigned int i = 0; i < kFft; ++i) {
            s.window[i] = (job.samples[frame * kHop + i] / 32768.0f) * s.hann[i];
        }
        kiss_fftr(s.fft, s.window, s.bins);
        for (unsigned int bin = 0; bin < kBins; ++bin) {
            s.power[bin] = s.bins[bin].r * s.bins[bin].r + s.bins[bin].i * s.bins[bin].i;
        }
        for (unsigned int band = 0; band < kBands; ++band) {
            float sum = 0.0f;
            for (unsigned int bin = s.left[band]; bin < s.end[band]; ++bin) {
                sum += s.power[bin] * s.mel[band][bin];
            }
            s.energy[frame][band] = sum;
            peak = fmaxf(peak, sum);
        }
    }

    // TensorFlow clips and takes the logarithm before half-pixel bilinear resizing.
    for (unsigned int frame = 0; frame < count; ++frame) {
        for (float &value : s.energy[frame]) value = logf(fmaxf(value / peak, 1.0e-5f)) / 5.0f + 1.0f;
    }
    for (unsigned int frame = 0; frame < kFrames; ++frame) {
        const float position = fmaxf(0.0f, fminf(count - 1.0f, (frame + 0.5f) * count / kFrames - 0.5f));
        const unsigned int first = (unsigned int)position;
        const unsigned int second = first + 1 < count ? first + 1 : first;
        const float weight = position - first;
        for (unsigned int band = 0; band < kBands; ++band) {
            const float value = s.energy[first][band] + (s.energy[second][band] - s.energy[first][band]) * weight;
            const int q = (int)nearbyintf(value / s.input->params.scale + s.input->params.zero_point);
            s.input->data.int8[frame * kBands + band] = (int8_t)(q < -128 ? -128 : q > 127 ? 127 : q);
        }
    }
    if (s.interpreter->Invoke() != kTfLiteOk) {
        PR_ERR("iScreen KWS: inference failed");
        return false;
    }
    const int score = s.output->data.int8[1];
    PR_INFO("iScreen KWS: score=%d threshold=%d samples=%u ms=%u", score, s.threshold, samples,
            (unsigned int)(tal_system_get_millisecond() - started));
    return score >= s.threshold;
}

void inference_worker(void *arg)
{
    auto &s = *static_cast<State *>(arg);
    for (;;) {
        if (tal_semaphore_wait_forever(s.pending) != OPRT_OK) continue;
        tal_mutex_lock(s.job_mutex);
        if (!s.pending_valid) {
            tal_mutex_unlock(s.job_mutex);
            continue;
        }
        s.active_job = s.pending_job;
        s.pending_valid = false;
        tal_mutex_unlock(s.job_mutex);

        const WakeJob &job = s.active_job;
        if (job.generation == __atomic_load_n(&s.generation, __ATOMIC_ACQUIRE) &&
            job.generation != __atomic_load_n(&s.matched_generation, __ATOMIC_RELAXED) &&
            recognize(s, job)) {
            __atomic_store_n(&s.matched_speech_end, job.speech_end, __ATOMIC_RELAXED);
            __atomic_store_n(&s.matched_generation, job.generation, __ATOMIC_RELEASE);
        }
    }
}

unsigned int ring_index(const State &s, unsigned int chronological)
{
    const unsigned int oldest = s.ring_blocks == kRingBlocks ? s.ring_write : 0U;
    return (oldest + chronological) % kRingBlocks;
}

void submit_segment(State &s, unsigned int first_block, unsigned int last_block)
{
    const unsigned int count = (last_block - first_block) * kBlock;
    bool notify = false;
    tal_mutex_lock(s.job_mutex);
    const bool replacing = s.pending_valid;
    if (replacing) ++s.replaced_segments;
    for (unsigned int block = first_block; block < last_block; ++block) {
        const unsigned int destination = (block - first_block) * kBlock;
        memcpy(s.pending_job.samples + destination,
               s.samples + ring_index(s, block) * kBlock, kBlock * sizeof(int16_t));
    }
    s.pending_job.count = count;
    s.pending_job.generation = __atomic_load_n(&s.generation, __ATOMIC_RELAXED);
    s.pending_job.speech_end = s.stream_bytes - s.quiet_blocks * sizeof(s.block);
    notify = !s.pending_valid;
    s.pending_valid = true;
    const unsigned int replaced = s.replaced_segments;
    tal_mutex_unlock(s.job_mutex);
    if (notify) tal_semaphore_post(s.pending);
    if (replacing && replaced % 10U == 0U) {
        PR_WARN("iScreen KWS: replaced stale inference windows=%u", replaced);
    }
}

void preserve_preroll(State &s)
{
    if (s.ring_blocks < kPreBlocks) {
        s.ring_blocks = 0;
        s.ring_write = 0;
        return;
    }
    const unsigned int first = s.ring_blocks - kPreBlocks;
    int16_t preroll[kPreBlocks * kBlock];
    uint8_t activity[kPreBlocks];
    for (unsigned int block = 0; block < kPreBlocks; ++block) {
        const unsigned int source = ring_index(s, first + block);
        memcpy(preroll + block * kBlock, s.samples + source * kBlock,
               kBlock * sizeof(int16_t));
        activity[block] = s.activity[source];
    }
    memcpy(s.samples, preroll, sizeof(preroll));
    memcpy(s.activity, activity, sizeof(activity));
    s.ring_blocks = kPreBlocks;
    s.ring_write = kPreBlocks;
}

void process_block(State &s)
{
    float energy = 0.0f;
    for (int16_t sample : s.block) {
        const float value = sample / 32768.0f;
        energy += value * value;
    }
    const float level = sqrtf(energy / kBlock);
    const bool loud = level > fmaxf(0.0035f, s.noise * 2.8f);

    memcpy(s.samples + s.ring_write * kBlock, s.block, sizeof(s.block));
    s.activity[s.ring_write] = loud ? 1U : 0U;
    s.ring_write = (s.ring_write + 1U) % kRingBlocks;
    if (s.ring_blocks < kRingBlocks) ++s.ring_blocks;

    if (!s.speech_active) {
        if (!loud) {
            s.noise = 0.93f * s.noise + 0.07f * level;
            return;
        }
        s.speech_active = true;
        s.quiet_blocks = 0;
        s.speech_blocks = 1;
        return;
    }

    ++s.speech_blocks;
    if (loud) {
        s.quiet_blocks = 0;
    } else {
        ++s.quiet_blocks;
    }
    if (s.quiet_blocks < kEndQuietBlocks && s.speech_blocks < kSpeechLimit) return;

    unsigned int first_block = 0;
    while (first_block < s.ring_blocks && !s.activity[ring_index(s, first_block)]) ++first_block;
    unsigned int last_block = s.ring_blocks;
    while (last_block > first_block && !s.activity[ring_index(s, last_block - 1U)]) --last_block;
    if (last_block - first_block >= kMinSpeechBlocks) {
        first_block = first_block > kPreBlocks ? first_block - kPreBlocks : 0U;
        last_block = last_block + kPostBlocks < s.ring_blocks ? last_block + kPostBlocks : s.ring_blocks;
        submit_segment(s, first_block, last_block);
    }
    preserve_preroll(s);
    s.speech_active = false;
    s.quiet_blocks = 0;
    s.speech_blocks = 0;
}

} // namespace

bool iscreen_kefu_wake_reset(void)
{
    if (!state) {
        void *memory = tkl_system_psram_malloc(sizeof(State) + 15U);
        if (!memory) return false;
        auto *candidate = (State *)(((uintptr_t)memory + 15U) & ~(uintptr_t)15U);
        memset(candidate, 0, sizeof(*candidate));
        THREAD_CFG_T cfg{};
        cfg.stackDepth = 12 * 1024;
        cfg.priority = THREAD_PRIO_4;
        cfg.thrdname = (char *)"iscreen_kws";
        cfg.psram_mode = 1;
        if (!configure(*candidate) ||
            tal_mutex_create_init(&candidate->job_mutex) != OPRT_OK ||
            tal_semaphore_create_init(&candidate->pending, 0, 1) != OPRT_OK ||
            tal_thread_create_and_start(&candidate->worker, nullptr, nullptr, inference_worker, candidate, &cfg) != OPRT_OK) {
            if (candidate->pending) tal_semaphore_release(candidate->pending);
            if (candidate->job_mutex) tal_mutex_release(candidate->job_mutex);
            if (candidate->interpreter) candidate->interpreter->~MicroInterpreter();
            if (candidate->fft_memory) tkl_system_psram_free(candidate->fft_memory);
            tkl_system_psram_free(memory);
            return false;
        }
        state = candidate;
        PR_NOTICE("iScreen KWS: continuous latest-window inference worker started");
    }
    iscreen_kefu_wake_gap();
    return true;
}

void iscreen_kefu_wake_gap(void)
{
    if (!state) return;
    // Discard in-flight matches from a previous idle period or discontinuous stream.
    unsigned int generation = __atomic_load_n(&state->generation, __ATOMIC_RELAXED) + 1U;
    if (generation == 0) generation = 1;
    __atomic_store_n(&state->generation, generation, __ATOMIC_RELEASE);
    state->stream_bytes = 0;
    tal_mutex_lock(state->job_mutex);
    state->pending_valid = false;
    tal_mutex_unlock(state->job_mutex);
    state->buffered = 0;
    state->ring_blocks = 0;
    state->ring_write = 0;
    state->quiet_blocks = 0;
    state->speech_blocks = 0;
    state->speech_active = false;
    state->noise = 0.001f;
    memset(state->samples, 0, sizeof(state->samples));
    memset(state->activity, 0, sizeof(state->activity));
}

bool iscreen_kefu_wake_feed(const uint8_t *pcm, size_t bytes)
{
    if (!state) return false;
    while (bytes) {
        size_t take = sizeof(state->block) - state->buffered;
        if (take > bytes) take = bytes;
        memcpy((uint8_t *)state->block + state->buffered, pcm, take);
        state->buffered += take;
        state->stream_bytes += take;
        pcm += take;
        bytes -= take;
        if (state->buffered == sizeof(state->block)) {
            state->buffered = 0;
            process_block(*state);
        }
    }
    return __atomic_load_n(&state->matched_generation, __ATOMIC_ACQUIRE) ==
           __atomic_load_n(&state->generation, __ATOMIC_RELAXED);
}

uint32_t iscreen_kefu_wake_command_bytes(void)
{
    if (!state || __atomic_load_n(&state->matched_generation, __ATOMIC_ACQUIRE) !=
                  __atomic_load_n(&state->generation, __ATOMIC_RELAXED)) return 0;
    return state->stream_bytes - __atomic_load_n(&state->matched_speech_end, __ATOMIC_RELAXED);
}
