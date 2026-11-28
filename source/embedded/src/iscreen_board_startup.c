#include "iscreen_board_startup.h"

#include "tal_api.h"
#include "tkl_gpio.h"

/* Waveshare board pinout: P42 is TP_INT, P43 is TP_RST. */
#define TOUCH_RESET TUYA_GPIO_NUM_43
#define BUS_SCL TUYA_GPIO_NUM_20
#define BUS_SDA TUYA_GPIO_NUM_21

static bool line_released(TUYA_GPIO_NUM_E pin)
{
    TUYA_GPIO_LEVEL_E level;
    return tkl_gpio_read(pin, &level) == OPRT_OK && level == TUYA_GPIO_LEVEL_HIGH;
}

static void clear_bus(void)
{
    if (!line_released(BUS_SCL) || line_released(BUS_SDA)) return;
    // A warm restart can interrupt the IMU mid-byte. Clock out the rest and send STOP.
    for (unsigned int i = 0; i < 9 && !line_released(BUS_SDA); ++i) {
        tkl_gpio_write(BUS_SCL, TUYA_GPIO_LEVEL_LOW);
        tal_system_sleep(2);
        tkl_gpio_write(BUS_SCL, TUYA_GPIO_LEVEL_HIGH);
        tal_system_sleep(2);
        if (!line_released(BUS_SCL)) return;
    }
    tkl_gpio_write(BUS_SCL, TUYA_GPIO_LEVEL_LOW);
    tkl_gpio_write(BUS_SDA, TUYA_GPIO_LEVEL_LOW);
    tal_system_sleep(2);
    tkl_gpio_write(BUS_SCL, TUYA_GPIO_LEVEL_HIGH);
    tal_system_sleep(2);
    tkl_gpio_write(BUS_SDA, TUYA_GPIO_LEVEL_HIGH);
    tal_system_sleep(2);
}

void iscreen_board_prepare_touch_bus(void)
{
    const TUYA_GPIO_BASE_CFG_T reset = {
        .direct = TUYA_GPIO_OUTPUT,
        .mode = TUYA_GPIO_PUSH_PULL,
        .level = TUYA_GPIO_LEVEL_HIGH,
    };
    if (tkl_gpio_init(TOUCH_RESET, &reset) != OPRT_OK) {
        PR_WARN("iScreen: touch reset GPIO preparation failed");
        return;
    }
    tkl_gpio_write(TOUCH_RESET, TUYA_GPIO_LEVEL_LOW);
    tal_system_sleep(5);
    tkl_gpio_write(TOUCH_RESET, TUYA_GPIO_LEVEL_HIGH);
    tal_system_sleep(50);

    const TUYA_GPIO_BASE_CFG_T bus = {
        .direct = TUYA_GPIO_OUTPUT,
        .mode = TUYA_GPIO_OPENDRAIN_PULLUP,
        .level = TUYA_GPIO_LEVEL_HIGH,
    };
    if (tkl_gpio_init(BUS_SCL, &bus) != OPRT_OK || tkl_gpio_init(BUS_SDA, &bus) != OPRT_OK) {
        PR_WARN("iScreen: shared I2C GPIO preparation failed");
        return;
    }
    clear_bus();
    PR_NOTICE("iScreen: shared I2C released before driver init: SCL=%u SDA=%u",
              (unsigned)line_released(BUS_SCL), (unsigned)line_released(BUS_SDA));
    // SDK board registration restores the I2C0 peripheral pinmux.
}
