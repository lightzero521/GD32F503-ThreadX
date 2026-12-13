#include "lzport/serial.h"

#include "gd32f50x_dma.h"
#include "gd32f50x_gpio.h"
#include "gd32f50x_misc.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_usart.h"

#define SERIAL_PORT_COUNT 5U
#define SERIAL_DMA_COUNT 2U
#define SERIAL_DMA_UNBOUND 0xFFU
#define SERIAL_DMA_MAX_TRANSFER 65535U
#define SERIAL_POLL_TIMEOUT 100000U
#define SERIAL_IRQ_RX_PRIORITY 2U
#define SERIAL_IRQ_TX_PRIORITY 4U

typedef enum { SERIAL_TX = 0, SERIAL_RX = 1 } serial_direction;

typedef struct {
    uint32_t usart;
    rcu_periph_enum clock;
    IRQn_Type irq;
} serial_hw;

typedef struct {
    uint32_t len;
    lzport_serial_done_cb done;
    void *user;
    uint8_t controller;
    uint8_t channel;
    uint8_t request;
    volatile uint8_t busy;
} serial_dma_binding;

typedef struct {
    serial_dma_binding tx;
    serial_dma_binding rx;
} serial_state;

static const serial_hw g_hw[SERIAL_PORT_COUNT] = {{USART0, RCU_USART0, USART0_IRQn},
                                                  {USART1, RCU_USART1, USART1_IRQn},
                                                  {USART2, RCU_USART2, USART2_IRQn},
                                                  {UART3, RCU_UART3, UART3_IRQn},
                                                  {UART4, RCU_UART4, UART4_IRQn}};

static const uint32_t g_dma[SERIAL_DMA_COUNT] = {DMA0, DMA1};
static const rcu_periph_enum g_dma_clock[SERIAL_DMA_COUNT] = {RCU_DMA0, RCU_DMA1};
static const IRQn_Type g_dma_irq[SERIAL_DMA_COUNT][7] = {
    {DMA0_Channel0_IRQn, DMA0_Channel1_IRQn, DMA0_Channel2_IRQn, DMA0_Channel3_IRQn, DMA0_Channel4_IRQn,
     DMA0_Channel5_IRQn, DMA0_Channel6_IRQn},
    {DMA1_Channel0_IRQn, DMA1_Channel1_IRQn, DMA1_Channel2_IRQn, DMA1_Channel3_IRQn, DMA1_Channel4_IRQn, (IRQn_Type)0,
     (IRQn_Type)0}};

/* DMAMUX MUXID from the F50x library: USART0..UART3 TX/RX. UART4 has no DMA request. */
static const uint8_t g_dma_request[SERIAL_PORT_COUNT][2] = {{21U, 20U},
                                                            {23U, 22U},
                                                            {25U, 24U},
                                                            {27U, 26U},
                                                            {SERIAL_DMA_UNBOUND, SERIAL_DMA_UNBOUND}};

static uint8_t g_dma_owner[SERIAL_DMA_COUNT][7];
static serial_state g_state[SERIAL_PORT_COUNT];
static uint8_t g_initialized;

static uint8_t serial_dma_channel_count(uint8_t controller)
{
    return controller == 0U ? 7U : 5U;
}

static serial_dma_binding *serial_binding(uint8_t port, serial_direction direction)
{
    return direction == SERIAL_TX ? &g_state[port].tx : &g_state[port].rx;
}

static void serial_binding_reset(serial_dma_binding *binding)
{
    binding->len = 0U;
    binding->done = 0;
    binding->user = 0;
    binding->controller = SERIAL_DMA_UNBOUND;
    binding->channel = SERIAL_DMA_UNBOUND;
    binding->request = SERIAL_DMA_UNBOUND;
    binding->busy = 0U;
}

static void serial_idle_clear(uint32_t usart)
{
    volatile uint32_t clear = USART_STAT0(usart);
    clear = USART_DATA(usart);
    (void)clear;
}

static int pin_eq(const lzport_serial_pin *p, lzport_gpio_port port, lzport_gpio_pin pin, lzport_gpio_af af)
{
    return p->port == port && p->pin == pin && p->af == af;
}

static int serial_config_pins(uint8_t port, const lzport_serial_config *cfg)
{
    if (port == 0U) {
        return (pin_eq(&cfg->tx, LZPORT_GPIO_A, LZPORT_GPIO_PIN_9, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_A, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_0)) ||
               (pin_eq(&cfg->tx, LZPORT_GPIO_B, LZPORT_GPIO_PIN_6, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_B, LZPORT_GPIO_PIN_7, LZPORT_GPIO_AF_0));
    }
    if (port == 1U) {
        return (pin_eq(&cfg->tx, LZPORT_GPIO_A, LZPORT_GPIO_PIN_2, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_A, LZPORT_GPIO_PIN_3, LZPORT_GPIO_AF_0)) ||
               (pin_eq(&cfg->tx, LZPORT_GPIO_D, LZPORT_GPIO_PIN_5, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_D, LZPORT_GPIO_PIN_6, LZPORT_GPIO_AF_0));
    }
    if (port == 2U) {
        return (pin_eq(&cfg->tx, LZPORT_GPIO_B, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_1) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_B, LZPORT_GPIO_PIN_11, LZPORT_GPIO_AF_1)) ||
               (pin_eq(&cfg->tx, LZPORT_GPIO_C, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_C, LZPORT_GPIO_PIN_11, LZPORT_GPIO_AF_0)) ||
               (pin_eq(&cfg->tx, LZPORT_GPIO_D, LZPORT_GPIO_PIN_8, LZPORT_GPIO_AF_0) &&
                pin_eq(&cfg->rx, LZPORT_GPIO_D, LZPORT_GPIO_PIN_9, LZPORT_GPIO_AF_0));
    }
    if (port == 3U) {
        return pin_eq(&cfg->tx, LZPORT_GPIO_C, LZPORT_GPIO_PIN_10, LZPORT_GPIO_AF_1) &&
               pin_eq(&cfg->rx, LZPORT_GPIO_C, LZPORT_GPIO_PIN_11, LZPORT_GPIO_AF_1);
    }
    return pin_eq(&cfg->tx, LZPORT_GPIO_C, LZPORT_GPIO_PIN_12, LZPORT_GPIO_AF_1) &&
           pin_eq(&cfg->rx, LZPORT_GPIO_D, LZPORT_GPIO_PIN_2, LZPORT_GPIO_AF_1);
}

static void serial_finish(uint8_t port, serial_direction direction, lzport_status status, uint32_t actual)
{
    serial_dma_binding *binding = serial_binding(port, direction);
    lzport_serial_done_cb done = binding->done;
    void *user = binding->user;

    binding->len = 0U;
    binding->done = 0;
    binding->user = 0;
    binding->busy = 0U;
    if (done != 0)
        done(port, status, actual, user);
}

static void serial_dma_setup(uint8_t port, serial_direction direction, uint8_t controller, uint8_t channel,
                             uint8_t request)
{
    dma_parameter_struct init;

    rcu_periph_clock_enable(RCU_DMAMUX);
    rcu_periph_clock_enable(g_dma_clock[controller]);
    dma_deinit(g_dma[controller], (dma_channel_enum)channel);
    dma_struct_para_init(&init);
    init.request = RM_CHXCFG_MUXID(request);
    init.periph_addr = (uint32_t)&USART_DATA(g_hw[port].usart);
    init.periph_width = DMA_PERIPHERAL_WIDTH_8BIT;
    init.memory_width = DMA_MEMORY_WIDTH_8BIT;
    init.number = 0U;
    init.priority = direction == SERIAL_RX ? DMA_PRIORITY_HIGH : DMA_PRIORITY_MEDIUM;
    init.periph_inc = DMA_PERIPH_INCREASE_DISABLE;
    init.memory_inc = DMA_MEMORY_INCREASE_ENABLE;
    init.direction = (direction == SERIAL_TX) ? DMA_MEMORY_TO_PERIPHERAL : DMA_PERIPHERAL_TO_MEMORY;
    init.circular_mode = DMA_CIRCULAR_MODE_DISABLE;
    dma_init(g_dma[controller], (dma_channel_enum)channel, &init);
    dma_interrupt_enable(g_dma[controller], (dma_channel_enum)channel, DMA_INT_FTF | DMA_INT_ERR);
    nvic_irq_enable(g_dma_irq[controller][channel],
                    direction == SERIAL_RX ? SERIAL_IRQ_RX_PRIORITY : SERIAL_IRQ_TX_PRIORITY, 0U);
}

static lzport_status serial_dma_bind(uint8_t port, serial_direction direction, uint8_t controller, uint8_t channel,
                                     uint8_t request)
{
    serial_dma_binding *binding;
    uint8_t owner;
    uint8_t expected;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U || controller >= SERIAL_DMA_COUNT ||
        channel >= serial_dma_channel_count(controller))
        return LZPORT_EINVAL;

    expected = g_dma_request[port][direction];
    if (expected == SERIAL_DMA_UNBOUND)
        return LZPORT_EINVAL;
    if (request == 0U)
        request = expected;
    else if (request != expected)
        return LZPORT_EINVAL;

    binding = serial_binding(port, direction);
    owner = (uint8_t)(1U + port * 2U + (uint8_t)direction);
    if (binding->busy != 0U || (g_dma_owner[controller][channel] != 0U && g_dma_owner[controller][channel] != owner))
        return LZPORT_EBUSY;

    if (binding->controller != SERIAL_DMA_UNBOUND) {
        dma_channel_disable(g_dma[binding->controller], (dma_channel_enum)binding->channel);
        g_dma_owner[binding->controller][binding->channel] = 0U;
    }

    serial_dma_setup(port, direction, controller, channel, request);
    g_dma_owner[controller][channel] = owner;
    binding->controller = controller;
    binding->channel = channel;
    binding->request = request;

    if (direction == SERIAL_TX) {
        usart_dma_transmit_config(g_hw[port].usart, USART_DENT_ENABLE);
    } else {
        usart_dma_receive_config(g_hw[port].usart, USART_DENR_ENABLE);
        serial_idle_clear(g_hw[port].usart);
        usart_interrupt_enable(g_hw[port].usart, USART_INT_IDLE);
        nvic_irq_enable(g_hw[port].irq, SERIAL_IRQ_RX_PRIORITY, 0U);
    }

    return LZPORT_OK;
}

static lzport_status serial_start(uint8_t port, serial_direction direction, void *buffer, uint32_t len,
                                  lzport_serial_done_cb done, void *user)
{
    serial_dma_binding *binding;
    uint32_t dma;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U || buffer == 0 || len == 0U ||
        len > SERIAL_DMA_MAX_TRANSFER)
        return LZPORT_EINVAL;

    binding = serial_binding(port, direction);
    if (binding->controller == SERIAL_DMA_UNBOUND)
        return LZPORT_EINVAL;
    if (binding->busy != 0U)
        return LZPORT_EBUSY;

    binding->busy = 1U;
    binding->len = len;
    binding->done = done;
    binding->user = user;

    dma = g_dma[binding->controller];
    dma_channel_disable(dma, (dma_channel_enum)binding->channel);
    dma_interrupt_flag_clear(dma, (dma_channel_enum)binding->channel, DMA_INT_FLAG_GIF);
    if (direction == SERIAL_RX)
        serial_idle_clear(g_hw[port].usart);
    dma_memory_address_config(dma, (dma_channel_enum)binding->channel, (uint32_t)buffer);
    dma_transfer_number_config(dma, (dma_channel_enum)binding->channel, len);
    dma_channel_enable(dma, (dma_channel_enum)binding->channel);
    return LZPORT_OK;
}

lzport_status lzport_serial_init(uint8_t port, const lzport_serial_config *cfg)
{
    if (port >= SERIAL_PORT_COUNT || cfg == 0 || cfg->baud == 0U || cfg->data_bits != LZPORT_SERIAL_DATA_BITS_8 ||
        cfg->parity != LZPORT_SERIAL_PARITY_NONE || cfg->stop_bits >= LZPORT_SERIAL_STOP_BITS_COUNT ||
        !serial_config_pins(port, cfg))
        return LZPORT_EINVAL;

    if ((g_initialized & (1U << port)) != 0U)
        (void)lzport_serial_dma_unbind(port);
    else {
        serial_binding_reset(&g_state[port].tx);
        serial_binding_reset(&g_state[port].rx);
    }

    rcu_periph_clock_enable(g_hw[port].clock);
    lzport_gpio_mode_af_output(cfg->tx.port, cfg->tx.pin, cfg->tx.af, LZPORT_GPIO_SPEED_VERY_HIGH,
                               LZPORT_GPIO_PUSH_PULL);
    lzport_gpio_mode_af_input(cfg->rx.port, cfg->rx.pin, cfg->rx.af, LZPORT_GPIO_PULL_UP);

    usart_deinit(g_hw[port].usart);
    usart_baudrate_set(g_hw[port].usart, cfg->baud);
    usart_word_length_set(g_hw[port].usart, USART_WL_8BIT);
    usart_parity_config(g_hw[port].usart, USART_PM_NONE);
    usart_stop_bit_set(g_hw[port].usart,
                       (cfg->stop_bits == LZPORT_SERIAL_STOP_BITS_2) ? USART_STB_2BIT : USART_STB_1BIT);
    usart_transmit_config(g_hw[port].usart, USART_TRANSMIT_ENABLE);
    usart_receive_config(g_hw[port].usart, USART_RECEIVE_ENABLE);
    usart_enable(g_hw[port].usart);
    g_initialized |= (uint8_t)(1U << port);
    return LZPORT_OK;
}

lzport_status lzport_serial_deinit(uint8_t port)
{
    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U)
        return LZPORT_EINVAL;

    (void)lzport_serial_dma_unbind(port);
    usart_disable(g_hw[port].usart);
    usart_deinit(g_hw[port].usart);
    rcu_periph_clock_disable(g_hw[port].clock);
    g_initialized &= (uint8_t)~(1U << port);
    return LZPORT_OK;
}

lzport_status lzport_serial_dma_bind_tx(uint8_t port, uint8_t controller, uint8_t channel, uint8_t request)
{
    return serial_dma_bind(port, SERIAL_TX, controller, channel, request);
}

lzport_status lzport_serial_dma_bind_rx(uint8_t port, uint8_t controller, uint8_t channel, uint8_t request)
{
    return serial_dma_bind(port, SERIAL_RX, controller, channel, request);
}

lzport_status lzport_serial_dma_unbind(uint8_t port)
{
    serial_dma_binding *binding;
    uint8_t direction;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U)
        return LZPORT_EINVAL;

    usart_dma_transmit_config(g_hw[port].usart, USART_DENT_DISABLE);
    usart_dma_receive_config(g_hw[port].usart, USART_DENR_DISABLE);
    usart_interrupt_disable(g_hw[port].usart, USART_INT_IDLE);

    for (direction = 0U; direction < 2U; ++direction) {
        binding = serial_binding(port, (serial_direction)direction);
        if (binding->controller != SERIAL_DMA_UNBOUND) {
            dma_channel_disable(g_dma[binding->controller], (dma_channel_enum)binding->channel);
            dma_interrupt_flag_clear(g_dma[binding->controller], (dma_channel_enum)binding->channel, DMA_INT_FLAG_GIF);
            g_dma_owner[binding->controller][binding->channel] = 0U;
        }
        serial_binding_reset(binding);
    }

    return LZPORT_OK;
}

lzport_status lzport_serial_write(uint8_t port, const uint8_t *buf, uint32_t len)
{
    uint32_t i;
    uint32_t timeout;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U || (buf == 0 && len != 0U))
        return LZPORT_EINVAL;
    if (g_state[port].tx.busy != 0U)
        return LZPORT_EBUSY;

    for (i = 0U; i < len; ++i) {
        timeout = SERIAL_POLL_TIMEOUT;
        while (usart_flag_get(g_hw[port].usart, USART_FLAG_TBE) == RESET) {
            if (timeout-- == 0U)
                return LZPORT_ETIMEOUT;
        }
        usart_data_transmit(g_hw[port].usart, buf[i]);
    }

    timeout = SERIAL_POLL_TIMEOUT;
    while (usart_flag_get(g_hw[port].usart, USART_FLAG_TC) == RESET) {
        if (timeout-- == 0U)
            return LZPORT_ETIMEOUT;
    }
    return LZPORT_OK;
}

lzport_status lzport_serial_read(uint8_t port, uint8_t *buf, uint32_t len, uint32_t timeout_cycles)
{
    uint32_t i;
    uint32_t timeout;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U || (buf == 0 && len != 0U))
        return LZPORT_EINVAL;
    if (g_state[port].rx.busy != 0U)
        return LZPORT_EBUSY;

    for (i = 0U; i < len; ++i) {
        timeout = timeout_cycles;
        while (usart_flag_get(g_hw[port].usart, USART_FLAG_RBNE) == RESET) {
            if (timeout-- == 0U)
                return LZPORT_ETIMEOUT;
        }
        buf[i] = (uint8_t)usart_data_receive(g_hw[port].usart);
    }
    return LZPORT_OK;
}

lzport_status lzport_serial_write_async(uint8_t port, const uint8_t *buf, uint32_t len, lzport_serial_done_cb done,
                                        void *user)
{
    return serial_start(port, SERIAL_TX, (void *)buf, len, done, user);
}

lzport_status lzport_serial_read_async(uint8_t port, uint8_t *buf, uint32_t len, lzport_serial_done_cb done, void *user)
{
    return serial_start(port, SERIAL_RX, buf, len, done, user);
}

static lzport_status serial_abort(uint8_t port, serial_direction direction)
{
    serial_dma_binding *binding;

    if (port >= SERIAL_PORT_COUNT || (g_initialized & (1U << port)) == 0U)
        return LZPORT_EINVAL;

    binding = serial_binding(port, direction);
    if (binding->controller == SERIAL_DMA_UNBOUND || binding->busy == 0U)
        return LZPORT_EINVAL;

    dma_channel_disable(g_dma[binding->controller], (dma_channel_enum)binding->channel);
    dma_interrupt_flag_clear(g_dma[binding->controller], (dma_channel_enum)binding->channel, DMA_INT_FLAG_GIF);
    binding->len = 0U;
    binding->done = 0;
    binding->user = 0;
    binding->busy = 0U;
    return LZPORT_OK;
}

lzport_status lzport_serial_write_abort(uint8_t port)
{
    return serial_abort(port, SERIAL_TX);
}

lzport_status lzport_serial_read_abort(uint8_t port)
{
    return serial_abort(port, SERIAL_RX);
}

void lzport_serial_dma_irq(uint8_t controller, uint8_t channel)
{
    uint8_t owner;
    uint8_t value;
    uint8_t port;
    serial_direction direction;
    serial_dma_binding *binding;
    lzport_status status;
    uint32_t remaining;

    if (controller >= SERIAL_DMA_COUNT || channel >= serial_dma_channel_count(controller))
        return;
    if (dma_interrupt_flag_get(g_dma[controller], (dma_channel_enum)channel, DMA_INT_FLAG_FTF) == RESET &&
        dma_interrupt_flag_get(g_dma[controller], (dma_channel_enum)channel, DMA_INT_FLAG_ERR) == RESET)
        return;

    status = (dma_interrupt_flag_get(g_dma[controller], (dma_channel_enum)channel, DMA_INT_FLAG_ERR) == SET)
                 ? LZPORT_EIO
                 : LZPORT_OK;
    dma_interrupt_flag_clear(g_dma[controller], (dma_channel_enum)channel, DMA_INT_FLAG_GIF);

    owner = g_dma_owner[controller][channel];
    if (owner == 0U)
        return;

    value = (uint8_t)(owner - 1U);
    port = value / 2U;
    direction = (value & 1U) == 0U ? SERIAL_TX : SERIAL_RX;
    binding = serial_binding(port, direction);
    if (binding->busy == 0U || binding->controller != controller || binding->channel != channel)
        return;

    dma_channel_disable(g_dma[controller], (dma_channel_enum)channel);
    remaining = dma_transfer_number_get(g_dma[controller], (dma_channel_enum)channel);
    serial_finish(port, direction, status, (binding->len >= remaining) ? (binding->len - remaining) : 0U);
}

void lzport_serial_usart_irq(uint8_t port)
{
    serial_dma_binding *rx;
    uint32_t remaining;

    if (port >= SERIAL_PORT_COUNT || usart_interrupt_flag_get(g_hw[port].usart, USART_INT_FLAG_IDLE) == RESET)
        return;

    rx = &g_state[port].rx;
    if (rx->controller == SERIAL_DMA_UNBOUND || rx->busy == 0U) {
        serial_idle_clear(g_hw[port].usart);
        return;
    }

    dma_channel_disable(g_dma[rx->controller], (dma_channel_enum)rx->channel);
    serial_idle_clear(g_hw[port].usart);
    dma_interrupt_flag_clear(g_dma[rx->controller], (dma_channel_enum)rx->channel, DMA_INT_FLAG_GIF);
    remaining = dma_transfer_number_get(g_dma[rx->controller], (dma_channel_enum)rx->channel);
    serial_finish(port, SERIAL_RX, LZPORT_OK, (rx->len >= remaining) ? (rx->len - remaining) : 0U);
}

#ifndef LZPORT_SERIAL_EXTERNAL_IRQ_HANDLERS
#define SERIAL_DMA_ISR(name, controller, channel)                                                                      \
    void name(void)                                                                                                    \
    {                                                                                                                  \
        lzport_serial_dma_irq((controller), (channel));                                                                \
    }
#define SERIAL_USART_ISR(name, port)                                                                                   \
    void name(void)                                                                                                    \
    {                                                                                                                  \
        lzport_serial_usart_irq((port));                                                                               \
    }

SERIAL_DMA_ISR(DMA0_Channel0_IRQHandler, 0U, 0U)
SERIAL_DMA_ISR(DMA0_Channel1_IRQHandler, 0U, 1U)
SERIAL_DMA_ISR(DMA0_Channel2_IRQHandler, 0U, 2U)
SERIAL_DMA_ISR(DMA0_Channel3_IRQHandler, 0U, 3U)
SERIAL_DMA_ISR(DMA0_Channel4_IRQHandler, 0U, 4U)
SERIAL_DMA_ISR(DMA0_Channel5_IRQHandler, 0U, 5U)
SERIAL_DMA_ISR(DMA0_Channel6_IRQHandler, 0U, 6U)
SERIAL_DMA_ISR(DMA1_Channel0_IRQHandler, 1U, 0U)
SERIAL_DMA_ISR(DMA1_Channel1_IRQHandler, 1U, 1U)
SERIAL_DMA_ISR(DMA1_Channel2_IRQHandler, 1U, 2U)
SERIAL_DMA_ISR(DMA1_Channel3_IRQHandler, 1U, 3U)
SERIAL_DMA_ISR(DMA1_Channel4_IRQHandler, 1U, 4U)

SERIAL_USART_ISR(USART0_IRQHandler, 0U)
SERIAL_USART_ISR(USART1_IRQHandler, 1U)
SERIAL_USART_ISR(USART2_IRQHandler, 2U)
SERIAL_USART_ISR(UART3_IRQHandler, 3U)
SERIAL_USART_ISR(UART4_IRQHandler, 4U)
#endif
