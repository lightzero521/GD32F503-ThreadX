# Device
set(MCU_DEVICE GD32F503VET6)
set(MCU_FAMILY GD32F50x)

# Must match platform/.../system_gd32f50x.c (__SYSTEM_CLOCK_*_PLL_HXTAL).
# This value is for FW_CORE_HZ / SysTick, SystemInit owns the real clock tree.
set(MCU_CLOCK_HZ 252000000)

set(MCU_TICK_HZ 1000)
set(MCU_DEFINITIONS GD32F50X GD32F503 USE_STDPERIPH_DRIVER)

# Startup source is relative to platform/CMakeLists.txt.
set(MCU_STARTUP startup/startup_gd32f50x.S)
set(MCU_GNU_LD platform/linker/gd32f503vet6_flash.ld)
