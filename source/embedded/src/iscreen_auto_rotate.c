#include "iscreen_auto_rotate.h"

#include <stdlib.h>

#include "iscreen_orientation.h"
#include "iscreen_ascii.h"
#include "lvgl.h"
#include "qmi8658.h"
#include "tal_api.h"

#define SAMPLE_PERIOD_MS 20U
#define DRAW_PERIOD_MS 40U
#define RETRY_PERIOD_MS 2000U
#define MIN_ROTATION_TENTHS 20

static iscreen_orientation_t orientation;
static uint32_t last_sample;
static uint32_t last_draw;
static int32_t drawn_angle;
static unsigned int read_failures;
static bool logged_orientation;
static bool imu_ready;

static iscreen_vec3_t to_screen_frame(float x, float y, float z)
{
    // Vendor board photo viewed from the rear: +X toward the LCD connector,
    // +Y left, +Z toward the viewer. Assume the connector is the panel's top.
    // Viewed from the screen, this is +Y right, -X down, +Z inward.
    return (iscreen_vec3_t){y, -x, z};
}

static bool pointer_pressed(void)
{
    for (lv_indev_t *input = lv_indev_get_next(NULL); input; input = lv_indev_get_next(input)) {
        if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED) {
            return true;
        }
    }
    return false;
}

static void refresh_orientation(lv_timer_t *timer)
{
    if (!imu_ready) {
        if (qmi8658_init(&g_qmi8658_dev, QMI8658_ADDRESS_HIGH) != OPRT_OK) return;
        qmi8658_set_accel_unit_mg(&g_qmi8658_dev, true);
        qmi8658_set_gyro_unit_rads(&g_qmi8658_dev, true);
        imu_ready = true;
        last_sample = 0;
        logged_orientation = false;
        lv_timer_set_period(timer, SAMPLE_PERIOD_MS);
    }

    qmi8658_data_t reading;
    if (qmi8658_read_sensor_data(&g_qmi8658_dev, &reading) != OPRT_OK ||
        (reading.accelX == 0 && reading.accelY == 0 && reading.accelZ == 0)) {
        if (++read_failures >= 10) {
            PR_WARN("iScreen: IMU samples lost, reinitializing");
            read_failures = 0;
            imu_ready = false;
            lv_timer_set_period(timer, RETRY_PERIOD_MS);
        }
        return;
    }
    if (last_sample == 0) {
        PR_NOTICE("iScreen: auto-rotate receiving IMU samples (%d, %d, %d mg)",
                  (int)reading.accelX, (int)reading.accelY, (int)reading.accelZ);
    }
    read_failures = 0;
    const uint32_t now = lv_tick_get();
    const float seconds = (now - last_sample) * 0.001f;
    last_sample = now;

    const iscreen_vec3_t accel = to_screen_frame(reading.accelX * 0.001f, reading.accelY * 0.001f,
                                                reading.accelZ * 0.001f);
    const iscreen_vec3_t gyro = to_screen_frame(reading.gyroX, reading.gyroY, reading.gyroZ);
    float degrees;
    if (!iscreen_orientation_update(&orientation, accel, gyro, seconds, &degrees)) {
        return;
    }

    // `degrees` points the device's apparent up direction. The rendered
    // content must counter-rotate to keep the UI upright.
    const int32_t angle = (int32_t)(-degrees * 10.0f);
    if (!logged_orientation) {
        PR_NOTICE("iScreen: gravity-based UI angle %d tenths of a degree", (int)angle);
        logged_orientation = true;
    }
    const int32_t delta = ((angle - drawn_angle + 5400) % 3600) - 1800;
    if (abs(delta) >= MIN_ROTATION_TENTHS && now - last_draw >= DRAW_PERIOD_MS && !pointer_pressed()) {
        iscreen_ascii_set_rotation(angle);
        last_draw = now;
        drawn_angle = angle;
    }
}

void iscreen_auto_rotate_start(void)
{
    lv_timer_t *timer = lv_timer_create(refresh_orientation, RETRY_PERIOD_MS, NULL);
    if (timer == NULL) {
        PR_ERR("iScreen: failed to start auto-rotate timer");
        return;
    }
    lv_timer_ready(timer);
}
