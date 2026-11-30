/* Feed signed 16-bit mono IS2 PCM directly to the iScreen HAL feed.
 * Device-bound IOProcs cannot follow a changed default output to a speaker.
 * Never install a driver or touch Core Audio preferences here. */
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SOURCE_RATE 16000u
#define RING_SIZE 8192u
#define ISCREEN_DEVICE_NAME "iScreen 麦克风"

struct route {
    AudioDeviceID feed_device;
    UInt32 channels;
    const char *name;
};

struct pcm_ring {
    _Atomic uint32_t written, consumed, rendered;
    float samples[RING_SIZE];
};

struct converter {
    uint32_t rate, phase;
};

/* Single producer and single consumer. Drop bursts on overflow; never block the render thread. */
static void push_pcm(struct pcm_ring *ring, struct converter *conv, const uint8_t *bytes, size_t size)
{
    uint32_t write = atomic_load_explicit(&ring->written, memory_order_relaxed);
    uint32_t read_position = atomic_load_explicit(&ring->consumed, memory_order_acquire);
    for (size_t i = 0; i + 1 < size; i += 2) {
        uint32_t raw = (uint32_t)bytes[i] | ((uint32_t)bytes[i + 1] << 8);
        float sample = ((int32_t)raw - (raw >= 32768u ? 65536 : 0)) / 32768.0f;
        conv->phase += conv->rate;
        while (conv->phase >= SOURCE_RATE) {
            conv->phase -= SOURCE_RATE;
            if (write - read_position < RING_SIZE) ring->samples[write++ & (RING_SIZE - 1)] = sample;
        }
    }
    atomic_store_explicit(&ring->written, write, memory_order_release);
}

static void render_pcm(struct pcm_ring *ring, float *out, UInt32 frames, UInt32 channels)
{
    uint32_t read_position = atomic_load_explicit(&ring->consumed, memory_order_relaxed);
    uint32_t write = atomic_load_explicit(&ring->written, memory_order_acquire);
    for (UInt32 i = 0; i < frames; ++i) {
        const float sample = (read_position == write) ? 0.0f : ring->samples[read_position++ & (RING_SIZE - 1)];
        *out++ = sample;
        if (channels == 2) *out++ = sample;
    }
    atomic_store_explicit(&ring->consumed, read_position, memory_order_release);
}

struct render_context {
    struct pcm_ring ring;
    AudioDeviceID feed_device;
    UInt32 channels;
};

static OSStatus render(AudioObjectID device, const AudioTimeStamp *now,
                       const AudioBufferList *input, const AudioTimeStamp *input_time,
                       AudioBufferList *output, const AudioTimeStamp *output_time, void *context)
{
    (void)now;
    (void)input;
    (void)input_time;
    (void)output_time;
    struct render_context *ctx = context;
    /* Silence first, including any unexpected extra buffers. Never consume microphone
     * samples if Core Audio invokes this callback for a different device or layout. */
    if (output) {
        for (UInt32 i = 0; i < output->mNumberBuffers; ++i) {
            if (output->mBuffers[i].mData) memset(output->mBuffers[i].mData, 0, output->mBuffers[i].mDataByteSize);
        }
    }
    if (!output || device != ctx->feed_device || output->mNumberBuffers != 1 ||
        output->mBuffers[0].mNumberChannels != ctx->channels || !output->mBuffers[0].mData ||
        !ctx->channels || output->mBuffers[0].mDataByteSize % (ctx->channels * sizeof(float))) return noErr;
    const UInt32 frames = output->mBuffers[0].mDataByteSize / (ctx->channels * sizeof(float));
    render_pcm(&ctx->ring, output->mBuffers[0].mData, frames, ctx->channels);
    atomic_fetch_add_explicit(&ctx->ring.rendered, 1, memory_order_release);
    return noErr;
}

#ifndef ISCREEN_MIC_TEST
static OSStatus get_device(AudioObjectID id, AudioObjectPropertySelector selector, UInt32 size, void *value)
{
    const AudioObjectPropertyAddress addr = {selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 received = size;
    const OSStatus status = AudioObjectGetPropertyData(id, &addr, 0, NULL, &received, value);
    return status == noErr && received != size ? kAudioHardwareBadPropertySizeError : status;
}

static AudioObjectID translate(AudioObjectID owner, AudioObjectPropertySelector selector, CFStringRef key)
{
    AudioObjectID result = kAudioObjectUnknown;
    const AudioObjectPropertyAddress address = {selector, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(result);
    if (AudioObjectGetPropertyData(owner, &address, sizeof(key), &key, &size, &result) != noErr || size != sizeof(result))
        return kAudioObjectUnknown;
    return result;
}

static bool live_virtual_device(AudioDeviceID device)
{
    UInt32 transport = 0, alive = 0;
    return device != kAudioObjectUnknown &&
        get_device(device, kAudioDevicePropertyTransportType, sizeof(transport), &transport) == noErr &&
        transport == kAudioDeviceTransportTypeVirtual &&
        get_device(device, kAudioDevicePropertyDeviceIsAlive, sizeof(alive), &alive) == noErr && alive;
}

static AudioDeviceID iscreen_feed(void)
{
    const AudioObjectID plugin = translate(kAudioObjectSystemObject, kAudioHardwarePropertyTranslateBundleIDToPlugIn,
                                           CFSTR("dev.iscreen.virtual-mic"));
    if (plugin == kAudioObjectUnknown) return kAudioObjectUnknown;
    const AudioDeviceID input = translate(plugin, kAudioPlugInPropertyTranslateUIDToDevice, CFSTR("dev.iscreen.virtual-mic.input.v1"));
    const AudioDeviceID feed = translate(plugin, kAudioPlugInPropertyTranslateUIDToDevice, CFSTR("dev.iscreen.virtual-mic.feed.v1"));
    UInt32 feed_hidden = 0, input_hidden = 1;
    if (input == feed || !live_virtual_device(input) || !live_virtual_device(feed) ||
        get_device(input, kAudioDevicePropertyIsHidden, sizeof(input_hidden), &input_hidden) != noErr || input_hidden ||
        get_device(feed, kAudioDevicePropertyIsHidden, sizeof(feed_hidden), &feed_hidden) != noErr || !feed_hidden)
        return kAudioObjectUnknown;
    return feed;
}

static struct route find_route(void)
{
    const AudioDeviceID native = iscreen_feed();
    if (native != kAudioObjectUnknown) return (struct route){native, 1, ISCREEN_DEVICE_NAME};
    return (struct route){0};
}

static bool session_interactive(void)
{
    if (CGDisplayIsAsleep(CGMainDisplayID())) return false;
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session) return false;
    bool allowed = CFDictionaryGetValue(session, kCGSessionOnConsoleKey) == kCFBooleanTrue &&
        CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked")) != kCFBooleanTrue;
    CFRelease(session);
    return allowed;
}

static bool on_route(const struct route *route, Float64 rate)
{
    Float64 actual_rate = 0;
    const AudioObjectPropertyAddress streams = {kAudioDevicePropertyStreams,
        kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    AudioStreamID stream = kAudioObjectUnknown;
    UInt32 size = sizeof(stream);
    AudioStreamBasicDescription format;
    /* No fallback: only the same hidden feed and its mono Float32 stream are valid.
     * Direct device IO does not perform the format conversion that AUHAL did. */
    return iscreen_feed() == route->feed_device &&
        get_device(route->feed_device, kAudioDevicePropertyNominalSampleRate, sizeof(actual_rate), &actual_rate) == noErr &&
        actual_rate == rate &&
        AudioObjectGetPropertyData(route->feed_device, &streams, 0, NULL, &size, &stream) == noErr &&
        size == sizeof(stream) &&
        get_device(stream, kAudioStreamPropertyVirtualFormat, sizeof(format), &format) == noErr &&
        format.mSampleRate == rate && format.mFormatID == kAudioFormatLinearPCM &&
        format.mFormatFlags == kAudioFormatFlagsNativeFloatPacked &&
        format.mChannelsPerFrame == route->channels && format.mBitsPerChannel == 32 &&
        format.mBytesPerFrame == route->channels * sizeof(float) &&
        format.mFramesPerPacket == 1 && format.mBytesPerPacket == format.mBytesPerFrame;
}

static uint64_t millis(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static int stream_route(const struct route *route, bool *reported_ready)
{
    const AudioDeviceID device = route->feed_device;
    if (device == kAudioObjectUnknown || !session_interactive()) return 2;
    Float64 rate = 0;
    if (get_device(device, kAudioDevicePropertyNominalSampleRate, sizeof(rate), &rate) != noErr ||
        rate != 48000 || route->channels != 1 || !on_route(route, rate)) return 2;

    struct render_context ctx = {.feed_device = device, .channels = route->channels};
    struct converter conv = {.rate = (uint32_t)rate};
    AudioDeviceIOProcID io = NULL;
    int result = 2;
    bool started = false;
    if (AudioDeviceCreateIOProcID(device, render, &ctx, &io) != noErr) return 2;
    if (!on_route(route, rate) || AudioDeviceStart(device, io) != noErr) goto done;
    started = true;
    uint64_t started_at = millis();
    while (!atomic_load_explicit(&ctx.ring.rendered, memory_order_acquire) && millis() - started_at < 400) {
        const struct timespec pause = {0, 5000000};
        nanosleep(&pause, NULL);
    }
    uint32_t rendered = atomic_load_explicit(&ctx.ring.rendered, memory_order_acquire);
    if (!rendered || !session_interactive() || !on_route(route, rate)) goto done;
    uint64_t last_render = millis();
    *reported_ready = true;
    if (printf("READY %s\n", route->name) < 0 || fflush(stdout) != 0) goto done;

    uint8_t data[2049];
    size_t tail = 0;
    struct pollfd current = {STDIN_FILENO, POLLIN, 0};
    uint64_t check_at = last_render;
    for (;;) {
        int available = poll(&current, 1, 100);
        if (available < 0 && errno == EINTR) continue;
        if (available < 0) break;
        const uint64_t now = millis();
        if (now >= check_at) {
            if (!session_interactive() || !on_route(route, rate)) break;
            uint32_t count_rendered = atomic_load_explicit(&ctx.ring.rendered, memory_order_acquire);
            if (count_rendered != rendered) {
                rendered = count_rendered;
                last_render = now;
            } else if (now - last_render > 800) {
                break;
            }
            check_at = now + 100;
        }
        if (!available) continue;
        ssize_t length = read(STDIN_FILENO, data + tail, sizeof(data) - tail);
        if (length < 0 && errno == EINTR) continue;
        if (length <= 0) { result = length == 0 ? 0 : 2; break; }
        size_t count = (size_t)length + tail;
        push_pcm(&ctx.ring, &conv, data, count);
        tail = count % 2;
        if (tail) data[0] = data[count - 1];
    }
done:
    if (started) AudioDeviceStop(device, io);
    AudioDeviceDestroyIOProcID(device, io);
    return result;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    if (strcmp(argv[1], "--discover") && strcmp(argv[1], "--stream")) return 2;
    const struct route preferred = find_route();
    if (!strcmp(argv[1], "--discover")) {
        if (preferred.name) puts(preferred.name);
        return 0;
    }

    bool ready = false;
    return stream_route(&preferred, &ready);
}
#endif
