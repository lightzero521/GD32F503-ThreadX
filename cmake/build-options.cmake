# Build defaults
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release)

# Language standard
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

# Per-config flags
set(CMAKE_C_FLAGS_DEBUG "-Og -g -ggdb3" CACHE STRING "C compiler debug flags")
set(CMAKE_ASM_FLAGS_DEBUG "-g -ggdb3" CACHE STRING "ASM compiler debug flags")
set(CMAKE_C_FLAGS_RELEASE "-Os" CACHE STRING "C compiler release flags")
set(CMAKE_ASM_FLAGS_RELEASE "" CACHE STRING "ASM compiler release flags")

# Shared firmware flags
set(FW_COMPILE_FLAGS "-ffunction-sections -fdata-sections -fno-builtin")
set(FW_LINK_FLAGS "--specs=nano.specs -Wl,--gc-sections -lm")

set(FIRMWARE_OUTPUT_DIR "${CMAKE_BINARY_DIR}/output" CACHE PATH "Firmware output directory")

# Firmware executable helpers
function(lz_configure_firmware target)
    set(ld "${PROJECT_SOURCE_DIR}/${MCU_GNU_LD}")
    if(NOT EXISTS "${ld}")
        message(FATAL_ERROR "Linker script not found: ${ld}")
    endif()
    set(output "${FIRMWARE_OUTPUT_DIR}/${TARGET_NAME}")
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${FIRMWARE_OUTPUT_DIR}"
        LINK_DEPENDS "${ld}"
    )
    target_compile_options(${target} PRIVATE -Wall -Wextra)
    target_link_options(${target} PRIVATE
        -Wl,--wrap=_malloc_r
        -Wl,--wrap=_free_r
        -Wl,--wrap=_calloc_r
        -Wl,--wrap=_realloc_r
        "-T${ld}" -nostartfiles
        "-Wl,-Map=${output}.map"
    )
    add_custom_command(TARGET ${target} POST_BUILD
        BYPRODUCTS "${output}.bin" "${output}.hex" "${output}.map"
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${target}> "${output}.bin"
        COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${target}> "${output}.hex"
        COMMAND ${CMAKE_SIZE} --format=berkeley $<TARGET_FILE:${target}>
        COMMENT "Firmware outputs -> ${FIRMWARE_OUTPUT_DIR}"
        VERBATIM
    )
endfunction()

function(lz_enable_warnings target)
target_compile_options(${target} PRIVATE -Wall -Wextra)
endfunction()
