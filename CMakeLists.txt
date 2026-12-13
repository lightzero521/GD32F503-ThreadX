cmake_minimum_required(VERSION 3.20)

# Toolchain
set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/toolchain-cortex-m33.cmake"
    CACHE FILEPATH "Firmware toolchain")

# Build options
include(cmake/build-options.cmake)

# Board
include(config/board.cmake)

# Project
project(bringup_GD32F503 C ASM)

set(TARGET_NAME ${PROJECT_NAME})

# Subdirectories
add_subdirectory(middleware)
add_subdirectory(platform)
add_subdirectory(src/modules)
add_subdirectory(src/app)
