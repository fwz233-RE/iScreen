#include "iscreen_ascii.h"

#if ISCREEN_NATIVE_SCENES
#include "iscreen_scene_player.h"
#endif

#include <math.h>
#include <string.h>

#include "tal_api.h"
#include "tdl_display_manage.h"

#define ART_SIDE 466
#define CENTER (ART_SIDE / 2)
#define ROTATION_SCALE 256
#define GRID_SIDE 64U
#define ART_TIMER_MS 5U
#define CARD_FRAME_MS 33U
#define BRIGHTNESS_INTERVAL_MS 10U
#define BRIGHTNESS_TRANSITION_MS 180U
#define MIC_HOLD_MS 40U
#define BRIGHTNESS_SCALE 256U
#define THINKING_PERIOD_MS 2700U
#define PLAYING_PERIOD_MS 650U
#define PLAYING_RISE_MS 210U
#define CARD_QUEUE_CAP 4U
#define ACK_RING_CAP 8U

static lv_timer_t *timer;
static TDL_DISP_HANDLE_T display;
static TDL_DISP_FRAME_BUFF_T *framebuffer;
static bool swap_pixels;
static unsigned int transfer_busy;
static uint32_t last_transfer_tick, transfer_gap;
static uint16_t grid_center[GRID_SIDE];
static uint8_t grid_left[GRID_SIDE], grid_end[GRID_SIDE];
static unsigned int phase = ISCREEN_ART_DIM;
static unsigned int mic_peak;
static iscreen_art_phase_t visible_phase = ISCREEN_ART_DIM;
static uint32_t phase_started, last_mic_tick;
static unsigned int brightness_fixed = 100U * BRIGHTNESS_SCALE;
static unsigned int phase_start_brightness = 100U * BRIGHTNESS_SCALE;
static unsigned int mic_target = BRIGHTNESS_SCALE, mic_envelope = BRIGHTNESS_SCALE;
static uint32_t last_brightness_tick, last_brightness_write;
static uint8_t last_brightness = UINT8_MAX;
static int sine, cosine = ROTATION_SCALE;
static int32_t rotation_tenths;
static uint8_t dot_extent[64][32];
static int16_t clip_left[ART_SIDE], clip_right[ART_SIDE];
static unsigned int sample_draw_ms;

/* Unified notification card & photo demo scheduler state */
static MUTEX_HANDLE card_mutex;
static bool cards_ready;
static iscreen_display_mode_t current_mode = ISCREEN_DISPLAY_MODE_ART;
static iscreen_card_spec_t card_queue[CARD_QUEUE_CAP];
static uint8_t card_queue_len;
static bool card_active;
static bool card_dismiss_requested;
static iscreen_card_spec_t active_spec;
static uint32_t card_started_tick;
static uint32_t last_card_draw_tick;

/* Photo demo mode state */
static unsigned int demo_card;
static uint32_t demo_started_tick;
static uint32_t demo_held_ms;
static bool demo_paused;

/* Bounded lock-protected ACK ring drained by the UART thread */
static struct {
    uint32_t id;
    uint8_t status;
} ack_ring[ACK_RING_CAP];
static uint8_t ack_head, ack_count;

#if ISCREEN_NATIVE_SCENES
static iscreen_scene_frame_t native_inflight;
static bool native_pending, native_started, native_late;
static uint32_t native_previous_tick, native_sample_tick, native_submitted_tick;
static uint32_t native_next_displayed_index, native_fade_first_gap, native_fade_max_gap;
static uint64_t native_now_us, native_due_us, native_scene_started_us;
static unsigned int native_sample_frames, native_missed, native_failures, native_black;
static unsigned int native_generate_max, native_dma_max, native_gap_max, native_cadence;
#endif

static bool is_voice_active(iscreen_art_phase_t p)
{
    return p == ISCREEN_ART_LISTENING || p == ISCREEN_ART_THINKING || p == ISCREEN_ART_PLAYING;
}

static void push_ack_locked(uint32_t event_id, uint8_t st)
{
    if (!event_id) return;
    if (ack_count == ACK_RING_CAP) {
        ack_head = (uint8_t)((ack_head + 1U) % ACK_RING_CAP);
        --ack_count;
    }
    const uint8_t slot = (uint8_t)((ack_head + ack_count) % ACK_RING_CAP);
    ack_ring[slot].id = event_id;
    ack_ring[slot].status = st;
    ++ack_count;
}

static uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | (uint16_t)data[1] << 8;
}

static float ease(float x)
{
    return x * x * (3.0f - 2.0f * x);
}

static unsigned int brightness_target(uint32_t now, uint32_t interval, uint32_t elapsed)
{
    if (!is_voice_active(visible_phase) &&
        (current_mode == ISCREEN_DISPLAY_MODE_PHOTO_DEMO || card_active)) {
        return 100U * BRIGHTNESS_SCALE;
    }
    switch (visible_phase) {
    case ISCREEN_ART_LISTENING: {
        const unsigned int sample = __atomic_exchange_n(&mic_peak, 0U, __ATOMIC_RELAXED);
        if (sample) {
            const unsigned int signal = sample > 91U ? sample - 91U : 0U;
            const unsigned int rise = 100U * signal / (signal + 420U);
            mic_target = (1U + (rise < 98U ? rise : 98U)) * BRIGHTNESS_SCALE;
            last_mic_tick = now;
        } else if (now - last_mic_tick >= MIC_HOLD_MS) {
            mic_target = BRIGHTNESS_SCALE;
        }
        const int delta = (int)mic_target - (int)mic_envelope;
        const int smoothing = delta > 0 ? 30 : 125;
        mic_envelope = (unsigned int)((int)mic_envelope + delta * (int)interval / ((int)interval + smoothing));
        return mic_envelope;
    }
    case ISCREEN_ART_THINKING: {
        const float angle = (elapsed % THINKING_PERIOD_MS) * (6.2831853f / THINKING_PERIOD_MS);
        return (unsigned int)((1.0f + (1.0f - cosf(angle)) * 49.0f) * BRIGHTNESS_SCALE);
    }
    case ISCREEN_ART_PLAYING: {
        const uint32_t position = elapsed % PLAYING_PERIOD_MS;
        const float ramp = position < PLAYING_RISE_MS ? (float)position / PLAYING_RISE_MS :
                           (float)(PLAYING_PERIOD_MS - position) / (PLAYING_PERIOD_MS - PLAYING_RISE_MS);
        return (unsigned int)((1.0f + 98.0f * ease(ramp)) * BRIGHTNESS_SCALE);
    }
    case ISCREEN_ART_IDLE:
        return 100U * BRIGHTNESS_SCALE;
    default:
        return 36U * BRIGHTNESS_SCALE;
    }
}

static void advance_brightness(uint32_t now)
{
    uint32_t interval = now - last_brightness_tick;
    if (interval < BRIGHTNESS_INTERVAL_MS) return;
    last_brightness_tick = now;
    if (interval > 100U) interval = 100U;

    const iscreen_art_phase_t current = iscreen_ascii_phase();
    if (current != visible_phase) {
        visible_phase = current;
        phase_started = now;
        phase_start_brightness = brightness_fixed;
        mic_target = mic_envelope = BRIGHTNESS_SCALE;
    }
    const uint32_t elapsed = now - phase_started;
    const uint32_t pulse_elapsed = elapsed > BRIGHTNESS_TRANSITION_MS ? elapsed - BRIGHTNESS_TRANSITION_MS : 0U;
    const unsigned int target = brightness_target(now, interval, pulse_elapsed);
    if (elapsed < BRIGHTNESS_TRANSITION_MS) {
        const float mix = ease((float)elapsed / BRIGHTNESS_TRANSITION_MS);
        brightness_fixed = (unsigned int)(phase_start_brightness * (1.0f - mix) + target * mix);
    } else {
        brightness_fixed = target;
    }
}

static void write_brightness(uint32_t now)
{
    if (now - last_brightness_write < BRIGHTNESS_INTERVAL_MS) return;
    const uint8_t brightness = (uint8_t)((brightness_fixed + BRIGHTNESS_SCALE / 2U) / BRIGHTNESS_SCALE);
    if (brightness != last_brightness && tdl_disp_set_brightness(display, brightness) == OPRT_OK) {
        last_brightness = brightness;
        last_brightness_write = now;
    }
}

static void draw_dot(uint16_t *pixels, int x, int y, unsigned int diameter, uint16_t color)
{
    const int cx = (CENTER * ROTATION_SCALE + ROTATION_SCALE / 2 + x * cosine - y * sine) / ROTATION_SCALE;
    const int cy = (CENTER * ROTATION_SCALE + ROTATION_SCALE / 2 + x * sine + y * cosine) / ROTATION_SCALE;
    if (swap_pixels) color = __builtin_bswap16(color);
    const int radius = (int)(diameter / 2U);
    for (int dy = -radius; dy <= radius; ++dy) {
        const int row = cy + dy;
        if (row < 0 || row >= ART_SIDE) continue;
        const int half_width = dot_extent[diameter][dy < 0 ? -dy : dy];
        int left = cx - half_width, right = cx + half_width;
        if (left < clip_left[row]) left = clip_left[row];
        if (right > clip_right[row]) right = clip_right[row];
        uint16_t *line = pixels + row * ART_SIDE;
        for (int col = left; col <= right; ++col) line[col] = color;
    }
}

static uint16_t blend_color(uint16_t a, uint16_t b, unsigned int weight)
{
    const unsigned int inverse = 256U - weight;
    const unsigned int red = ((a >> 11) * inverse + (b >> 11) * weight + 128U) >> 8;
    const unsigned int green = (((a >> 5) & 63U) * inverse + ((b >> 5) & 63U) * weight + 128U) >> 8;
    const unsigned int blue = ((a & 31U) * inverse + (b & 31U) * weight + 128U) >> 8;
    return (uint16_t)((red << 11) | (green << 5) | blue);
}

static bool rasterize(const uint8_t *from, const uint8_t *to, unsigned int weight)
{
    uint16_t *pixels = (uint16_t *)framebuffer->frame;
    memset(pixels, 0, framebuffer->len);
    bool lit = false;
    for (unsigned int row = 0; row < GRID_SIDE; ++row) {
        const int y = (int)grid_center[row] - CENTER;
        for (unsigned int col = grid_left[row]; col < grid_end[row]; ++col) {
            const size_t at = (row * GRID_SIDE + col) * 3U;
            unsigned int diameter = from[at] & 63U;
            uint16_t color = diameter ? read_u16(from + at + 1U) : 0;
            if (to) {
                const unsigned int target = to[at] & 63U;
                if (!diameter && !target) continue;
                diameter = (diameter * (256U - weight) + target * weight + 128U) >> 8;
                color = blend_color(color, target ? read_u16(to + at + 1U) : 0, weight);
            }
            if (!diameter || !color) continue;
            draw_dot(pixels, (int)grid_center[col] - CENTER, y, diameter, color);
            lit = true;
        }
    }
    return lit;
}

static void frame_transferred(TDL_DISP_FRAME_BUFF_T *frame)
{
    (void)frame;
    const uint32_t now = lv_tick_get();
    transfer_gap = last_transfer_tick ? now - last_transfer_tick : 0;
    last_transfer_tick = now;
    __atomic_store_n(&transfer_busy, 0U, __ATOMIC_RELEASE);
}

static bool render_overlay_frame(uint32_t now)
{
    if (!cards_ready || !card_mutex) return false;
    const bool voice_busy = is_voice_active(iscreen_ascii_phase());
    bool draw_demo = false;
    bool draw_card = false;
    unsigned int demo_idx = 0;
    iscreen_card_pose_t pose = {0, 0};

    tal_mutex_lock(card_mutex);
    if (voice_busy) {
        /* Defer cards during active voice; if a card had just started, requeue it cleanly */
        if (card_active) {
            if (card_queue_len < CARD_QUEUE_CAP && !card_dismiss_requested) {
                memmove(&card_queue[1], &card_queue[0], card_queue_len * sizeof(card_queue[0]));
                card_queue[0] = active_spec;
                ++card_queue_len;
            }
            card_active = false;
            card_dismiss_requested = false;
        }
        tal_mutex_unlock(card_mutex);
        return false;
    }

    if (current_mode == ISCREEN_DISPLAY_MODE_PHOTO_DEMO) {
        if (!demo_started_tick) demo_started_tick = now;
        uint32_t elapsed = demo_paused ? demo_held_ms : (now - demo_started_tick);
        uint16_t hold = iscreen_cards_demo_hold_ms(demo_card);
        uint32_t dur = iscreen_cards_duration_ms(hold);
        while (dur && elapsed >= dur) {
            demo_started_tick += dur;
            elapsed -= dur;
            demo_card = (demo_card + 1U) % ISCREEN_DEMO_CARD_COUNT;
            hold = iscreen_cards_demo_hold_ms(demo_card);
            dur = iscreen_cards_duration_ms(hold);
            if (demo_paused) demo_held_ms = elapsed;
        }
        demo_idx = demo_card;
        pose = iscreen_cards_pose_at(hold, elapsed);
        draw_demo = true;
    } else {
        if (!card_active && card_queue_len > 0U) {
            active_spec = card_queue[0];
            --card_queue_len;
            if (card_queue_len > 0U) {
                memmove(&card_queue[0], &card_queue[1], card_queue_len * sizeof(card_queue[0]));
            }
            if (iscreen_cards_prepare(&active_spec)) {
                card_active = true;
                card_dismiss_requested = false;
                card_started_tick = now;
                last_card_draw_tick = 0U;
                push_ack_locked(active_spec.event_id, ISCREEN_CARD_ACK_DISPLAYED);
            } else {
                push_ack_locked(active_spec.event_id, ISCREEN_CARD_ACK_DROPPED);
            }
        }
        if (card_active) {
            const uint16_t hold = active_spec.hold_ms ? active_spec.hold_ms : 4400U;
            const uint32_t total = iscreen_cards_duration_ms(hold);
            uint32_t elapsed = now - card_started_tick;
            if (card_dismiss_requested) {
                card_active = false;
                card_dismiss_requested = false;
                push_ack_locked(active_spec.event_id, ISCREEN_CARD_ACK_DISMISSED);
            } else if (elapsed >= total) {
                card_active = false;
                push_ack_locked(active_spec.event_id, ISCREEN_CARD_ACK_COMPLETED);
            } else {
                pose = iscreen_cards_pose_at(hold, elapsed);
                draw_card = true;
            }
        }
    }
    tal_mutex_unlock(card_mutex);

    if (!draw_demo && !draw_card) return false;
    if (last_card_draw_tick && (now - last_card_draw_tick) < CARD_FRAME_MS) {
        return true; /* Overlay still owns display; wait for next 30 FPS slot */
    }
    last_card_draw_tick = now;
    if (draw_demo) {
        iscreen_cards_render_demo(demo_idx, pose, rotation_tenths, swap_pixels,
                                  (uint16_t *)framebuffer->frame, ART_SIDE);
    } else {
        iscreen_cards_render_prepared(pose, rotation_tenths, swap_pixels,
                                      (uint16_t *)framebuffer->frame, ART_SIDE);
    }
    __atomic_store_n(&transfer_busy, 1U, __ATOMIC_RELEASE);
    if (tdl_disp_dev_flush(display, framebuffer) != OPRT_OK) {
        __atomic_store_n(&transfer_busy, 0U, __ATOMIC_RELEASE);
    }
    return true;
}

#if ISCREEN_NATIVE_SCENES
static void advance_native_frame(lv_timer_t *event_timer)
{
    (void)event_timer;
    const uint32_t now = lv_tick_get();
    const uint32_t tick_delta = now - native_previous_tick;
    native_previous_tick = now;

    advance_brightness(now);
    if (__atomic_load_n(&transfer_busy, __ATOMIC_ACQUIRE)) return;
    write_brightness(now);

    if (native_pending) {
        native_pending = false;
        ++native_sample_frames;
        const uint32_t dma_ms = last_transfer_tick - native_submitted_tick;
        if (dma_ms > native_dma_max) native_dma_max = dma_ms;
        if (transfer_gap > native_gap_max) native_gap_max = transfer_gap;
        if (native_inflight.index != native_next_displayed_index) {
            PR_ERR("iScreen: native scene %s frame sequence error, expected %lu, displayed %lu",
                   native_inflight.entry->program->id, (unsigned long)native_next_displayed_index,
                   (unsigned long)native_inflight.index);
        }
        native_next_displayed_index = native_inflight.index + 1U;
        if (native_inflight.kind == ISCREEN_SCENE_LAST) {
            native_next_displayed_index = 1U;
            native_fade_first_gap = native_fade_max_gap = 0U;
            PR_NOTICE("iScreen: native scene %s final frame %lu displayed, configured %lu ms, elapsed %lu ms",
                      native_inflight.entry->program->id, (unsigned long)native_inflight.index,
                      (unsigned long)native_inflight.entry->duration_ms,
                      (unsigned long)((native_now_us - native_scene_started_us) / 1000U));
        } else if (native_inflight.kind == ISCREEN_SCENE_TRANSITION ||
                   native_inflight.kind == ISCREEN_SCENE_TRANSITION_END) {
            if (native_inflight.index == 1U) native_fade_first_gap = transfer_gap;
            if (transfer_gap > native_fade_max_gap) native_fade_max_gap = transfer_gap;
            if (native_inflight.kind == ISCREEN_SCENE_TRANSITION_END) {
                native_next_displayed_index = 0U;
                PR_NOTICE("iScreen: native scene %s transition complete, first gap %lu ms, max gap %lu ms",
                          native_inflight.entry->program->id, (unsigned long)native_fade_first_gap,
                          (unsigned long)native_fade_max_gap);
            }
        }
    }

    /* When a notification card or photo demo is active, freeze scene virtual clock & queue */
    if (render_overlay_frame(now)) {
        native_sample_tick = now;
        return;
    }

    native_now_us += (uint64_t)tick_delta * 1000U;
    const uint32_t sample_ms = now - native_sample_tick;
    if (sample_ms >= 5000U) {
        PR_NOTICE("iScreen: native %u frames in %lu ms, late %u, flush errors %u, black %u, max gen/draw/DMA/gap %u/%u/%u/%u ms",
                  native_sample_frames, (unsigned long)sample_ms, native_missed, native_failures,
                  native_black, native_generate_max, sample_draw_ms, native_dma_max, native_gap_max);
        native_sample_frames = native_missed = native_failures = native_black = 0U;
        native_generate_max = sample_draw_ms = native_dma_max = native_gap_max = 0U;
        native_sample_tick = now;
    }
    if (native_now_us < native_due_us) return;
    const unsigned int frame_us = 1000000U / ISCREEN_SCENE_FPS;
    if (native_started && !native_late && native_now_us - native_due_us > ART_TIMER_MS * 1000U) {
        native_late = true;
        ++native_missed;
    }
    iscreen_scene_frame_t frame;
    const uint8_t *grid = iscreen_scene_player_peek(&frame);
    if (!grid) return;
    const uint32_t draw_started = lv_tick_get();
    const bool lit = rasterize(grid, NULL, 0U);
    const unsigned int draw_ms = lv_tick_get() - draw_started;
    if (draw_ms > sample_draw_ms) sample_draw_ms = draw_ms;
    if (frame.generate_ms > native_generate_max) native_generate_max = frame.generate_ms;
    native_submitted_tick = lv_tick_get();
    __atomic_store_n(&transfer_busy, 1U, __ATOMIC_RELEASE);
    if (tdl_disp_dev_flush(display, framebuffer) != OPRT_OK) {
        __atomic_store_n(&transfer_busy, 0U, __ATOMIC_RELEASE);
        ++native_failures;
        return;
    }
    native_inflight = frame;
    native_pending = true;
    if (!lit) ++native_black;
    if (!native_started || native_now_us - native_due_us > frame_us) native_due_us = native_now_us;
    if (frame.kind == ISCREEN_SCENE_FIRST) {
        native_scene_started_us = native_due_us;
        PR_NOTICE("iScreen: native scene %s started (%lu ms)", frame.entry->program->id,
                  (unsigned long)frame.entry->duration_ms);
    }
    native_started = true;
    native_late = false;
    native_due_us += frame_us;
    native_cadence += 1000000U % ISCREEN_SCENE_FPS;
    if (native_cadence >= ISCREEN_SCENE_FPS) {
        native_cadence -= ISCREEN_SCENE_FPS;
        ++native_due_us;
    }
    iscreen_scene_player_consume();
}
#endif

bool iscreen_ascii_start_native(void)
{
#if ISCREEN_NATIVE_SCENES
    if (!framebuffer || timer) return false;
    timer = lv_timer_create(advance_native_frame, ART_TIMER_MS, NULL);
    if (!timer) return false;
    if (!iscreen_scene_player_start()) {
        lv_timer_delete(timer);
        timer = NULL;
        return false;
    }
    native_previous_tick = native_sample_tick = lv_tick_get();
    lv_timer_ready(timer);
#endif
    return true;
}

bool iscreen_ascii_init(void)
{
    TDL_DISP_DEV_INFO_T info;
    display = tdl_disp_find_dev(DISPLAY_NAME);
    if (!display || tdl_disp_dev_get_info(display, &info) != OPRT_OK ||
        info.type != TUYA_DISPLAY_QSPI || !info.has_vram || info.fmt != TUYA_PIXEL_FMT_RGB565 ||
        info.width != ART_SIDE || info.height != ART_SIDE || info.rotation != TUYA_DISPLAY_ROTATION_0) return false;

    framebuffer = tdl_disp_create_frame_buff(DISP_FB_TP_PSRAM, ART_SIDE * ART_SIDE * sizeof(uint16_t));
    if (!framebuffer) return false;
    framebuffer->fmt = info.fmt;
    framebuffer->width = ART_SIDE;
    framebuffer->height = ART_SIDE;
    framebuffer->free_cb = frame_transferred;
    swap_pixels = info.is_swap;

    if (tal_mutex_create_init(&card_mutex) == OPRT_OK) {
        cards_ready = iscreen_cards_init();
    }

    for (int row = 0; row < ART_SIDE; ++row) {
        const int y = row - CENTER;
        const int extent = (int)sqrtf((float)(CENTER * CENTER - y * y));
        clip_left[row] = CENTER - extent;
        const int right = CENTER + extent;
        clip_right[row] = right < ART_SIDE ? right : ART_SIDE - 1;
    }
    for (unsigned int i = 0; i < GRID_SIDE; ++i) {
        grid_center[i] = ((2U * i + 1U) * ART_SIDE + GRID_SIDE) / (2U * GRID_SIDE);
    }
    for (unsigned int row = 0; row < GRID_SIDE; ++row) {
        const int y = (int)grid_center[row] - CENTER;
        unsigned int col = 0;
        while (col < GRID_SIDE && grid_center[col] < clip_left[y + CENTER]) ++col;
        grid_left[row] = col;
        while (col < GRID_SIDE && grid_center[col] <= clip_right[y + CENTER]) ++col;
        grid_end[row] = col;
    }
    for (int diameter = 1; diameter < 64; ++diameter) {
        int width = diameter / 2;
        for (int dy = 0; dy <= diameter / 2; ++dy) {
            while (4 * (width * width + dy * dy) > diameter * diameter) --width;
            dot_extent[diameter][dy] = (uint8_t)width;
        }
    }
    return true;
}

void iscreen_ascii_set_rotation(int32_t tenths)
{
    rotation_tenths = tenths;
    const float radians = tenths * (3.14159265f / 1800.0f);
    sine = (int)lroundf(sinf(radians) * ROTATION_SCALE);
    cosine = (int)lroundf(cosf(radians) * ROTATION_SCALE);
}

void iscreen_ascii_set_phase(iscreen_art_phase_t next)
{
    if (next == ISCREEN_ART_LISTENING) {
        __atomic_store_n(&mic_peak, 0U, __ATOMIC_RELAXED);
    }
    const unsigned int previous = __atomic_exchange_n(&phase, next, __ATOMIC_ACQ_REL);
    if (previous != (unsigned int)next) {
        static const char *const names[] = {"dim", "idle", "listening", "thinking", "playing"};
        PR_NOTICE("iScreen: art brightness phase %s", names[next]);
    }
}

iscreen_art_phase_t iscreen_ascii_phase(void)
{
    return (iscreen_art_phase_t)__atomic_load_n(&phase, __ATOMIC_ACQUIRE);
}

void iscreen_ascii_set_mic_level(unsigned int level)
{
    ++level;
    unsigned int peak = __atomic_load_n(&mic_peak, __ATOMIC_RELAXED);
    while (level > peak && !__atomic_compare_exchange_n(&mic_peak, &peak, level, false,
                                                          __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

void iscreen_ascii_set_display_mode(iscreen_display_mode_t mode)
{
    if (!card_mutex) return;
    tal_mutex_lock(card_mutex);
    if (current_mode != mode) {
        current_mode = mode;
        demo_card = 0;
        demo_started_tick = 0;
        demo_paused = false;
        last_card_draw_tick = 0;
    }
    tal_mutex_unlock(card_mutex);
}

iscreen_display_mode_t iscreen_ascii_display_mode(void)
{
    return current_mode;
}

bool iscreen_ascii_push_card(const iscreen_card_spec_t *spec)
{
    if (!spec || !cards_ready || !card_mutex) return false;
    tal_mutex_lock(card_mutex);
    /* Deduplicate identical event_id if retransmitted */
    if (card_active && active_spec.event_id == spec->event_id && spec->event_id != 0U) {
        tal_mutex_unlock(card_mutex);
        return true;
    }
    for (uint8_t i = 0; i < card_queue_len; ++i) {
        if (card_queue[i].event_id == spec->event_id && spec->event_id != 0U) {
            tal_mutex_unlock(card_mutex);
            return true;
        }
    }
    if (card_queue_len >= CARD_QUEUE_CAP) {
        push_ack_locked(card_queue[0].event_id, ISCREEN_CARD_ACK_DROPPED);
        memmove(&card_queue[0], &card_queue[1], (CARD_QUEUE_CAP - 1U) * sizeof(card_queue[0]));
        card_queue_len = CARD_QUEUE_CAP - 1U;
    }
    card_queue[card_queue_len++] = *spec;
    push_ack_locked(spec->event_id, ISCREEN_CARD_ACK_ACCEPTED);
    tal_mutex_unlock(card_mutex);
    return true;
}

void iscreen_ascii_cancel_cards(uint32_t event_id)
{
    if (!card_mutex) return;
    tal_mutex_lock(card_mutex);
    if (event_id == 0U) {
        for (uint8_t i = 0; i < card_queue_len; ++i) {
            push_ack_locked(card_queue[i].event_id, ISCREEN_CARD_ACK_DROPPED);
        }
        card_queue_len = 0U;
        if (card_active) card_dismiss_requested = true;
    } else {
        uint8_t dst = 0U;
        for (uint8_t i = 0; i < card_queue_len; ++i) {
            if (card_queue[i].event_id == event_id) {
                push_ack_locked(event_id, ISCREEN_CARD_ACK_DROPPED);
            } else {
                card_queue[dst++] = card_queue[i];
            }
        }
        card_queue_len = dst;
        if (card_active && active_spec.event_id == event_id) {
            card_dismiss_requested = true;
        }
    }
    tal_mutex_unlock(card_mutex);
}

bool iscreen_ascii_pop_card_ack(uint32_t *event_id, uint8_t *ack_status)
{
    if (!card_mutex || !event_id || !ack_status) return false;
    bool found = false;
    tal_mutex_lock(card_mutex);
    if (ack_count > 0U) {
        *event_id = ack_ring[ack_head].id;
        *ack_status = ack_ring[ack_head].status;
        ack_head = (uint8_t)((ack_head + 1U) % ACK_RING_CAP);
        --ack_count;
        found = true;
    }
    tal_mutex_unlock(card_mutex);
    return found;
}

bool iscreen_ascii_on_tap(void)
{
    if (!card_mutex || is_voice_active(iscreen_ascii_phase())) return false;
    bool handled = false;
    tal_mutex_lock(card_mutex);
    if (current_mode == ISCREEN_DISPLAY_MODE_PHOTO_DEMO) {
        demo_card = (demo_card + 1U) % ISCREEN_DEMO_CARD_COUNT;
        demo_started_tick = lv_tick_get();
        demo_paused = false;
        last_card_draw_tick = 0U;
        handled = true;
    } else if (card_active) {
        /* Dismiss card first and seamlessly resume paused artwork without starting voice */
        card_dismiss_requested = true;
        last_card_draw_tick = 0U;
        handled = true;
    }
    tal_mutex_unlock(card_mutex);
    return handled;
}

bool iscreen_ascii_on_long_press(void)
{
    if (!card_mutex || is_voice_active(iscreen_ascii_phase())) return false;
    bool handled = false;
    tal_mutex_lock(card_mutex);
    if (current_mode == ISCREEN_DISPLAY_MODE_PHOTO_DEMO) {
        const uint32_t now = lv_tick_get();
        if (demo_paused) demo_started_tick = now - demo_held_ms;
        else demo_held_ms = now - demo_started_tick;
        demo_paused = !demo_paused;
        last_card_draw_tick = 0U;
        handled = true;
    }
    tal_mutex_unlock(card_mutex);
    return handled;
}
