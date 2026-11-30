#define ISCREEN_MIC_TEST
#include "../desktop/macos/MicOutput.c"
#include <assert.h>

int main(void)
{
    const uint8_t source[] = {0, 0x80, 0, 0x40};
    struct pcm_ring ring = {0};
    struct converter converter = {.rate = 48000};
    float audio[16];
    push_pcm(&ring, &converter, source, sizeof(source));
    render_pcm(&ring, audio, 8, 2);
    for (unsigned i = 0; i < 6; ++i) assert(audio[i] == -1.0f);
    for (unsigned i = 6; i < 12; ++i) assert(audio[i] == 0.5f);
    for (unsigned i = 12; i < 16; ++i) assert(audio[i] == 0.0f);

    /* Verify fractional conversion, packet boundaries, and wrap-safe overflow. */
    struct converter fractional = {.rate = 44100};
    for (unsigned i = 0; i < 80; ++i) push_pcm(&ring, &fractional, source, sizeof(source));
    assert(atomic_load(&ring.written) - atomic_load(&ring.consumed) == 441);
    atomic_store(&ring.written, UINT32_MAX - 2);
    atomic_store(&ring.consumed, UINT32_MAX - 2);
    for (unsigned i = 0; i < RING_SIZE; ++i) push_pcm(&ring, &converter, source, sizeof(source));
    assert(atomic_load(&ring.written) - atomic_load(&ring.consumed) == RING_SIZE);
    render_pcm(&ring, audio, 8, 2);
    assert(audio[0] == -1.0f && audio[6] == 0.5f && audio[12] == -1.0f);
    struct pcm_ring mono = {0};
    struct converter native = {.rate = 48000};
    for (unsigned i = 0; i < 16; ++i) audio[i] = 7;
    push_pcm(&mono, &native, source, sizeof(source));
    render_pcm(&mono, audio, 8, 1);
    for (unsigned i = 0; i < 3; ++i) assert(audio[i] == -1.0f);
    for (unsigned i = 3; i < 6; ++i) assert(audio[i] == 0.5f);
    for (unsigned i = 6; i < 8; ++i) assert(audio[i] == 0.0f);
    for (unsigned i = 8; i < 16; ++i) assert(audio[i] == 7.0f);
    /* A callback for any other device must be silent and must not consume PCM. */
    struct render_context ctx = {.feed_device = 123, .channels = 1};
    push_pcm(&ctx.ring, &native, source, sizeof(source));
    AudioBufferList output = {.mNumberBuffers = 1, .mBuffers = {{1, 8 * sizeof(float), audio}}};
    for (unsigned i = 0; i < 8; ++i) audio[i] = 7;
    assert(render(456, NULL, NULL, NULL, &output, NULL, &ctx) == noErr);
    for (unsigned i = 0; i < 8; ++i) assert(audio[i] == 0);
    assert(atomic_load(&ctx.ring.consumed) == 0);
    assert(atomic_load(&ctx.ring.rendered) == 0);
    assert(render(123, NULL, NULL, NULL, &output, NULL, &ctx) == noErr);
    for (unsigned i = 0; i < 3; ++i) assert(audio[i] == -1.0f);
    for (unsigned i = 3; i < 6; ++i) assert(audio[i] == 0.5f);
    for (unsigned i = 6; i < 8; ++i) assert(audio[i] == 0);
    assert(atomic_load(&ctx.ring.rendered) == 1);

    /* Reject an unexpected output format and clear all buffers, not just the first. */
    push_pcm(&ctx.ring, &native, source, sizeof(source));
    const uint32_t consumed = atomic_load(&ctx.ring.consumed);
    output.mBuffers[0].mNumberChannels = 2;
    assert(render(123, NULL, NULL, NULL, &output, NULL, &ctx) == noErr);
    for (unsigned i = 0; i < 8; ++i) assert(audio[i] == 0);
    assert(atomic_load(&ctx.ring.consumed) == consumed);
    struct { UInt32 count; AudioBuffer buffers[2]; } multiple = {
        2, {{1, 4 * sizeof(float), audio}, {1, 4 * sizeof(float), audio + 4}}
    };
    for (unsigned i = 0; i < 8; ++i) audio[i] = 7;
    assert(render(123, NULL, NULL, NULL, (AudioBufferList *)&multiple, NULL, &ctx) == noErr);
    for (unsigned i = 0; i < 8; ++i) assert(audio[i] == 0);
    assert(atomic_load(&ctx.ring.consumed) == consumed);
    assert(render(123, NULL, NULL, NULL, NULL, NULL, &ctx) == noErr);
    assert(atomic_load(&ctx.ring.consumed) == consumed);
    puts("PASS PCM conversion and device-bound output: wrong device/layout stays silent, queued PCM preserved");
}
