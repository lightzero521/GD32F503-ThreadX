#include "power.h"

#include "board_config.h"
#include "bq25756/bq25756.h"
#include "console.h"
#include "lzport/i2c.h"
#include "tx_api.h"

static TX_THREAD power_thread;
static uint32_t power_thread_stack[192];
static bq25756 charger;

static int power_bus_open(void)
{
    const lzport_i2c_config config = {
        .clock_hz = BOARD_CHARGER_I2C_HZ,
        .scl = {(lzport_gpio_port)BOARD_CHARGER_I2C_SCL_PORT, (lzport_gpio_pin)BOARD_CHARGER_I2C_SCL_PIN,
                (lzport_gpio_af)BOARD_CHARGER_I2C_AF},
        .sda = {(lzport_gpio_port)BOARD_CHARGER_I2C_SDA_PORT, (lzport_gpio_pin)BOARD_CHARGER_I2C_SDA_PIN,
                (lzport_gpio_af)BOARD_CHARGER_I2C_AF},
    };

    return lzport_i2c_init(BOARD_CHARGER_I2C_HW_INST, &config) == LZPORT_OK ? 0 : -1;
}

static int power_chip_init(void)
{
    uint8_t part = 0U;
    bq25756_irq_mask irq_mask;

    if (bq25756_probe(&charger, &part) != BQ25756_OK) {
        (void)console_print("pwr: probe failed, part 0x%x\r\n", part);
        return -1;
    }

    bq25756_irq_mask_debug(&irq_mask);
    if (bq25756_configure_software_host(&charger) != BQ25756_OK ||
        bq25756_set_irq_mask(&charger, &irq_mask) != BQ25756_OK ||
        bq25756_adc_configure(&charger, BQ25756_ADC_MONITOR, true) != BQ25756_OK ||
        bq25756_adc_start(&charger) != BQ25756_OK) {
        (void)console_puts("pwr: host/adc setup failed");
        return -1;
    }

    (void)console_print("pwr: BQ25756 ready, part 0x%x, charge off\r\n", part);
    return 0;
}

static void power_print_sample(void)
{
    bq25756_adc_values adc;
    bq25756_status_snapshot raw;
    bq25756_status_decoded status;
    bq25756_flags flags;

    (void)bq25756_read_and_clear_flags(&charger, &flags);
    if (bq25756_read_status(&charger, &raw) != BQ25756_OK || bq25756_adc_read(&charger, &adc) != BQ25756_OK) {
        (void)console_puts("pwr: read failed");
        return;
    }
    bq25756_decode_status(&raw, &status);
    (void)console_print("pwr %s pg %u fault 0x%x vac %u vbat %u iac_x10 %d ibat %d fb %u\r\n",
                        bq25756_charge_phase_name(status.charge), status.pg ? 1U : 0U, raw.fault, adc.input_voltage_mv,
                        adc.battery_voltage_mv, (int)adc.input_current_ma_x10, (int)adc.battery_current_ma,
                        adc.feedback_voltage_mv);
}

static void power_thread_entry(ULONG arg)
{
    (void)arg;
    if (power_bus_open() != 0) {
        (void)console_puts("pwr: i2c open failed");
        return;
    }
    charger = (bq25756){
        .i2c_inst = BOARD_CHARGER_I2C_HW_INST,
        .address = BQ25756_I2C_ADDRESS,
        .input_sense_mohm = BOARD_CHARGER_SENSE_MOHM,
        .battery_sense_mohm = BOARD_CHARGER_SENSE_MOHM,
        .timeout_cycles = 200000U,
    };
    while (power_chip_init() != 0) {
        (void)console_puts("pwr: init failed, retry");
        tx_thread_sleep(1000);
    }

    for (;;) {
        power_print_sample();
        tx_thread_sleep(200); /* 5 Hz poll */
    }
}

int power_module_start(void)
{
    if (tx_thread_create(&power_thread, "power", power_thread_entry, 0,
                         power_thread_stack, sizeof(power_thread_stack),
                         11, 11, TX_NO_TIME_SLICE, TX_AUTO_START) != TX_SUCCESS)
        return -1;
    return 0;
}
