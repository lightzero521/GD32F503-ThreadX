#include "lzport/timer.h"

#include "gd32f50x_misc.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_timer.h"

#define TIMER_IRQ_PREEMPT 5U
#define TIMER_IRQ_SUB 0U

typedef struct {
    uint32_t reg;
    rcu_periph_enum clock;
    IRQn_Type irq;
} timer_hw;
typedef struct {
    lzport_timer_cb callback;
    void *user;
    uint8_t configured, active, repeating;
} timer_state;

static const timer_hw g_hw[LZPORT_TIMER_COUNT] = {{TIMER5, RCU_TIMER5, TIMER5_IRQn}, {TIMER6, RCU_TIMER6, TIMER6_IRQn}};
static timer_state g_state[LZPORT_TIMER_COUNT];

static int timebase_calculate(uint32_t interval_us, uint16_t *psc, uint16_t *period)
{
    uint64_t ticks, div, counts;
    uint32_t apb = rcu_clock_freq_get(CK_APB1);
    uint32_t timer_clock = apb == rcu_clock_freq_get(CK_AHB) ? apb : apb * 2U;
    ticks = ((uint64_t)timer_clock * interval_us + 999999ULL) / 1000000ULL;
    if (ticks == 0U)
        ticks = 1U;
    div = (ticks + 65535ULL) / 65536ULL;
    if (div > 65536ULL)
        return 0;
    counts = (ticks + div - 1ULL) / div;
    *psc = (uint16_t)(div - 1ULL);
    *period = (uint16_t)(counts - 1ULL);
    return 1;
}

lzport_status lzport_timer_init(lzport_timer timer, const lzport_timer_config *cfg)
{
    timer_parameter_struct init;
    uint16_t psc, period;
    if ((uint32_t)timer >= LZPORT_TIMER_COUNT || cfg == 0 || cfg->interval_us == 0U ||
        (uint32_t)cfg->mode >= LZPORT_TIMER_MODE_COUNT || cfg->callback == 0 ||
        !timebase_calculate(cfg->interval_us, &psc, &period))
        return LZPORT_EINVAL;
    rcu_periph_clock_enable(g_hw[timer].clock);
    nvic_irq_disable(g_hw[timer].irq);
    NVIC_ClearPendingIRQ(g_hw[timer].irq);
    timer_disable(g_hw[timer].reg);
    timer_deinit(g_hw[timer].reg);
    timer_struct_para_init(&init);
    init.prescaler = psc;
    init.period = period;
    init.alignedmode = TIMER_COUNTER_EDGE;
    init.counterdirection = TIMER_COUNTER_UP;
    init.clockdivision = TIMER_CKDIV_DIV1;
    init.repetitioncounter = 0U;
    timer_init(g_hw[timer].reg, &init);
    timer_single_pulse_mode_config(g_hw[timer].reg, cfg->mode == LZPORT_TIMER_SINGLE_SHOT ? TIMER_SP_MODE_SINGLE
                                                                                          : TIMER_SP_MODE_REPETITIVE);
    timer_interrupt_flag_clear(g_hw[timer].reg, TIMER_INT_FLAG_UP);
    timer_interrupt_enable(g_hw[timer].reg, TIMER_INT_UP);
    g_state[timer].callback = cfg->callback;
    g_state[timer].user = cfg->user;
    g_state[timer].repeating = cfg->mode == LZPORT_TIMER_REPEATING;
    g_state[timer].active = 0U;
    g_state[timer].configured = 1U;
    nvic_irq_enable(g_hw[timer].irq, TIMER_IRQ_PREEMPT, TIMER_IRQ_SUB);
    return LZPORT_OK;
}

lzport_status lzport_timer_deinit(lzport_timer timer)
{
    if ((uint32_t)timer >= LZPORT_TIMER_COUNT || !g_state[timer].configured)
        return LZPORT_EINVAL;
    timer_disable(g_hw[timer].reg);
    timer_interrupt_disable(g_hw[timer].reg, TIMER_INT_UP);
    nvic_irq_disable(g_hw[timer].irq);
    timer_deinit(g_hw[timer].reg);
    NVIC_ClearPendingIRQ(g_hw[timer].irq);
    rcu_periph_clock_disable(g_hw[timer].clock);
    g_state[timer].configured = g_state[timer].active = 0U;
    g_state[timer].callback = 0;
    g_state[timer].user = 0;
    return LZPORT_OK;
}

lzport_status lzport_timer_start(lzport_timer timer)
{
    if ((uint32_t)timer >= LZPORT_TIMER_COUNT || !g_state[timer].configured)
        return LZPORT_EINVAL;
    timer_disable(g_hw[timer].reg);
    timer_counter_value_config(g_hw[timer].reg, 0U);
    timer_interrupt_flag_clear(g_hw[timer].reg, TIMER_INT_FLAG_UP);
    NVIC_ClearPendingIRQ(g_hw[timer].irq);
    g_state[timer].active = 1U;
    timer_enable(g_hw[timer].reg);
    return LZPORT_OK;
}

lzport_status lzport_timer_stop(lzport_timer timer)
{
    if ((uint32_t)timer >= LZPORT_TIMER_COUNT || !g_state[timer].configured)
        return LZPORT_EINVAL;
    timer_disable(g_hw[timer].reg);
    timer_interrupt_flag_clear(g_hw[timer].reg, TIMER_INT_FLAG_UP);
    NVIC_ClearPendingIRQ(g_hw[timer].irq);
    g_state[timer].active = 0U;
    return LZPORT_OK;
}

bool lzport_timer_is_active(lzport_timer timer)
{
    return (uint32_t)timer < LZPORT_TIMER_COUNT && g_state[timer].active != 0U;
}

static void timer_irq(lzport_timer timer)
{
    if (timer_interrupt_flag_get(g_hw[timer].reg, TIMER_INT_FLAG_UP) == RESET)
        return;
    timer_interrupt_flag_clear(g_hw[timer].reg, TIMER_INT_FLAG_UP);
    if (!g_state[timer].configured || !g_state[timer].active)
        return;
    if (!g_state[timer].repeating) {
        g_state[timer].active = 0U;
        timer_disable(g_hw[timer].reg);
    }
    g_state[timer].callback(timer, g_state[timer].user);
}

#ifndef LZPORT_TIMER_EXTERNAL_IRQ_HANDLERS
void TIMER5_IRQHandler(void)
{
    timer_irq(LZPORT_TIMER_0);
}
void TIMER6_IRQHandler(void)
{
    timer_irq(LZPORT_TIMER_1);
}
#endif
