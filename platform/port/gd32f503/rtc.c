#include "lzport/rtc.h"

#include <stdbool.h>
#include "gd32f50x_bkp.h"
#include "gd32f50x_pmu.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_rtc.h"

#define RTC_SECONDS_DAY 86400U
#define RTC_PRESCALER_LXTAL 32767U
#define RTC_PRESCALER_IRC40K 39999U

#define RTC_LXTAL_TIMEOUT_MS 5000U
#define RTC_IO_TIMEOUT_MS 100U
/* BKP_DATA_0: calendar was set via lzport_rtc_set (not just a free-running counter). */
#define RTC_TIME_SET 0x5255U

static uint32_t g_prescaler;
static lzport_status g_status = LZPORT_EBUSY;

static int is_leap(uint16_t y)
{
    return y % 4U == 0U && (y % 100U != 0U || y % 400U == 0U);
}

static uint8_t month_days(uint16_t y, uint8_t m)
{
    static const uint8_t d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return (uint8_t)(d[m - 1U] + ((m == 2U && is_leap(y)) ? 1U : 0U));
}

static int datetime_valid(const lzport_rtc_datetime *v)
{
    return v != 0 && v->year >= 1970U && v->year <= 2099U && v->month >= 1U && v->month <= 12U && v->day >= 1U &&
           v->day <= month_days(v->year, v->month) && v->hour < 24U && v->minute < 60U && v->second < 60U &&
           v->millisecond < 1000U;
}

static uint32_t to_seconds(const lzport_rtc_datetime *v)
{
    uint32_t days = 0U;
    uint16_t y;
    uint8_t m;
    for (y = 1970U; y < v->year; ++y)
        days += is_leap(y) ? 366U : 365U;
    for (m = 1U; m < v->month; ++m)
        days += month_days(v->year, m);
    days += v->day - 1U;
    return days * RTC_SECONDS_DAY + (uint32_t)v->hour * 3600U + (uint32_t)v->minute * 60U + v->second;
}

static void from_seconds(uint32_t s, lzport_rtc_datetime *o)
{
    uint32_t days = s / RTC_SECONDS_DAY, epoch = days, ds = s % RTC_SECONDS_DAY;
    uint16_t y = 1970U;
    uint8_t m = 1U;
    uint16_t yd;
    for (;;) {
        yd = is_leap(y) ? 366U : 365U;
        if (days < yd)
            break;
        days -= yd;
        ++y;
    }
    while (days >= month_days(y, m)) {
        days -= month_days(y, m);
        ++m;
    }
    o->year = y;
    o->month = m;
    o->day = (uint8_t)(days + 1U);
    o->weekday = (uint8_t)(((epoch + 3U) % 7U) + 1U);
    o->hour = (uint8_t)(ds / 3600U);
    o->minute = (uint8_t)((ds % 3600U) / 60U);
    o->second = (uint8_t)(ds % 60U);
}

lzport_status lzport_rtc_init(uint32_t now_ms)
{
    static enum { START, CLOCK_WAIT, SYNC_WAIT, WRITE_WAIT } stage;
    static uint32_t started;
    static bool internal, retained;

    if (g_status != LZPORT_EBUSY)
        return g_status;

    uint32_t limit = RTC_IO_TIMEOUT_MS;
    switch (stage) {
    case START: {
        rcu_periph_clock_enable(RCU_PMU);
        rcu_periph_clock_enable(RCU_BKPI);

        /* GD32F503 ignores writes to BKPWEN while PMU_CTL0.UNLOCK is clear.
         * Unlock before enabling backup writes or LXTALEN will stay clear.
         * Restore the previous PMU lock without clearing BKPWEN. */
        bool locked = (PMU_CTL0 & PMU_CTL0_UNLOCK) == 0U;
        if (locked)
            pmu_unlock();
        pmu_backup_write_enable();
        if (locked)
            pmu_lock();

        if (!(PMU_CTL0 & PMU_CTL0_BKPWEN)) {
            g_status = LZPORT_EIO;
            return g_status;
        }

        /* Release an existing reset, never reset a running backup domain. */
        if (RCU_BDCTL & RCU_BDCTL_BKPRST)
            rcu_bkp_reset_disable();

        uint32_t source = RCU_BDCTL & RCU_BDCTL_RTCSRC;
        if (source != RCU_RTCSRC_NONE && source != RCU_RTCSRC_LXTAL && source != RCU_RTCSRC_IRC40K) {
            g_status = LZPORT_EIO;
            return g_status;
        }
        internal = source == RCU_RTCSRC_IRC40K;
        retained = source != RCU_RTCSRC_NONE && (RCU_BDCTL & RCU_BDCTL_RTCEN);
        rcu_osci_on(internal ? RCU_IRC40K : RCU_LXTAL);
        started = now_ms;
        stage = CLOCK_WAIT;
        break;
    }
    case CLOCK_WAIT:
        if (rcu_flag_get(internal ? RCU_FLAG_IRC40KSTB : RCU_FLAG_LXTALSTB) == RESET) {
            if (!internal)
                limit = RTC_LXTAL_TIMEOUT_MS;
            break;
        }
        if ((RCU_BDCTL & RCU_BDCTL_RTCSRC) == RCU_RTCSRC_NONE)
            rcu_rtc_clock_config(RCU_RTCSRC_LXTAL);
        rcu_periph_clock_enable(RCU_RTC);
        RTC_CTL &= ~RTC_CTL_RSYNF;
        started = now_ms;
        stage = SYNC_WAIT;
        break;

    case SYNC_WAIT: {
        const uint32_t flags = RTC_CTL_RSYNF | RTC_CTL_LWOFF;
        if ((RTC_CTL & flags) != flags)
            break;
        g_prescaler = internal ? RTC_PRESCALER_IRC40K : RTC_PRESCALER_LXTAL;
        /* Hardware already running: RTCSRC + RTCEN is enough; skip rewrite. */
        if (retained) {
            g_status = LZPORT_OK;
            return g_status;
        }
        rtc_prescaler_set(g_prescaler);
        started = now_ms;
        stage = WRITE_WAIT;
        break;
    }
    case WRITE_WAIT:
        if (!(RTC_CTL & RTC_CTL_LWOFF))
            break;
        g_status = LZPORT_OK;
        return g_status;
    }
    if (now_ms - started >= limit)
        g_status = LZPORT_ETIMEOUT;
    return g_status;
}

lzport_status lzport_rtc_get(lzport_rtc_datetime *out)
{
    uint32_t first, second, div;
    if (out == 0)
        return LZPORT_EINVAL;
    if (g_status != LZPORT_OK)
        return g_status;
    if (bkp_read_data(BKP_DATA_0) != RTC_TIME_SET)
        return LZPORT_EIO;
    do {
        first = rtc_counter_get();
        div = rtc_divider_get();
        second = rtc_counter_get();
    } while (first != second);
    from_seconds(first, out);
    out->millisecond =
        (g_prescaler != 0U && div <= g_prescaler) ? (uint16_t)(((g_prescaler - div) * 1000U) / (g_prescaler + 1U)) : 0U;
    return LZPORT_OK;
}

lzport_status lzport_rtc_set(const lzport_rtc_datetime *value)
{
    if (!datetime_valid(value))
        return LZPORT_EINVAL;
    if (g_status != LZPORT_OK)
        return g_status;
    if (rtc_lwoff_wait() != SUCCESS)
        return LZPORT_ETIMEOUT;
    rtc_counter_set(to_seconds(value));
    if (rtc_lwoff_wait() != SUCCESS)
        return LZPORT_ETIMEOUT;
    bkp_write_data(BKP_DATA_0, RTC_TIME_SET);
    return bkp_read_data(BKP_DATA_0) == RTC_TIME_SET ? LZPORT_OK : LZPORT_EIO;
}
