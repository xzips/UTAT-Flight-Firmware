# Gigafloss FAS: EPB firmware (STM32G0B1CBT6)
cmake_minimum_required(VERSION 3.22)
project(firmware C ASM)

if(NOT DEFINED ENV{STM32CUBE_G0_DIR})
    message(FATAL_ERROR "STM32CUBE_G0_DIR is not set. Build inside the toolchain Docker image.")
endif()
set(CUBE $ENV{STM32CUBE_G0_DIR})
message(STATUS "Using STM32CubeG0 from: ${CUBE}")

add_compile_definitions(
    STM32G0B1xx
    USE_HAL_DRIVER
)

# Optional temporary board-ID override. Pass -DEPB_FORCE_BOARD_ID=<0..7> at
# configure time to hard-code the board ID (used when strap resistors are not
# fitted and two EPBs would otherwise both default to 0). The default "-1"
# means "use the strap pins" so production builds are unaffected. The value is
# always passed explicitly by build.ps1, so the cache never goes stale.
set(EPB_FORCE_BOARD_ID "-1" CACHE STRING "Force EPB board id (0-7), or -1 to use strap pins")
if(NOT EPB_FORCE_BOARD_ID STREQUAL "-1")
    message(STATUS "EPB board_id hard-coded to ${EPB_FORCE_BOARD_ID} (strap pins overridden)")
    add_compile_definitions(EPB_BOARD_ID_FORCE=${EPB_FORCE_BOARD_ID})
endif()

add_compile_options(
    -Wall -Wextra -Wno-unused-parameter
    -ffunction-sections -fdata-sections -fno-common -fno-exceptions
    $<$<COMPILE_LANGUAGE:ASM>:-x$<SEMICOLON>assembler-with-cpp>
)

# Application sources
file(GLOB APP_SRC CONFIGURE_DEPENDS Core/Src/*.c App/*.c)

# Startup
file(GLOB STARTUP_SRC CONFIGURE_DEPENDS startup/*.s)

# HAL: same explicit list approach as the FMC
set(HAL_SRC
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_cortex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_adc.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_adc_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_dma.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_dma_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_exti.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_flash.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_flash_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_gpio.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_pwr.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_pwr_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_rcc.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_rcc_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_tim.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_tim_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_spi.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_spi_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_uart.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_uart_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_fdcan.c
)

set(SHARED_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol/rt_proto.c)

add_executable(${PROJECT_NAME}.elf
    ${APP_SRC}
    ${HAL_SRC}
    ${SHARED_SRC}
    ${STARTUP_SRC}
)

target_include_directories(${PROJECT_NAME}.elf PRIVATE
    Core/Inc
    App
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Inc
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Inc/Legacy
    ${CUBE}/Drivers/CMSIS/Device/ST/STM32G0xx/Include
    ${CUBE}/Drivers/CMSIS/Include
)

set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker/STM32G0B1_FLASH.ld)

target_link_options(${PROJECT_NAME}.elf PRIVATE
    -T${LINKER_SCRIPT}
    -Wl,--gc-sections
    -Wl,--print-memory-usage
    -Wl,-Map=${CMAKE_BINARY_DIR}/${PROJECT_NAME}.map
    --specs=nano.specs
    --specs=nosys.specs
)
target_link_libraries(${PROJECT_NAME}.elf PRIVATE c m nosys)

set_target_properties(${PROJECT_NAME}.elf PROPERTIES LINK_DEPENDS ${LINKER_SCRIPT})

add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE}    $<TARGET_FILE:${PROJECT_NAME}.elf>
    COMMENT "Generating .hex / .bin and printing size")
