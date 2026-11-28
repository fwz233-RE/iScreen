#include "board_com_api.h"
#include "iscreen_board_startup.h"
#include "photo_gallery.h"
#include "tal_api.h"
#include "tkl_output.h"

static THREAD_HANDLE init_thread;

static void start_gallery(void *arg)
{
    (void)arg;
    tal_log_init(TAL_LOG_LEVEL_INFO, 1024, (TAL_LOG_OUTPUT_CB)tkl_log_output);
    iscreen_board_prepare_touch_bus();
    if (board_register_hardware() == OPRT_OK) {
        photo_gallery_start();
    } else {
        PR_ERR("Photo gallery board registration failed");
    }
    tal_thread_delete(init_thread);
}

void tuya_app_main(void)
{
    THREAD_CFG_T config = {.stackDepth = 4 * 1024, .priority = THREAD_PRIO_1, .thrdname = "photo_init"};
    tal_thread_create_and_start(&init_thread, NULL, NULL, start_gallery, NULL, &config);
}
