#include "enor_port.h"

#include "board_config.h"
#include "lzport/spi.h"
#include "tx_api.h"

static enor_t flash;
static TX_MUTEX lock;
static bool ready;

static uint32_t flash_time_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(((uint64_t)tx_time_get() * 1000U) / TX_TIMER_TICKS_PER_SECOND);
}

static void flash_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    (void)tx_thread_sleep((ULONG)(((uint64_t)ms * TX_TIMER_TICKS_PER_SECOND + 999U) / 1000U));
}

static void flash_lock(void *ctx)
{
    (void)tx_mutex_get(ctx, TX_WAIT_FOREVER);
}

static void flash_unlock(void *ctx)
{
    (void)tx_mutex_put(ctx);
}

static int flash_select(void *ctx, bool active)
{
    (void)ctx;
    lzport_gpio_write(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN, active ? LZPORT_GPIO_LOW : LZPORT_GPIO_HIGH);
    return 0;
}

static int flash_transfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    (void)ctx;
    return lzport_spi_xfer(BOARD_FLASH_SPI_HW_INST, tx, rx, (uint32_t)len);
}

static void output_high(lzport_gpio_port port, lzport_gpio_pin pin)
{
    /* Enable the GPIO clock and preload the output latch before driving the pin. */
    lzport_gpio_mode_input(port, pin, LZPORT_GPIO_PULL_UP);
    lzport_gpio_set(port, pin);
    lzport_gpio_mode_output(port, pin, LZPORT_GPIO_SPEED_HIGH, LZPORT_GPIO_PUSH_PULL);
}

enor_err enor_port_init(void)
{
    static const lzport_spi_config spi = {
        .max_hz = BOARD_FLASH_SPI_MAX_HZ,
        .mode = LZPORT_SPI_MODE_0,
        .sck = {BOARD_FLASH_SPI_SCK_PORT, BOARD_FLASH_SPI_SCK_PIN, BOARD_FLASH_SPI_SCK_AF},
        .miso = {BOARD_FLASH_SPI_MISO_PORT, BOARD_FLASH_SPI_MISO_PIN, BOARD_FLASH_SPI_MISO_AF},
        .mosi = {BOARD_FLASH_SPI_MOSI_PORT, BOARD_FLASH_SPI_MOSI_PIN, BOARD_FLASH_SPI_MOSI_AF},
    };
    if (ready)
        return ENOR_OK;

    output_high(BOARD_FLASH_CS_PORT, BOARD_FLASH_CS_PIN);
    output_high(BOARD_FLASH_WP_PORT, BOARD_FLASH_WP_PIN);
    if (lzport_spi_init(BOARD_FLASH_SPI_HW_INST, &spi) != LZPORT_OK)
        return ENOR_EIO;

    if (tx_mutex_create(&lock, "enor", TX_INHERIT) != TX_SUCCESS) {
        (void)lzport_spi_deinit(BOARD_FLASH_SPI_HW_INST);
        return ENOR_EIO;
    }

    const enor_config cfg = {
        .ctx = &lock,
        .select = flash_select,
        .transfer = flash_transfer,
        .time_ms = flash_time_ms,
        .delay_ms = flash_delay_ms,
        .lock = flash_lock,
        .unlock = flash_unlock,
    };
    enor_err rc = enor_init(&flash, &cfg);
    if (rc != ENOR_OK) {
        (void)tx_mutex_delete(&lock);
        (void)lzport_spi_deinit(BOARD_FLASH_SPI_HW_INST);
        return rc;
    }
    ready = true;
    return ENOR_OK;
}

enor_t *enor_port_get(unsigned index)
{
    return ready && index == 0U ? &flash : NULL;
}
