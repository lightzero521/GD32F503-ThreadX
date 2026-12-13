# GD32F503VET6 USART/UART 引脚与 DMA 资源表

本文适用于 **GD32F503VET6（LQFP100）**，并与当前
[`serial.c`](./serial.c) 中的 LZPort 实现保持一致。表中的 `port` 是
LZPort 逻辑实例号，不是芯片外设名称中的数字。

## LZPort 实例

| LZPort `port` | 芯片外设 | 外设总线 | 外设中断 |
|---:|---|---|---|
| 0 | USART0 | APB2 | `USART0_IRQn` |
| 1 | USART1 | APB1 | `USART1_IRQn` |
| 2 | USART2 | APB1 | `USART2_IRQn` |
| 3 | UART3 | APB1 | `UART3_IRQn` |
| 4 | UART4 | APB1 | `UART4_IRQn` |

## TX/RX 引脚复用

GD32F503 使用每引脚独立 AF（AF0..AF8），不是 F303 那种 AFIO 整组重映射。
`lzport_serial_init()` 必须传入数据手册中的 AF 编号。

| `port` | 外设 | TX | RX | AF |
|---:|---|---|---|---|
| 0 | USART0 | PA9 | PA10 | AF0 |
| 0 | USART0 | PB6 | PB7 | AF0 |
| 1 | USART1 | PA2 | PA3 | AF0 |
| 1 | USART1 | PD5 | PD6 | AF0 |
| 2 | USART2 | PB10 | PB11 | AF1 |
| 2 | USART2 | PC10 | PC11 | AF0 |
| 2 | USART2 | PD8 | PD9 | AF0 |
| 3 | UART3 | PC10 | PC11 | AF1 |
| 4 | UART4 | PC12 | PD2 | AF1 |

USART2 的 PC10/PC11（AF0）和 UART3 的 PC10/PC11（AF1）占用同一组引脚，不能同时使用。

## DMAMUX 请求

GD32F503 的 DMA 请求经 DMAMUX 路由，不是 F303 那种固定通道。
`controller = 0` 对应 DMA0（通道 0..6，DMAMUX 0..6），`controller = 1`
对应 DMA1（通道 0..4，DMAMUX 7..11）。`request` 为 DMAMUX MUXID；传 `0`
时驱动按外设自动填写。

| `port` | 外设 | TX MUXID | RX MUXID |
|---:|---|---:|---:|
| 0 | USART0 | 21 (`DMA_REQUEST_USART0_TX`) | 20 (`DMA_REQUEST_USART0_RX`) |
| 1 | USART1 | 23 | 22 |
| 2 | USART2 | 25 | 24 |
| 3 | UART3 | 27 | 26 |
| 4 | UART4 | 无 | 无 |

控制台默认绑定与 F303 USART0 习惯相同的通道，便于对照：

| 方向 | `(controller, channel, request)` |
|---|---|
| TX | `(0, 3, 21)` |
| RX | `(0, 4, 20)` |

UART4 只有轮询收发。若 `request` 非 0 且与上表不符，绑定返回 `LZPORT_EINVAL`。

## 当前驱动边界

- 支持 8 数据位、无校验、1 或 2 停止位；其他帧格式返回 `LZPORT_EINVAL`。
- DMA 完成回调在中断上下文执行。
- RX DMA 支持 USART IDLE 提前结束；回调中的 `actual` 是实际接收字节数。

## 资料依据

- 《GD32F503xx Datasheet》：Port A–E alternate functions summary（表 2-11..2-15）。
- GD32F50x 标准外设库 `gd32f50x_dma.h`：DMAMUX `DMA_REQUEST_USARTx/UARTx`。
