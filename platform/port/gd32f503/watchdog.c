#include "lzport/watchdog.h"

#include "gd32f50x_fwdgt.h"

#define WATCHDOG_LSI_HZ 40000U
#define WATCHDOG_RELOAD_MAX 4095U

static uint8_t g_started;

lzport_status lzport_watchdog_init(uint32_t timeout_ms)
{
    static const uint16_t divider[] = {4U, 8U, 16U, 32U, 64U, 128U, 256U};
    static const uint8_t prescaler[] = {FWDGT_PSC_DIV4,  FWDGT_PSC_DIV8,   FWDGT_PSC_DIV16, FWDGT_PSC_DIV32,
                                        FWDGT_PSC_DIV64, FWDGT_PSC_DIV128, FWDGT_PSC_DIV256};
    uint64_t ticks;
    uint32_t counts;
    uint8_t i;
    if (timeout_ms == 0U || timeout_ms > 26214U || g_started != 0U)
        return LZPORT_EINVAL;
    ticks = ((uint64_t)timeout_ms * WATCHDOG_LSI_HZ + 999U) / 1000U;
    for (i = 0U; i < 7U; ++i) {
        counts = (uint32_t)((ticks + divider[i] - 1U) / divider[i]);
        if (counts <= WATCHDOG_RELOAD_MAX + 1U)
            break;
    }
    if (i == 7U || fwdgt_config((uint16_t)(counts - 1U), prescaler[i]) != SUCCESS)
        return LZPORT_EIO;
    fwdgt_counter_reload();
    fwdgt_enable();
    g_started = 1U;
    return LZPORT_OK;
}

lzport_status lzport_watchdog_feed(void)
{
    if (g_started == 0U)
        return LZPORT_EINVAL;
    fwdgt_counter_reload();
    return LZPORT_OK;
}
