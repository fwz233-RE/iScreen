#include "photo_gallery.h"
#include "photo_render.h"
#include "iscreen_ascii.h"
#include "iscreen_auto_rotate.h"
#include "lv_port_disp.h"
#include "lv_vendor.h"
#include "tal_api.h"
#include "tdl_display_manage.h"

#define PHOTO_BRIGHTNESS_PERCENT 100
#define ANIMATION_TICK_MS 33U

static TDL_DISP_HANDLE_T panel;
static TDL_DISP_FRAME_BUFF_T *frame;
static bool swap_pixels, paused, awaiting_ack;
static unsigned int busy, card, last_card = PHOTO_CARD_COUNT, transfers, flush_failures;
static unsigned int reported_card = PHOTO_CARD_COUNT, reported_stage;
static int32_t angle, last_angle;
static uint32_t started_at, held_ms;
static photo_pose_t last_pose;

static void frame_returned(TDL_DISP_FRAME_BUFF_T *unused)
{
    (void)unused;
    __atomic_store_n(&busy, 0U, __ATOMIC_RELEASE);
}

static void draw(lv_timer_t *timer)
{
    (void)timer;
    if (__atomic_load_n(&busy, __ATOMIC_ACQUIRE)) return;
    if (awaiting_ack) {
        awaiting_ack = false;
        ++transfers;
        if ((last_pose.stage == PHOTO_ICON || last_pose.stage == PHOTO_REVEAL || last_pose.stage == PHOTO_TEXT) &&
            (reported_card != last_card || reported_stage != last_pose.stage)) {
            PR_NOTICE("iScreenPhoto 0.3 card=%u stage=%s transfers=%u", last_card + 1,
                      last_pose.stage == PHOTO_ICON ? "icon" : last_pose.stage == PHOTO_REVEAL ? "morph" : "text", transfers);
            reported_card = last_card;
            reported_stage = last_pose.stage;
        }
    }
    uint32_t elapsed = paused ? held_ms : lv_tick_get() - started_at;
    while (elapsed >= photo_card_duration(card)) {
        uint32_t duration = photo_card_duration(card);
        started_at += duration;
        elapsed -= duration;
        card = (card + 1) % PHOTO_CARD_COUNT;
        if (paused) held_ms = elapsed;
    }
    photo_pose_t pose = photo_pose_at(card, elapsed);
    if (card == last_card && angle == last_angle && pose.stage == last_pose.stage &&
        pose.progress == last_pose.progress) return;
    photo_render(card, pose, angle, swap_pixels, (uint16_t *)frame->frame, PHOTO_SIDE);
    __atomic_store_n(&busy, 1U, __ATOMIC_RELEASE);
    OPERATE_RET result = tdl_disp_dev_flush(panel, frame);
    if (result != OPRT_OK) {
        __atomic_store_n(&busy, 0U, __ATOMIC_RELEASE);
        if (++flush_failures == 1) PR_ERR("Photo panel flush failed (%d)", result);
        return;
    }
    flush_failures = 0;
    last_card = card;
    last_pose = pose;
    last_angle = angle;
    awaiting_ack = true;
}

static void tap(lv_event_t *event)
{
    (void)event;
    card = (card + 1) % PHOTO_CARD_COUNT;
    started_at = lv_tick_get();
    paused = false;
}

static void toggle_pause(lv_event_t *event)
{
    (void)event;
    uint32_t now = lv_tick_get();
    if (paused) started_at = now - held_ms;
    else held_ms = now - started_at;
    paused = !paused;
}

/* Called on the LVGL thread by the shared gravity alignment module. */
void iscreen_ascii_set_rotation(int32_t tenths)
{
    angle = tenths;
}

void photo_gallery_start(void)
{
    lv_vendor_init(DISPLAY_NAME);
    lv_display_t *display = lv_display_get_default();
    TDL_DISP_DEV_INFO_T info;
    panel = tdl_disp_find_dev(DISPLAY_NAME);
    if (!display || !panel || tdl_disp_dev_get_info(panel, &info) != OPRT_OK ||
        info.width != PHOTO_SIDE || info.height != PHOTO_SIDE || info.fmt != TUYA_PIXEL_FMT_RGB565 ||
        info.type != TUYA_DISPLAY_QSPI || !info.has_vram || info.rotation != TUYA_DISPLAY_ROTATION_0) {
        PR_ERR("Photo gallery requires the 466 x 466 QSPI panel");
        return;
    }
    frame = tdl_disp_create_frame_buff(DISP_FB_TP_PSRAM, PHOTO_SIDE * PHOTO_SIDE * sizeof(uint16_t));
    if (!frame) {
        PR_ERR("Photo gallery framebuffer allocation failed");
        return;
    }
    frame->width = frame->height = PHOTO_SIDE;
    frame->fmt = info.fmt;
    frame->free_cb = frame_returned;
    swap_pixels = info.is_swap;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen, tap, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(screen, toggle_pause, LV_EVENT_LONG_PRESSED, NULL);
    lv_refr_now(display);
    disp_disable_update(display);
    OPERATE_RET result = tdl_disp_set_brightness(panel, PHOTO_BRIGHTNESS_PERCENT);
    if (result == OPRT_OK) PR_NOTICE("iScreenPhoto 0.3 brightness=100 cards=4");
    else PR_ERR("Photo gallery brightness command failed (%d)", result);
    started_at = lv_tick_get();
    lv_timer_t *timer = lv_timer_create(draw, ANIMATION_TICK_MS, NULL);
    if (!timer) {
        PR_ERR("Photo gallery animation timer allocation failed");
        tdl_disp_free_frame_buff(frame);
        return;
    }
    iscreen_auto_rotate_start();
    lv_timer_ready(timer);
    lv_vendor_start(5, 8 * 1024);
}
