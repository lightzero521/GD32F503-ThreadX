#include "console.h"
#include "heap.h"
#include "imu.h"
#include "led.h"
#include "system.h"
#include "tmp75.h"
#include "tx_api.h"

static uint8_t app_heap[8192];

void tx_application_define(void *first_unused_memory)
{
    (void)first_unused_memory;
    (void)heap_port_init(app_heap, sizeof(app_heap));
    (void)console_open();

    (void)console_puts("GD32F503 ThreadX bring-up");
    (void)console_print("sysclk %u Hz\r\n", system_core_clock_hz());
    (void)console_print("build %s\r\n", system_build_time());

    if (system_clock_init() != 0)
        (void)console_puts("system clock start failed");
    if (led_module_start() != 0)
        (void)console_puts("led module start failed");
    if (tmp75_module_start() != 0)
        (void)console_puts("tmp75 module start failed");
    if (imu_module_start() != 0)
        (void)console_puts("imu module start failed");
    // if (power_module_start() != 0)
    //     (void)console_puts("power module start failed");
}
