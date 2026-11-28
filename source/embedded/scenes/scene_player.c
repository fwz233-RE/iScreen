#include "iscreen_scene_player.h"

#include <string.h>

#include "tal_api.h"
#include "tkl_memory.h"

#if ISCREEN_SCENE_PERFORMANCE_VOTE
#include "modules/pm.h"
#endif

/* Up to one second of already generated frames can cover the next scene's
 * initialization while the display continues to consume the current scene. */
#define QUEUE_DEPTH 32U
#define STARTUP_BUFFER_FRAMES (QUEUE_DEPTH / 2U)
#define FRAME_US 1000000U

typedef struct {
    iscreen_scene_frame_t frame;
    uint8_t grid[ISCREEN_SCENE_BYTES];
} scene_slot_t;

static struct {
    SEM_HANDLE free_slots;
    THREAD_HANDLE thread;
    scene_slot_t *slots;
    uint8_t *ends;
    void *state;
    uint16_t *order;
    unsigned int written;
    unsigned int read;
} player;

static scene_slot_t *reserve_slot(void)
{
    while (tal_semaphore_wait_forever(player.free_slots) != OPRT_OK) {}
    return &player.slots[__atomic_load_n(&player.written, __ATOMIC_RELAXED) % QUEUE_DEPTH];
}

static void publish_slot(void)
{
    __atomic_add_fetch(&player.written, 1U, __ATOMIC_RELEASE);
}

const uint8_t *iscreen_scene_player_peek(iscreen_scene_frame_t *frame)
{
    const unsigned int read = __atomic_load_n(&player.read, __ATOMIC_RELAXED);
    const unsigned int available = __atomic_load_n(&player.written, __ATOMIC_ACQUIRE) - read;
    if (!available) return NULL;
    const scene_slot_t *slot = &player.slots[read % QUEUE_DEPTH];
    /* Buffer before the first scene starts so a nearly real-time renderer can
     * still finish far enough ahead to prepare the first transition. */
    if (!read && slot->frame.kind == ISCREEN_SCENE_FIRST && available < STARTUP_BUFFER_FRAMES)
        return NULL;
    *frame = slot->frame;
    return slot->grid;
}

void iscreen_scene_player_consume(void)
{
    __atomic_add_fetch(&player.read, 1U, __ATOMIC_RELAXED);
    tal_semaphore_post(player.free_slots);
}

static uint16_t read_color(const uint8_t *dot)
{
    return dot[0] ? (uint16_t)(dot[1] | (uint16_t)dot[2] << 8) : 0U;
}

static unsigned int blend(unsigned int a, unsigned int b, unsigned int weight)
{
    return (a * (256U - weight) + b * weight + 128U) >> 8;
}

static void transition_slot(uint8_t *output, const uint8_t *from, const uint8_t *to, unsigned int step)
{
    if (step == ISCREEN_SCENE_FADE_FRAMES) {
        memcpy(output, to, ISCREEN_SCENE_BYTES);
        return;
    }
    unsigned int w = step * (256U / ISCREEN_SCENE_FADE_FRAMES);
    w = w * w * (768U - 2U * w) >> 16;
    for (unsigned int offset = 0; offset < ISCREEN_SCENE_BYTES; offset += 3U) {
        const unsigned int a = read_color(from + offset), b = read_color(to + offset);
        const unsigned int r = blend(a >> 11, b >> 11, w);
        const unsigned int g = blend((a >> 5) & 63U, (b >> 5) & 63U, w);
        const unsigned int v = (r << 11) | (g << 5) | blend(a & 31U, b & 31U, w);
        output[offset] = (uint8_t)blend(from[offset], to[offset], w);
        output[offset + 1U] = (uint8_t)v;
        output[offset + 2U] = (uint8_t)(v >> 8);
    }
}

static void scene_worker(void *arg)
{
    (void)arg;
    uint8_t *const tail = player.ends;
    uint8_t *const first = player.ends + ISCREEN_SCENE_BYTES;
    size_t position = 0;
    const iscreen_scene_entry_t *entry = &iscreen_scenes[player.order[position]];
    PR_INFO("iScreen: native scene %s preparing", entry->program->id);
    entry->program->reset(player.state);
    PR_INFO("iScreen: native scene %s rendering first frame", entry->program->id);
    if (!entry->program->render(player.state, 0U, first)) goto failed;
    for (;;) {
        const uint32_t frame_count = (uint32_t)(((uint64_t)entry->duration_ms * ISCREEN_SCENE_FPS + 999U) / 1000U);
        for (uint32_t index = 0; index <= frame_count; ++index) {
            scene_slot_t *slot = reserve_slot();
            const SYS_TIME_T begun = tal_system_get_millisecond();
            const bool terminal = index == frame_count;
            const uint32_t time_us = terminal ? entry->duration_ms * 1000U - 1U :
                (uint32_t)(((uint64_t)index * FRAME_US + ISCREEN_SCENE_FPS - 1U) / ISCREEN_SCENE_FPS);
            if (!index) memcpy(slot->grid, first, ISCREEN_SCENE_BYTES);
            else if (!entry->program->render(player.state, time_us, slot->grid)) goto failed;
            if (terminal) memcpy(tail, slot->grid, ISCREEN_SCENE_BYTES);
            slot->frame = (iscreen_scene_frame_t){entry, index,
                terminal ? ISCREEN_SCENE_LAST : index ? ISCREEN_SCENE_FRAME : ISCREEN_SCENE_FIRST,
                (uint32_t)(tal_system_get_millisecond() - begun)};
            publish_slot();
        }
        PR_INFO("iScreen: scene heap SRAM minimum %ld, PSRAM free %ld bytes",
                (long)tkl_system_get_minimum_heap_size(),
                (long)tkl_system_psram_get_free_heap_size());
        position = (position + 1U) % iscreen_scene_count;
        entry = &iscreen_scenes[player.order[position]];
        PR_INFO("iScreen: native scene %s preparing", entry->program->id);
        const SYS_TIME_T reset_started = tal_system_get_millisecond();
        entry->program->reset(player.state);
        PR_INFO("iScreen: native scene %s rendering first frame", entry->program->id);
        const SYS_TIME_T begun = tal_system_get_millisecond();
        if (!entry->program->render(player.state, 0U, first)) goto failed;
        const uint32_t first_ms = (uint32_t)(tal_system_get_millisecond() - begun);
        PR_INFO("iScreen: native scene %s prepared, reset %lu ms, first render %lu ms",
                entry->program->id, (unsigned long)(begun - reset_started), (unsigned long)first_ms);
        for (unsigned int step = 1U; step <= ISCREEN_SCENE_FADE_FRAMES; ++step) {
            scene_slot_t *slot = reserve_slot();
            const SYS_TIME_T fade_started = tal_system_get_millisecond();
            transition_slot(slot->grid, tail, first, step);
            slot->frame = (iscreen_scene_frame_t){entry, step,
                step == ISCREEN_SCENE_FADE_FRAMES ? ISCREEN_SCENE_TRANSITION_END : ISCREEN_SCENE_TRANSITION,
                (uint32_t)(tal_system_get_millisecond() - fade_started) + (step == 1U ? first_ms : 0U)};
            publish_slot();
        }
    }
failed:
    PR_ERR("iScreen: native scene stopped on render error (%s)", entry->program->id);
}

#ifdef ISCREEN_NATIVE_QA_FIRST
static bool prioritize_qa_scenes(void)
{
    size_t position = 0;
    const char *id = ISCREEN_NATIVE_QA_FIRST;
    while (*id) {
        const char *separator = strchr(id, ',');
        const size_t length = separator ? (size_t)(separator - id) : strlen(id);
        size_t slot = position;
        while (slot < iscreen_scene_count) {
            const char *candidate = iscreen_scenes[player.order[slot]].program->id;
            if (strlen(candidate) == length && memcmp(candidate, id, length) == 0) break;
            ++slot;
        }
        if (slot == iscreen_scene_count) {
            PR_ERR("iScreen: QA scene not found or repeated (%.*s)", (int)length, id);
            return false;
        }
        const uint16_t index = player.order[slot];
        memmove(player.order + position + 1, player.order + position,
                (slot - position) * sizeof(*player.order));
        player.order[position++] = index;
        if (!separator) break;
        id = separator + 1;
    }
    PR_INFO("iScreen: native QA order starts with %s", ISCREEN_NATIVE_QA_FIRST);
    return true;
}
#endif

bool iscreen_scene_player_start(void)
{
    if (!iscreen_scene_count || iscreen_scene_count > UINT16_MAX) return false;
    size_t state_bytes = 1U;
    for (size_t i = 0; i < iscreen_scene_count; ++i) {
        const iscreen_scene_entry_t *entry = &iscreen_scenes[i];
        if (!entry->duration_ms || entry->duration_ms > UINT32_MAX / 1000U || !entry->program ||
            !entry->program->reset || !entry->program->render) return false;
        if (entry->program->state_bytes > state_bytes) state_bytes = entry->program->state_bytes;
    }
    player.state = tkl_system_psram_malloc(state_bytes);
    player.order = tkl_system_psram_malloc(iscreen_scene_count * sizeof(*player.order));
    player.slots = tkl_system_psram_malloc(QUEUE_DEPTH * sizeof(*player.slots));
    player.ends = tkl_system_psram_malloc(2U * ISCREEN_SCENE_BYTES);
    if (!player.state || !player.order || !player.slots || !player.ends ||
        tal_semaphore_create_init(&player.free_slots, QUEUE_DEPTH, QUEUE_DEPTH) != OPRT_OK) goto failed;

    for (size_t i = 0; i < iscreen_scene_count; ++i) player.order[i] = (uint16_t)i;
    for (size_t size = iscreen_scene_count; size > 1U; --size) {
        const size_t other = (unsigned int)tal_system_get_random((uint32_t)size) % size;
        const uint16_t value = player.order[size - 1U];
        player.order[size - 1U] = player.order[other];
        player.order[other] = value;
    }
#ifdef ISCREEN_NATIVE_QA_FIRST
    if (!prioritize_qa_scenes()) goto failed;
#endif
#if ISCREEN_SCENE_PERFORMANCE_VOTE
    const bk_err_t performance = bk_pm_module_vote_cpu_freq(PM_DEV_ID_DISP, PM_CPU_FRQ_320M);
    PR_INFO("iScreen: native display performance request result %d", (int)performance);
#endif
    THREAD_CFG_T cfg = {.stackDepth = 12 * 1024, .priority = THREAD_PRIO_3, .thrdname = "iscreen_scene"};
    if (tal_thread_create_and_start(&player.thread, NULL, NULL, scene_worker, NULL, &cfg) != OPRT_OK) {
#if ISCREEN_SCENE_PERFORMANCE_VOTE
        if (performance == BK_OK) bk_pm_module_vote_cpu_freq(PM_DEV_ID_DISP, PM_CPU_FRQ_DEFAULT);
#endif
        goto failed;
    }
    PR_NOTICE("iScreen: native scene playlist %u items, manifest %s, state %lu bytes, queue %lu bytes",
              (unsigned int)iscreen_scene_count, iscreen_scene_manifest_hash, (unsigned long)state_bytes,
              (unsigned long)(QUEUE_DEPTH * sizeof(*player.slots) + 2U * ISCREEN_SCENE_BYTES));
    return true;
failed:
    if (player.free_slots) tal_semaphore_release(player.free_slots);
    if (player.ends) tkl_system_psram_free(player.ends);
    if (player.slots) tkl_system_psram_free(player.slots);
    if (player.order) tkl_system_psram_free(player.order);
    if (player.state) tkl_system_psram_free(player.state);
    memset(&player, 0, sizeof(player));
    return false;
}
