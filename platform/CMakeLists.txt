# Device interface (includes and MCU defines)
add_library(platform_device_iface INTERFACE)
target_compile_definitions(platform_device_iface INTERFACE ${MCU_DEFINITIONS})
target_include_directories(platform_device_iface INTERFACE
    drivers/CMSIS
    drivers/CMSIS/GD/GD32F50x/Include
    drivers/GD32F50x_standard_peripheral/Include
)

# CMSIS system and startup
add_library(platform_cmsis OBJECT
    drivers/CMSIS/GD/GD32F50x/Source/system_gd32f50x.c
    ${MCU_STARTUP}
)
target_link_libraries(platform_cmsis PRIVATE platform_device_iface)

# IRQ handlers
add_library(platform_irq OBJECT irq/gd32f50x_it.c)
target_link_libraries(platform_irq PRIVATE platform_device_iface)

# Standard peripheral library
add_library(platform_stdperiph STATIC
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_adc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_bkp.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_can.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_cau.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_cmp.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_crc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_ctc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_dac.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_dbg.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_dma.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_exmc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_exti.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_fmc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_fwdgt.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_gpio.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_hau.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_i2c.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_misc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_pmu.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_rcu.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_rtc.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_spi.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_syscfg.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_timer.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_trigsel.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_trng.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_usart.c
    drivers/GD32F50x_standard_peripheral/Source/gd32f50x_wwdgt.c
)
target_link_libraries(platform_stdperiph PRIVATE platform_device_iface)

# STATIC archive: keep *_IRQHandler in the same .c as the lzport API so
# pulling the driver also overrides startup's weak Default_Handler.
# Do not put ISRs alone in a .c that nothing else references.

# Board port drivers
add_library(platform_port STATIC
    port/gd32f503/adc.c
    port/gd32f503/gpio.c
    port/gd32f503/i2c.c
    port/gd32f503/lzport_headers.c
    port/gd32f503/pwm.c
    port/gd32f503/rng.c
    port/gd32f503/rtc.c
    port/gd32f503/serial.c
    port/gd32f503/spi.c
    port/gd32f503/timer.c
    port/gd32f503/watchdog.c
)
target_include_directories(platform_port PUBLIC port/include)
target_link_libraries(platform_port PRIVATE platform_device_iface platform_stdperiph)
lz_enable_warnings(platform_port)

# Board pin/config + early init + bare console (no RTOS)
add_library(platform_board STATIC
    board/board_init.c
    board/board_console.c
)
target_include_directories(platform_board PUBLIC board/include)
target_link_libraries(platform_board PUBLIC platform_port PRIVATE platform_stdperiph platform_device_iface)
lz_enable_warnings(platform_board)
