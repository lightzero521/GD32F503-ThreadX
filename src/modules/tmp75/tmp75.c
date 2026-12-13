#include "tmp75.h"

#include <stdbool.h>

#include "board_config.h"
#include "console.h"
#include "lzport/gpio.h"
#include "lzport/i2c.h"
#include "tx_api.h"

#define TMP75_REG_TEMP 0x00U
#define TMP75_REG_CONF 0x01U
#define TMP75_SAMPLE_MS 1000U
#define TMP75_I2C_TIMEOUT 200000U

static TX_THREAD tmp75_thread;
static uint32_t tmp75_thread_stack[192];
static TX_MUTEX tmp75_lock;
static bool tmp75_ready;
static float tmp75_temp_c;

static int tmp75_bus_open(void)
{
    const lzport_i2c_config config = {
        .clock_hz = BOARD_TMP75_I2C_HZ,
        .scl = {(lzport_gpio_port)BOARD_TMP75_I2C_SCL_PORT, (lzport_gpio_pin)BOARD_TMP75_I2C_SCL_PIN,
                (lzport_gpio_af)BOARD_TMP75_I2C_AF},
        .sda = {(lzport_gpio_port)BOARD_TMP75_I2C_SDA_PORT, (lzport_gpio_pin)BOARD_TMP75_I2C_SDA_PIN,
                (lzport_gpio_af)BOARD_TMP75_I2C_AF},
    };

    lzport_gpio_mode_input((lzport_gpio_port)BOARD_TMP75_ALERT_PORT, (lzport_gpio_pin)BOARD_TMP75_ALERT_PIN,
                           LZPORT_GPIO_PULL_UP);
    return lzport_i2c_init(BOARD_TMP75_I2C_HW_INST, &config) == LZPORT_OK ? 0 : -1;
}

static int tmp75_chip_init(void)
{
    const uint8_t conf[2] = {TMP75_REG_CONF, 0x60U};
    return lzport_i2c_write(BOARD_TMP75_I2C_HW_INST, BOARD_TMP75_ADDR7, conf, sizeof(conf), TMP75_I2C_TIMEOUT) ==
                   LZPORT_OK
               ? 0
               : -1;
}

static int tmp75_sample(float *out_c)
{
    const uint8_t reg = TMP75_REG_TEMP;
    uint8_t raw[2];
    int16_t code;

    if (lzport_i2c_write_read(BOARD_TMP75_I2C_HW_INST, BOARD_TMP75_ADDR7, &reg, 1U, raw, 2U, TMP75_I2C_TIMEOUT) !=
        LZPORT_OK)
        return -1;

    code = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
    *out_c = (float)(code >> 4) * 0.0625f;
    return 0;
}

static void tmp75_thread_entry(ULONG arg)
{
    float t;

    (void)arg;
    if (tmp75_bus_open() != 0) {
        (void)console_puts("tmp75: i2c open failed");
        return;
    }
    while (tmp75_chip_init() != 0) {
        (void)console_print("tmp75: init fail addr 0x%x, retry\r\n", BOARD_TMP75_ADDR7);
        tx_thread_sleep(1000);
    }
    (void)console_print("tmp75: ready addr 0x%x\r\n", BOARD_TMP75_ADDR7);

    for (;;) {
        if (tmp75_sample(&t) == 0) {
            int whole = (int)t;
            unsigned frac = (unsigned)((t < 0.0f ? -t : t) * 100.0f) % 100U;
            (void)tx_mutex_get(&tmp75_lock, TX_WAIT_FOREVER);
            tmp75_temp_c = t;
            tmp75_ready = true;
            (void)tx_mutex_put(&tmp75_lock);
            (void)console_print("tmp75 %d.", whole);
            if (frac < 10U)
                (void)console_print("0");
            (void)console_print("%u C alert %u\r\n", frac, (unsigned)tmp75_alert_active());
        } else {
            (void)console_puts("tmp75: read failed");
        }
        tx_thread_sleep(TMP75_SAMPLE_MS);
    }
}

int tmp75_module_start(void)
{
    if (tx_mutex_create(&tmp75_lock, "tmp75", TX_NO_INHERIT) != TX_SUCCESS)
        return -1;
    if (tx_thread_create(&tmp75_thread, "tmp75", tmp75_thread_entry, 0, tmp75_thread_stack, sizeof(tmp75_thread_stack),
                         11, 11, TX_NO_TIME_SLICE, TX_AUTO_START) != TX_SUCCESS)
        return -1;
    return 0;
}

int tmp75_read_c(float *temp_c)
{
    if (temp_c == 0)
        return -1;
    (void)tx_mutex_get(&tmp75_lock, TX_WAIT_FOREVER);
    if (!tmp75_ready) {
        (void)tx_mutex_put(&tmp75_lock);
        return -1;
    }
    *temp_c = tmp75_temp_c;
    (void)tx_mutex_put(&tmp75_lock);
    return 0;
}

int tmp75_alert_active(void)
{
    return lzport_gpio_read((lzport_gpio_port)BOARD_TMP75_ALERT_PORT, (lzport_gpio_pin)BOARD_TMP75_ALERT_PIN) ==
                   LZPORT_GPIO_LOW
               ? 1
               : 0;
}
