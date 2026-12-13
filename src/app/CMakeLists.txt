add_executable(${TARGET_NAME}.elf
    main.c
    bringup-kv.c
)

target_link_libraries(${TARGET_NAME}.elf PRIVATE
    module_console
    module_system
    module_runtime
    module_led
    module_imu
    module_tmp75
    module_power
    ekv
    enor
    enor_port
    threadx
    threadx_port
    platform_board
    platform_irq
    platform_cmsis
    platform_stdperiph
    m
)

lz_configure_firmware(${TARGET_NAME}.elf)
