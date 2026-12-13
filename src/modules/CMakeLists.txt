add_library(module_console STATIC console/console.c)
target_include_directories(module_console PUBLIC console/include)
target_link_libraries(module_console PRIVATE threadx platform_board)
lz_enable_warnings(module_console)

add_library(module_system STATIC
    system/system.c
)
target_include_directories(module_system PUBLIC system/include)
target_link_libraries(module_system PRIVATE threadx platform_device_iface platform_port)
lz_enable_warnings(module_system)

# Link syscall and allocator overrides directly, ahead of libc's weak defaults.
add_library(module_runtime OBJECT
    runtime/syscalls.c
    runtime/heap.c
)
target_include_directories(module_runtime PUBLIC runtime/include)
target_link_libraries(module_runtime PRIVATE threadx module_system)
lz_enable_warnings(module_runtime)

add_library(module_led STATIC led/led.c)
target_include_directories(module_led PUBLIC led/include)
target_link_libraries(module_led PRIVATE threadx platform_board)
lz_enable_warnings(module_led)

add_library(module_imu STATIC
    imu/imu.c
    imu/st/lsm6ds3tr-c_reg.c
)
target_include_directories(module_imu PUBLIC imu/include)
target_link_libraries(module_imu PRIVATE threadx platform_board module_console m)
lz_enable_warnings(module_imu)

add_library(module_power STATIC
    power/power.c
    power/bq25756/bq25756.c
)
target_include_directories(module_power PUBLIC power/include)
target_link_libraries(module_power PRIVATE threadx platform_board module_console)
lz_enable_warnings(module_power)

add_library(module_tmp75 STATIC tmp75/tmp75.c)
target_include_directories(module_tmp75 PUBLIC tmp75/include)
target_link_libraries(module_tmp75 PRIVATE threadx platform_board module_console)
lz_enable_warnings(module_tmp75)
