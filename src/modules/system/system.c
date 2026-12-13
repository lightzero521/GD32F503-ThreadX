#include "system.h"

#include <sys/time.h>

#include "gd32f50x.h"
#include "lzport/rtc.h"
#include "tx_api.h"

static TX_TIMER rtc_timer;

static void rtc_poll(ULONG arg)
{
    (void)arg;
    if (lzport_rtc_init(system_uptime_ms()) != LZPORT_EBUSY)
        (void)tx_timer_deactivate(&rtc_timer);
}

static int64_t system_clock_unix(void)
{
    return (int64_t)(((uint64_t)tx_time_get()) / TX_TIMER_TICKS_PER_SECOND);
}

int system_clock_init(void)
{
    const ULONG period = (TX_TIMER_TICKS_PER_SECOND + 199U) / 200U; /* 5 ms */
    if (lzport_rtc_init(system_uptime_ms()) != LZPORT_EBUSY)
        return -1;
    return tx_timer_create(&rtc_timer, "rtc", rtc_poll, 0, period, period, TX_AUTO_ACTIVATE) == TX_SUCCESS ? 0 : -1;
}

uint32_t system_uptime_ms(void)
{
    return (uint32_t)(((uint64_t)tx_time_get() * 1000ULL) / TX_TIMER_TICKS_PER_SECOND);
}

uint32_t system_core_clock_hz(void)
{
    SystemCoreClockUpdate();
    return SystemCoreClock;
}

const char *system_build_time(void)
{
    return __DATE__ " " __TIME__;
}

int syscalls_gettimeofday_port(struct timeval *tv, struct timezone *tz)
{
    (void)tz;
    if (tv == 0)
        return -1;
    tv->tv_sec = (time_t)system_clock_unix();
    tv->tv_usec = 0;
    return 0;
}
