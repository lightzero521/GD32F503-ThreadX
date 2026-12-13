# ThreadX config and kernel
include(threadx_port/threadx.cmake)
add_subdirectory(threadx)
target_compile_definitions(threadx PUBLIC ${FW_TX_DEFINITIONS})

# Board-level ThreadX glue
add_library(threadx_port OBJECT threadx_port/tx_initialize_low_level.S)
target_link_libraries(threadx_port PRIVATE threadx)

# EasyNOR — SPI NOR Flash
add_subdirectory(enor)

# EasyKV — RAM and EasyNOR backends
add_subdirectory(ekv)
