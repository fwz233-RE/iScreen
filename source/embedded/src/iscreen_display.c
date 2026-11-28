#include "iscreen_display.h"

#include "iscreen_auto_rotate.h"
#include "iscreen_ascii.h"
#include "iscreen_voice.h"
#include "lv_port_disp.h"
#include "lv_vendor.h"
#include "tal_api.h"

static void screen_tapped(lv_event_t *event)
{
    (void)event;
    if (!iscreen_ascii_on_tap()) {
        iscreen_voice_tap();
    }
}

static void screen_long_pressed(lv_event_t *event)
{
    (void)event;
    (void)iscreen_ascii_on_long_press();
}

void iscreen_display_init(void)
{
    lv_vendor_init(DISPLAY_NAME);

    lv_display_t *display = lv_display_get_default();
    if (display == NULL) {
        PR_ERR("iScreen: LVGL display unavailable");
        return;
    }

    lv_vendor_disp_lock();
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_style_all(screen);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(screen, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    if (iscreen_ascii_init()) {
        // Paint the initial black screen once, then reserve panel writes for the art renderer.
        lv_refr_now(display);
        disp_disable_update(display);
        if (!iscreen_ascii_start_native()) PR_ERR("iScreen: native scene initialization failed");
    } else {
        PR_ERR("iScreen: direct ASCII display initialization failed");
    }
    lv_obj_add_event_cb(screen, screen_tapped, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(screen, screen_long_pressed, LV_EVENT_LONG_PRESSED, NULL);
    iscreen_auto_rotate_start();
    lv_vendor_disp_unlock();

    lv_vendor_start(5, 1024 * 8);
    iscreen_voice_start();
}
