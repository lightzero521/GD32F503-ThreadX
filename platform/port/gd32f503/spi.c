#include "lzport/spi.h"

#include "gd32f50x_gpio.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_spi.h"

#define SPI_COUNT 3U
#define SPI_TIMEOUT 100000U

static const uint32_t g_spi[SPI_COUNT] = {SPI0, SPI1, SPI2};
static const rcu_periph_enum g_clock[SPI_COUNT] = {RCU_SPI0, RCU_SPI1, RCU_SPI2};
static uint8_t g_initialized;

static int pin_eq(const lzport_spi_pin *p, lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_af af)
{
    return p->port == port && p->pin == pin && p->af == af;
}

static int pin_valid(const lzport_spi_pin *p)
{
    return (uint32_t)p->port < LZPORT_GPIO_PORT_COUNT && (uint32_t)p->pin < LZPORT_GPIO_PIN_COUNT &&
           (uint32_t)p->af < LZPORT_GPIO_AF_COUNT;
}

static int pins_config(uint8_t inst, const lzport_spi_config *cfg)
{
    if (inst == 0U) {
        if (pin_eq(&cfg->sck, LZPORT_GPIO_A, LZPORT_GPIO_PIN_5, LZPORT_GPIO_AF_0) &&
            pin_eq(&cfg->miso, LZPORT_GPIO_A, LZPORT_GPIO_PIN_6, LZPORT_GPIO_AF_0) &&
            pin_eq(&cfg->mosi, LZPORT_GPIO_A, LZPORT_GPIO_PIN_7, LZPORT_GPIO_AF_0))
            return 1;
        if (pin_eq(&cfg->sck, LZPORT_GPIO_B, LZPORT_GPIO_PIN_3, LZPORT_GPIO_AF_2) &&
            pin_eq(&cfg->miso, LZPORT_GPIO_B, LZPORT_GPIO_PIN_4, LZPORT_GPIO_AF_2) &&
            pin_eq(&cfg->mosi, LZPORT_GPIO_B, LZPORT_GPIO_PIN_5, LZPORT_GPIO_AF_1))
            return 1;
        return 0;
    }
    if (inst == 1U) {
        return pin_eq(&cfg->sck, LZPORT_GPIO_B, LZPORT_GPIO_PIN_13, LZPORT_GPIO_AF_1) &&
               pin_eq(&cfg->miso, LZPORT_GPIO_B, LZPORT_GPIO_PIN_14, LZPORT_GPIO_AF_1) &&
               pin_eq(&cfg->mosi, LZPORT_GPIO_B, LZPORT_GPIO_PIN_15, LZPORT_GPIO_AF_0);
    }
    if (pin_eq(&cfg->sck, LZPORT_GPIO_B, LZPORT_GPIO_PIN_3, LZPORT_GPIO_AF_3) &&
        pin_eq(&cfg->miso, LZPORT_GPIO_B, LZPORT_GPIO_PIN_4, LZPORT_GPIO_AF_3) &&
        pin_eq(&cfg->mosi, LZPORT_GPIO_B, LZPORT_GPIO_PIN_5, LZPORT_GPIO_AF_5))
        return 1;
    return pin_eq(&cfg->sck, LZPORT_GPIO_C, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_2) &&
           pin_eq(&cfg->miso, LZPORT_GPIO_C, LZPORT_GPIO_PIN_11, LZPORT_GPIO_AF_2) &&
           pin_eq(&cfg->mosi, LZPORT_GPIO_C, LZPORT_GPIO_PIN_12, LZPORT_GPIO_AF_2);
}

static uint32_t prescaler(uint32_t input, uint32_t max_hz)
{
    uint32_t d = (input + max_hz - 1U) / max_hz;
    if (d <= 2U)
        return SPI_PSC_2;
    if (d <= 4U)
        return SPI_PSC_4;
    if (d <= 8U)
        return SPI_PSC_8;
    if (d <= 16U)
        return SPI_PSC_16;
    if (d <= 32U)
        return SPI_PSC_32;
    if (d <= 64U)
        return SPI_PSC_64;
    if (d <= 128U)
        return SPI_PSC_128;
    return SPI_PSC_256;
}

static int wait_flag(uint32_t spi, uint32_t flag, FlagStatus state)
{
    uint32_t timeout = SPI_TIMEOUT;
    while (timeout-- != 0U)
        if (spi_i2s_flag_get(spi, flag) == state)
            return 1;
    return 0;
}

lzport_status lzport_spi_init(uint8_t inst, const lzport_spi_config *cfg)
{
    spi_parameter_struct init;
    uint32_t input;
    static const uint32_t mode[] = {SPI_CK_PL_LOW_PH_1EDGE, SPI_CK_PL_LOW_PH_2EDGE, SPI_CK_PL_HIGH_PH_1EDGE,
                                    SPI_CK_PL_HIGH_PH_2EDGE};
    if (inst >= SPI_COUNT || cfg == 0 || cfg->max_hz == 0U || (uint32_t)cfg->mode >= LZPORT_SPI_MODE_COUNT ||
        !pin_valid(&cfg->sck) || !pin_valid(&cfg->miso) || !pin_valid(&cfg->mosi) || !pins_config(inst, cfg))
        return LZPORT_EINVAL;
    input = rcu_clock_freq_get(inst == 0U ? CK_APB2 : CK_APB1);
    if (cfg->max_hz < (input + 255U) / 256U)
        return LZPORT_EINVAL;
    rcu_periph_clock_enable(g_clock[inst]);
    lzport_gpio_mode_af_output(cfg->sck.port, cfg->sck.pin, cfg->sck.af, LZPORT_GPIO_SPEED_VERY_HIGH,
                               LZPORT_GPIO_PUSH_PULL);
    lzport_gpio_mode_af_output(cfg->mosi.port, cfg->mosi.pin, cfg->mosi.af, LZPORT_GPIO_SPEED_VERY_HIGH,
                               LZPORT_GPIO_PUSH_PULL);
    lzport_gpio_mode_af_input(cfg->miso.port, cfg->miso.pin, cfg->miso.af, LZPORT_GPIO_PULL_NONE);
    spi_i2s_deinit(g_spi[inst]);
    spi_struct_para_init(&init);
    init.device_mode = SPI_MASTER;
    init.trans_mode = SPI_TRANSMODE_FULLDUPLEX;
    init.frame_size = SPI_FRAMESIZE_8BIT;
    init.nss = SPI_NSS_SOFT;
    init.endian = SPI_ENDIAN_MSB;
    init.clock_polarity_phase = mode[cfg->mode];
    init.prescale = prescaler(input, cfg->max_hz);
    spi_init(g_spi[inst], &init);
    spi_enable(g_spi[inst]);
    g_initialized |= (uint8_t)(1U << inst);
    return LZPORT_OK;
}

lzport_status lzport_spi_deinit(uint8_t inst)
{
    if (inst >= SPI_COUNT || (g_initialized & (1U << inst)) == 0U)
        return LZPORT_EINVAL;
    spi_disable(g_spi[inst]);
    spi_i2s_deinit(g_spi[inst]);
    rcu_periph_clock_disable(g_clock[inst]);
    g_initialized &= (uint8_t)~(1U << inst);
    return LZPORT_OK;
}

lzport_status lzport_spi_xfer(uint8_t inst, const uint8_t *tx, uint8_t *rx, uint32_t len)
{
    uint32_t i, spi;
    volatile uint32_t unused;
    if (inst >= SPI_COUNT || (g_initialized & (1U << inst)) == 0U)
        return LZPORT_EINVAL;
    spi = g_spi[inst];
    while (spi_i2s_flag_get(spi, SPI_FLAG_RBNE) == SET)
        (void)spi_i2s_data_receive(spi);
    if (spi_i2s_flag_get(spi, SPI_FLAG_RXORERR) == SET) {
        (void)spi_i2s_data_receive(spi);
        unused = SPI_STAT(spi);
        (void)unused;
    }
    for (i = 0U; i < len; ++i) {
        uint8_t v;
        if (!wait_flag(spi, SPI_FLAG_TBE, SET))
            return LZPORT_ETIMEOUT;
        spi_i2s_data_transmit(spi, tx != 0 ? tx[i] : 0xFFU);
        if (!wait_flag(spi, SPI_FLAG_RBNE, SET))
            return LZPORT_ETIMEOUT;
        v = (uint8_t)spi_i2s_data_receive(spi);
        if (rx != 0)
            rx[i] = v;
    }
    if (!wait_flag(spi, SPI_FLAG_TRANS, RESET))
        return LZPORT_ETIMEOUT;
    return spi_i2s_flag_get(spi, SPI_FLAG_RXORERR) == RESET ? LZPORT_OK : LZPORT_EIO;
}
