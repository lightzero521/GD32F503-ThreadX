#include "lzport/i2c.h"

#include "gd32f50x_i2c.h"
#include "gd32f50x_rcu.h"

#define I2C_COUNT 2U
#define I2C_CHUNK 255U
#define I2C_ERROR_MASK (I2C_STAT_BERR | I2C_STAT_LOSTARB | I2C_STAT_NACK | I2C_STAT_TIMEOUT)

static const uint32_t g_i2c[I2C_COUNT] = {I2C0, I2C1};
static const rcu_periph_enum g_clock[I2C_COUNT] = {RCU_I2C0, RCU_I2C1};
static uint8_t g_initialized;

static int pin_eq(const lzport_i2c_pin *p, lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_af af)
{
    return p->port == port && p->pin == pin && p->af == af;
}
static int pin_valid(const lzport_i2c_pin *p)
{
    return (uint32_t)p->port < LZPORT_GPIO_PORT_COUNT && (uint32_t)p->pin < LZPORT_GPIO_PIN_COUNT &&
           (uint32_t)p->af < LZPORT_GPIO_AF_COUNT;
}
static int pins_config(uint8_t inst, const lzport_i2c_config *cfg)
{
    if (inst == 0U) {
        if (pin_eq(&cfg->scl, LZPORT_GPIO_B, LZPORT_GPIO_PIN_6, LZPORT_GPIO_AF_1) &&
            pin_eq(&cfg->sda, LZPORT_GPIO_B, LZPORT_GPIO_PIN_7, LZPORT_GPIO_AF_1))
            return 1;
        return pin_eq(&cfg->scl, LZPORT_GPIO_B, LZPORT_GPIO_PIN_8, LZPORT_GPIO_AF_0) &&
               pin_eq(&cfg->sda, LZPORT_GPIO_B, LZPORT_GPIO_PIN_9, LZPORT_GPIO_AF_0);
    }
    return pin_eq(&cfg->scl, LZPORT_GPIO_B, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_2) &&
           pin_eq(&cfg->sda, LZPORT_GPIO_B, LZPORT_GPIO_PIN_11, LZPORT_GPIO_AF_2);
}

static int timing_apply(uint32_t i2c, uint32_t clock_hz)
{
    uint32_t src = rcu_clock_freq_get(CK_APB1);
    uint32_t psc, ticks, rest, sclh, scll;
    const uint32_t scldel = 1U;
    if (src == 0U)
        return 0;
    for (psc = 0U; psc < 16U; ++psc) {
        ticks = src / ((psc + 1U) * clock_hz);
        if (ticks >= 8U && ticks <= 512U)
            break;
    }
    if (psc >= 16U)
        return 0;
    rest = ticks - (scldel + 1U);
    sclh = rest / 2U;
    scll = rest - sclh;
    if (sclh == 0U || scll == 0U)
        return 0;
    i2c_timing_config(i2c, psc, scldel, 0U);
    i2c_master_clock_config(i2c, sclh - 1U, scll - 1U);
    return 1;
}

static lzport_status wait_flag(uint32_t i2c, uint32_t flag, FlagStatus state, uint32_t timeout)
{
    while (timeout-- != 0U) {
        if ((I2C_STAT(i2c) & I2C_ERROR_MASK) != 0U)
            return (I2C_STAT(i2c) & I2C_STAT_NACK) != 0U ? LZPORT_EIO : LZPORT_EIO;
        if (i2c_flag_get(i2c, flag) == state)
            return LZPORT_OK;
    }
    return LZPORT_ETIMEOUT;
}

static void clear_errors(uint32_t i2c)
{
    i2c_flag_clear(i2c, I2C_FLAG_BERR);
    i2c_flag_clear(i2c, I2C_FLAG_LOSTARB);
    i2c_flag_clear(i2c, I2C_FLAG_NACK);
    i2c_flag_clear(i2c, I2C_FLAG_TIMEOUT);
}

static void transfer_abort(uint32_t i2c)
{
    i2c_stop_on_bus(i2c);
    clear_errors(i2c);
}

static lzport_status master_start(uint32_t i2c, uint8_t addr7, uint32_t dir, uint32_t nbytes, int reload, int autoend,
                                  uint32_t timeout)
{
    lzport_status status;
    clear_errors(i2c);
    if (reload)
        i2c_reload_enable(i2c);
    else
        i2c_reload_disable(i2c);
    if (autoend)
        i2c_automatic_end_enable(i2c);
    else
        i2c_automatic_end_disable(i2c);
    i2c_transfer_byte_number_config(i2c, (uint8_t)nbytes);
    i2c_master_addressing(i2c, (uint32_t)addr7 << 1U, dir);
    i2c_start_on_bus(i2c);
    if (nbytes == 0U) {
        status = wait_flag(i2c, I2C_FLAG_I2CBSY, RESET, timeout);
        if (status != LZPORT_OK)
            transfer_abort(i2c);
        return status;
    }
    return LZPORT_OK;
}

static lzport_status master_reload(uint32_t i2c, uint32_t nbytes, int reload, int autoend, uint32_t timeout)
{
    lzport_status status = wait_flag(i2c, I2C_FLAG_TCR, SET, timeout);
    if (status != LZPORT_OK) {
        transfer_abort(i2c);
        return status;
    }
    if (reload)
        i2c_reload_enable(i2c);
    else
        i2c_reload_disable(i2c);
    if (autoend)
        i2c_automatic_end_enable(i2c);
    else
        i2c_automatic_end_disable(i2c);
    i2c_transfer_byte_number_config(i2c, (uint8_t)nbytes);
    return LZPORT_OK;
}

static lzport_status write_bytes(uint32_t i2c, const uint8_t *buf, uint32_t len, uint32_t timeout)
{
    uint32_t i;
    lzport_status status;
    for (i = 0U; i < len; ++i) {
        status = wait_flag(i2c, I2C_FLAG_TBE, SET, timeout);
        if (status != LZPORT_OK) {
            transfer_abort(i2c);
            return status;
        }
        i2c_data_transmit(i2c, buf[i]);
    }
    return LZPORT_OK;
}

static lzport_status read_bytes(uint32_t i2c, uint8_t *buf, uint32_t len, uint32_t timeout)
{
    uint32_t i;
    lzport_status status;
    for (i = 0U; i < len; ++i) {
        status = wait_flag(i2c, I2C_FLAG_RBNE, SET, timeout);
        if (status != LZPORT_OK) {
            transfer_abort(i2c);
            return status;
        }
        buf[i] = i2c_data_receive(i2c);
    }
    return LZPORT_OK;
}

static lzport_status master_xfer(uint8_t inst, uint8_t addr7, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t dir,
                                 int stop, uint32_t timeout)
{
    uint32_t i2c = g_i2c[inst];
    uint32_t remaining = len;
    uint32_t offset = 0U;
    int first = 1;
    lzport_status status;
    if (len == 0U)
        return master_start(i2c, addr7, dir, 0U, 0, stop, timeout);
    while (remaining != 0U) {
        uint32_t chunk = remaining > I2C_CHUNK ? I2C_CHUNK : remaining;
        int reload = remaining > I2C_CHUNK;
        int autoend = stop && !reload;
        if (first) {
            status = master_start(i2c, addr7, dir, chunk, reload, autoend, timeout);
            first = 0;
        } else {
            status = master_reload(i2c, chunk, reload, autoend, timeout);
        }
        if (status != LZPORT_OK)
            return status;
        if (dir == I2C_MASTER_TRANSMIT)
            status = write_bytes(i2c, tx + offset, chunk, timeout);
        else
            status = read_bytes(i2c, rx + offset, chunk, timeout);
        if (status != LZPORT_OK)
            return status;
        remaining -= chunk;
        offset += chunk;
    }
    if (stop)
        return wait_flag(i2c, I2C_FLAG_I2CBSY, RESET, timeout);
    status = wait_flag(i2c, I2C_FLAG_TC, SET, timeout);
    if (status != LZPORT_OK)
        transfer_abort(i2c);
    return status;
}

lzport_status lzport_i2c_init(uint8_t inst, const lzport_i2c_config *cfg)
{
    if (inst >= I2C_COUNT || cfg == 0 || cfg->clock_hz == 0U || cfg->clock_hz > 1000000U || !pin_valid(&cfg->scl) ||
        !pin_valid(&cfg->sda) || !pins_config(inst, cfg))
        return LZPORT_EINVAL;
    rcu_periph_clock_enable(g_clock[inst]);
    lzport_gpio_mode_af_output(cfg->scl.port, cfg->scl.pin, cfg->scl.af, LZPORT_GPIO_SPEED_VERY_HIGH,
                               LZPORT_GPIO_OPEN_DRAIN);
    lzport_gpio_mode_af_output(cfg->sda.port, cfg->sda.pin, cfg->sda.af, LZPORT_GPIO_SPEED_VERY_HIGH,
                               LZPORT_GPIO_OPEN_DRAIN);
    i2c_deinit(g_i2c[inst]);
    if (!timing_apply(g_i2c[inst], cfg->clock_hz))
        return LZPORT_EINVAL;
    i2c_enable(g_i2c[inst]);
    g_initialized |= (uint8_t)(1U << inst);
    return LZPORT_OK;
}

lzport_status lzport_i2c_deinit(uint8_t inst)
{
    if (inst >= I2C_COUNT || (g_initialized & (1U << inst)) == 0U)
        return LZPORT_EINVAL;
    i2c_disable(g_i2c[inst]);
    i2c_deinit(g_i2c[inst]);
    rcu_periph_clock_disable(g_clock[inst]);
    g_initialized &= (uint8_t)~(1U << inst);
    return LZPORT_OK;
}

lzport_status lzport_i2c_write(uint8_t inst, uint8_t addr7, const uint8_t *buf, uint32_t len, uint32_t timeout_cycles)
{
    if (inst >= I2C_COUNT || (g_initialized & (1U << inst)) == 0U || addr7 > 0x7FU || (buf == 0 && len != 0U) ||
        timeout_cycles == 0U)
        return LZPORT_EINVAL;
    return master_xfer(inst, addr7, buf, 0, len, I2C_MASTER_TRANSMIT, 1, timeout_cycles);
}

lzport_status lzport_i2c_read(uint8_t inst, uint8_t addr7, uint8_t *buf, uint32_t len, uint32_t timeout_cycles)
{
    if (inst >= I2C_COUNT || (g_initialized & (1U << inst)) == 0U || addr7 > 0x7FU || (buf == 0 && len != 0U) ||
        timeout_cycles == 0U)
        return LZPORT_EINVAL;
    if (len == 0U)
        return LZPORT_OK;
    return master_xfer(inst, addr7, 0, buf, len, I2C_MASTER_RECEIVE, 1, timeout_cycles);
}

lzport_status lzport_i2c_write_read(uint8_t inst, uint8_t addr7, const uint8_t *tx, uint32_t tx_len, uint8_t *rx,
                                    uint32_t rx_len, uint32_t timeout_cycles)
{
    lzport_status status;
    if (inst >= I2C_COUNT || (g_initialized & (1U << inst)) == 0U || addr7 > 0x7FU || (tx == 0 && tx_len != 0U) ||
        (rx == 0 && rx_len != 0U) || timeout_cycles == 0U)
        return LZPORT_EINVAL;
    if (rx_len == 0U)
        return lzport_i2c_write(inst, addr7, tx, tx_len, timeout_cycles);
    if (tx_len == 0U)
        return lzport_i2c_read(inst, addr7, rx, rx_len, timeout_cycles);
    status = master_xfer(inst, addr7, tx, 0, tx_len, I2C_MASTER_TRANSMIT, 0, timeout_cycles);
    if (status != LZPORT_OK)
        return status;
    return master_xfer(inst, addr7, 0, rx, rx_len, I2C_MASTER_RECEIVE, 1, timeout_cycles);
}
