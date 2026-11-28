/* Host replay of the target's C/C++ renderers. Emits a few raw grids for comparison. */
#include "iscreen_scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

static bool replay(const iscreen_scene_entry_t *entry, bool all_frames)
{
    const iscreen_scene_program_t *program = entry->program;
    void *state = calloc(1, program->state_bytes ? program->state_bytes : 1);
    if (!state) return false;
    program->reset(state);
    const unsigned int count = (entry->duration_ms * ISCREEN_SCENE_FPS + 999U) / 1000U;
    const unsigned int samples[] = {0, 1, count / 4U, count / 2U, 3U * count / 4U, count - 1U, count};
    size_t sample = 0;
    bool ok = true;
    uint8_t grid[ISCREEN_SCENE_BYTES];
    for (unsigned int i = 0; i <= count; ++i) {
        const uint32_t us = i == count ? entry->duration_ms * 1000U - 1U :
            (uint32_t)(((uint64_t)i * 1000000U + ISCREEN_SCENE_FPS - 1U) / ISCREEN_SCENE_FPS);
        if (!program->render(state, us, grid)) { ok = false; break; }
        if (all_frames || (sample < sizeof(samples) / sizeof(samples[0]) && i == samples[sample])) {
            if (fwrite(grid, 1, sizeof(grid), stdout) != sizeof(grid)) { ok = false; break; }
            ++sample;
        }
    }
    free(state);
    return ok;
}

/* The device reuses a single PSRAM workspace across scenes. Verify that a
 * renderer's initial frames do not depend on what the last scene left there. */
static bool verify_resets(void)
{
    size_t capacity = 1;
    for (size_t i = 0; i < iscreen_scene_count; ++i) {
        const size_t bytes = iscreen_scenes[i].program->state_bytes;
        if (bytes > capacity) capacity = bytes;
    }
    void *clean = malloc(capacity), *dirty = malloc(capacity);
    if (!clean || !dirty) { free(clean); free(dirty); return false; }
    bool ok = true;
    uint8_t expected[ISCREEN_SCENE_BYTES], actual[ISCREEN_SCENE_BYTES];
    for (size_t i = 0; i < iscreen_scene_count; ++i) {
        const iscreen_scene_program_t *program = iscreen_scenes[i].program;
        memset(clean, 0, capacity);
        memset(dirty, 0xa5, capacity);
        program->reset(clean);
        program->reset(dirty);
        for (unsigned int frame = 0; frame < 3; ++frame) {
            const uint32_t us = (frame * 1000000U + ISCREEN_SCENE_FPS - 1U) / ISCREEN_SCENE_FPS;
            if (!program->render(clean, us, expected) || !program->render(dirty, us, actual) ||
                memcmp(expected, actual, sizeof expected) != 0) {
                fprintf(stderr, "Scene %s reset changed frame %u in reused workspace\n", program->id, frame);
                ok = false;
                break;
            }
        }
    }
    free(clean);
    free(dirty);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--verify-resets") == 0) {
        return verify_resets() ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (argc == 2 && strcmp(argv[1], "--list") == 0) {
        for (size_t i = 0; i < iscreen_scene_count; ++i) {
            printf("%s %lu\n", iscreen_scenes[i].program->id, (unsigned long)iscreen_scenes[i].duration_ms);
        }
        return EXIT_SUCCESS;
    }
    const bool all_frames = argc == 3 && strcmp(argv[2], "--all") == 0;
    if (argc != 2 && !all_frames) return EXIT_FAILURE;
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    for (size_t i = 0; i < iscreen_scene_count; ++i) {
        if (strcmp(iscreen_scenes[i].program->id, argv[1]) == 0) {
            return replay(&iscreen_scenes[i], all_frames) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    return EXIT_FAILURE;
}
