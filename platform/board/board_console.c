#include "board_console.h"

#include <stdbool.h>

#include "board_config.h"
#include "lzport/serial.h"

static bool ready;

int board_console_open(void)
{
    const lzport_serial_config config = {
        .baud = BOARD_CONSOLE_SERIAL_BAUD,
        .data_bits = LZPORT_SERIAL_DATA_BITS_8,
        .parity = LZPORT_SERIAL_PARITY_NONE,
        .stop_bits = LZPORT_SERIAL_STOP_BITS_1,
        .tx = {(lzport_gpio_port)BOARD_CONSOLE_SERIAL_TX_PORT,
               (lzport_gpio_pin)BOARD_CONSOLE_SERIAL_TX_PIN,
               (lzport_gpio_af)BOARD_CONSOLE_SERIAL_AF},
        .rx = {(lzport_gpio_port)BOARD_CONSOLE_SERIAL_RX_PORT,
               (lzport_gpio_pin)BOARD_CONSOLE_SERIAL_RX_PIN,
               (lzport_gpio_af)BOARD_CONSOLE_SERIAL_AF},
    };

    if (ready)
        return 0;
    if (lzport_serial_init(BOARD_CONSOLE_SERIAL_HW_INST, &config) != LZPORT_OK)
        return -1;
    ready = true;
    return 0;
}

int board_console_write(const void *data, uint32_t size)
{
    if (!ready || (data == 0 && size != 0U))
        return -1;
    if (size == 0U)
        return 0;
    return lzport_serial_write(BOARD_CONSOLE_SERIAL_HW_INST, (const uint8_t *)data, size) == LZPORT_OK
               ? (int)size
               : -1;
}
