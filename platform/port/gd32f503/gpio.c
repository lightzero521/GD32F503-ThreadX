#include "lzport/gpio.h"

#include "gd32f50x_exti.h"
#include "gd32f50x_gpio.h"
#include "gd32f50x_misc.h"
#include "gd32f50x_rcu.h"

#define GPIO_IRQ_PREEMPT 5U
#define GPIO_IRQ_SUB 0U

typedef struct {
    lzport_gpio_irq_cb callback;
    void *user;
    lzport_gpio_port port;
    uint8_t attached;
} gpio_irq_state;

static gpio_irq_state g_irq[LZPORT_GPIO_PIN_COUNT];

#define GPIO_HW_PORT_COUNT 5U

static const uint32_t g_port[GPIO_HW_PORT_COUNT] = {GPIOA, GPIOB, GPIOC, GPIOD, GPIOE};

static const rcu_periph_enum g_clock[GPIO_HW_PORT_COUNT] = {RCU_GPIOA, RCU_GPIOB, RCU_GPIOC, RCU_GPIOD, RCU_GPIOE};

static int pin_valid(lzport_gpio_port port, lzport_gpio_pin pin)
{
    return ((uint32_t)port < GPIO_HW_PORT_COUNT) && ((uint32_t)pin < LZPORT_GPIO_PIN_COUNT);
}

static uint32_t pin_mask(lzport_gpio_pin pin)
{
    return 1UL << (uint32_t)pin;
}

static uint32_t output_speed(lzport_gpio_speed speed)
{
    static const uint32_t map[LZPORT_GPIO_SPEED_COUNT] = {GPIO_OSPEED_LEVEL0, GPIO_OSPEED_LEVEL1, GPIO_OSPEED_LEVEL2,
                                                          GPIO_OSPEED_LEVEL3};
    return map[speed];
}

static uint32_t input_pull(lzport_gpio_pull pull)
{
    if (pull == LZPORT_GPIO_PULL_UP)
        return GPIO_PUPD_PULLUP;
    if (pull == LZPORT_GPIO_PULL_DOWN)
        return GPIO_PUPD_PULLDOWN;
    return GPIO_PUPD_NONE;
}

static void clock_enable(lzport_gpio_port port, int af)
{
    rcu_periph_clock_enable(g_clock[port]);
    if (af != 0) {
        rcu_periph_clock_enable(RCU_AF);
        rcu_periph_clock_enable(RCU_SYSCFG);
    }
}

void lzport_gpio_mode_input(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_pull pull)
{
    if (!pin_valid(port, pin) || ((uint32_t)pull >= LZPORT_GPIO_PULL_COUNT))
        return;
    clock_enable(port, 0);
    gpio_mode_set(g_port[port], GPIO_MODE_INPUT, input_pull(pull), pin_mask(pin));
}

void lzport_gpio_mode_analog(lzport_gpio_port port, lzport_gpio_pin pin)
{
    if (!pin_valid(port, pin))
        return;
    clock_enable(port, 0);
    gpio_mode_set(g_port[port], GPIO_MODE_ANALOG, GPIO_PUPD_NONE, pin_mask(pin));
}

void lzport_gpio_mode_output(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_speed speed,
                             lzport_gpio_otype otype)
{
    uint8_t od;
    if (!pin_valid(port, pin) || ((uint32_t)speed >= LZPORT_GPIO_SPEED_COUNT) ||
        ((uint32_t)otype >= LZPORT_GPIO_OTYPE_COUNT))
        return;
    clock_enable(port, 0);
    od = (otype == LZPORT_GPIO_OPEN_DRAIN) ? GPIO_OTYPE_OD : GPIO_OTYPE_PP;
    gpio_mode_set(g_port[port], GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, pin_mask(pin));
    gpio_output_options_set(g_port[port], od, output_speed(speed), pin_mask(pin));
}

void lzport_gpio_mode_af_input(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_af af, lzport_gpio_pull pull)
{
    if (!pin_valid(port, pin) || ((uint32_t)af >= LZPORT_GPIO_AF_COUNT) || ((uint32_t)pull >= LZPORT_GPIO_PULL_COUNT))
        return;
    clock_enable(port, 1);
    gpio_af_set(g_port[port], AF((uint32_t)af), pin_mask(pin));
    gpio_mode_set(g_port[port], GPIO_MODE_AF, input_pull(pull), pin_mask(pin));
}

void lzport_gpio_mode_af_output(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_af af, lzport_gpio_speed speed,
                                lzport_gpio_otype otype)
{
    uint8_t od;
    if (!pin_valid(port, pin) || ((uint32_t)af >= LZPORT_GPIO_AF_COUNT) ||
        ((uint32_t)speed >= LZPORT_GPIO_SPEED_COUNT) || ((uint32_t)otype >= LZPORT_GPIO_OTYPE_COUNT))
        return;
    clock_enable(port, 1);
    od = (otype == LZPORT_GPIO_OPEN_DRAIN) ? GPIO_OTYPE_OD : GPIO_OTYPE_PP;
    gpio_af_set(g_port[port], AF((uint32_t)af), pin_mask(pin));
    gpio_mode_set(g_port[port], GPIO_MODE_AF, GPIO_PUPD_NONE, pin_mask(pin));
    gpio_output_options_set(g_port[port], od, output_speed(speed), pin_mask(pin));
}

void lzport_gpio_set(lzport_gpio_port port, lzport_gpio_pin pin)
{
    if (pin_valid(port, pin))
        gpio_bit_set(g_port[port], pin_mask(pin));
}

void lzport_gpio_reset(lzport_gpio_port port, lzport_gpio_pin pin)
{
    if (pin_valid(port, pin))
        gpio_bit_reset(g_port[port], pin_mask(pin));
}

void lzport_gpio_toggle(lzport_gpio_port port, lzport_gpio_pin pin)
{
    if (!pin_valid(port, pin))
        return;
    gpio_bit_write(g_port[port], pin_mask(pin), gpio_output_bit_get(g_port[port], pin_mask(pin)) == SET ? RESET : SET);
}

void lzport_gpio_write(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_level level)
{
    if (level == LZPORT_GPIO_HIGH)
        lzport_gpio_set(port, pin);
    else if (level == LZPORT_GPIO_LOW)
        lzport_gpio_reset(port, pin);
}

lzport_gpio_level lzport_gpio_read(lzport_gpio_port port, lzport_gpio_pin pin)
{
    if (!pin_valid(port, pin))
        return LZPORT_GPIO_LOW;
    return gpio_input_bit_get(g_port[port], pin_mask(pin)) == SET ? LZPORT_GPIO_HIGH : LZPORT_GPIO_LOW;
}

static IRQn_Type pin_irq(lzport_gpio_pin pin)
{
    static const IRQn_Type irq[16] = {EXTI0_IRQn,     EXTI1_IRQn,     EXTI2_IRQn,     EXTI3_IRQn,
                                      EXTI4_IRQn,     EXTI5_9_IRQn,   EXTI5_9_IRQn,   EXTI5_9_IRQn,
                                      EXTI5_9_IRQn,   EXTI5_9_IRQn,   EXTI10_15_IRQn, EXTI10_15_IRQn,
                                      EXTI10_15_IRQn, EXTI10_15_IRQn, EXTI10_15_IRQn, EXTI10_15_IRQn};
    return irq[pin];
}

static uint8_t group_in_use(lzport_gpio_pin pin)
{
    uint8_t first = (pin < LZPORT_GPIO_PIN_5) ? (uint8_t)pin : (pin < LZPORT_GPIO_PIN_10 ? 5U : 10U);
    uint8_t last = (pin < LZPORT_GPIO_PIN_5) ? (uint8_t)pin : (pin < LZPORT_GPIO_PIN_10 ? 9U : 15U);
    uint8_t i;
    for (i = first; i <= last; ++i)
        if (g_irq[i].attached != 0U)
            return 1U;
    return 0U;
}

lzport_status lzport_gpio_irq_attach(lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_irq_edge edge,
                                     lzport_gpio_irq_cb callback, void *user)
{
    uint32_t trigger;
    IRQn_Type irq;
    if (!pin_valid(port, pin) || (uint32_t)edge >= LZPORT_GPIO_IRQ_EDGE_COUNT || callback == 0)
        return LZPORT_EINVAL;
    if (g_irq[pin].attached != 0U && g_irq[pin].port != port)
        return LZPORT_EBUSY;
    clock_enable(port, 1);
    gpio_exti_source_select((uint8_t)port, (uint8_t)pin);
    trigger = edge == LZPORT_GPIO_IRQ_RISING ? EXTI_TRIG_RISING
                                             : (edge == LZPORT_GPIO_IRQ_FALLING ? EXTI_TRIG_FALLING : EXTI_TRIG_BOTH);
    exti_init(pin_mask(pin), EXTI_INTERRUPT, trigger);
    exti_interrupt_flag_clear(pin_mask(pin));
    g_irq[pin].callback = callback;
    g_irq[pin].user = user;
    g_irq[pin].port = port;
    g_irq[pin].attached = 1U;
    irq = pin_irq(pin);
    NVIC_ClearPendingIRQ(irq);
    nvic_irq_enable(irq, GPIO_IRQ_PREEMPT, GPIO_IRQ_SUB);
    return LZPORT_OK;
}

lzport_status lzport_gpio_irq_detach(lzport_gpio_port port, lzport_gpio_pin pin)
{
    IRQn_Type irq;
    if (!pin_valid(port, pin) || g_irq[pin].attached == 0U || g_irq[pin].port != port)
        return LZPORT_EINVAL;
    exti_interrupt_disable(pin_mask(pin));
    exti_interrupt_flag_clear(pin_mask(pin));
    g_irq[pin].callback = 0;
    g_irq[pin].user = 0;
    g_irq[pin].attached = 0U;
    irq = pin_irq(pin);
    if (group_in_use(pin) == 0U)
        nvic_irq_disable(irq);
    return LZPORT_OK;
}

static void gpio_irq_dispatch(uint8_t first, uint8_t last)
{
    uint8_t pin;
    for (pin = first; pin <= last; ++pin) {
        uint32_t line = 1UL << pin;
        lzport_gpio_irq_cb callback;
        void *user;
        if (exti_interrupt_flag_get(line) == RESET)
            continue;
        exti_interrupt_flag_clear(line);
        if (g_irq[pin].attached == 0U)
            continue;
        callback = g_irq[pin].callback;
        user = g_irq[pin].user;
        callback(g_irq[pin].port, (lzport_gpio_pin)pin, user);
    }
}

#ifndef LZPORT_GPIO_EXTERNAL_IRQ_HANDLERS
void EXTI0_IRQHandler(void)
{
    gpio_irq_dispatch(0U, 0U);
}
void EXTI1_IRQHandler(void)
{
    gpio_irq_dispatch(1U, 1U);
}
void EXTI2_IRQHandler(void)
{
    gpio_irq_dispatch(2U, 2U);
}
void EXTI3_IRQHandler(void)
{
    gpio_irq_dispatch(3U, 3U);
}
void EXTI4_IRQHandler(void)
{
    gpio_irq_dispatch(4U, 4U);
}
void EXTI5_9_IRQHandler(void)
{
    gpio_irq_dispatch(5U, 9U);
}
void EXTI10_15_IRQHandler(void)
{
    gpio_irq_dispatch(10U, 15U);
}
#endif
