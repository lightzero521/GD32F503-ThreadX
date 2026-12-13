#include "led.h"

#include "board_config.h"
#include "lzport/gpio.h"
#include "tx_api.h"

static TX_THREAD led_thread;
static uint32_t led_thread_stack[128];

static void led_thread_entry(ULONG arg)
{
    (void)arg;
    lzport_gpio_mode_output((lzport_gpio_port)BOARD_MCU_RUN_LED_PORT, (lzport_gpio_pin)BOARD_MCU_RUN_LED_PIN,
                            LZPORT_GPIO_SPEED_LOW, LZPORT_GPIO_OPEN_DRAIN);
    lzport_gpio_write((lzport_gpio_port)BOARD_MCU_RUN_LED_PORT, (lzport_gpio_pin)BOARD_MCU_RUN_LED_PIN,
                      (lzport_gpio_level)!BOARD_MCU_RUN_LED_ACTIVE_LEVEL);

    for (;;) {
        lzport_gpio_toggle((lzport_gpio_port)BOARD_MCU_RUN_LED_PORT, (lzport_gpio_pin)BOARD_MCU_RUN_LED_PIN);
        tx_thread_sleep(125); /* ~4 Hz */
    }
}

int led_module_start(void)
{
    if (tx_thread_create(&led_thread, "led", led_thread_entry, 0,
                         led_thread_stack, sizeof(led_thread_stack),
                         12, 12, TX_NO_TIME_SLICE, TX_AUTO_START) != TX_SUCCESS)
        return -1;
    return 0;
}
