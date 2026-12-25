# Gigafloss FAS FMC firmware (STM32H742VGT6)
cmake_minimum_required(VERSION 3.22)
project(firmware C ASM)

# HAL source location
# Provided by the toolchain Docker image at /opt/stm32cube/H7.
# Can be overridden by setting STM32CUBE_H7_DIR in the environment.
if(NOT DEFINED ENV{STM32CUBE_H7_DIR})
    message(FATAL_ERROR
        "STM32CUBE_H7_DIR is not set. Run the build inside the "
        "utat-rt-firmware-toolchain Docker image, or set the env var "
        "to your local STM32CubeH7 checkout root.")
endif()
set(CUBE $ENV{STM32CUBE_H7_DIR})
message(STATUS "Using STM32CubeH7 from: ${CUBE}")

# Definitions
add_compile_definitions(
    STM32H742xx
    USE_HAL_DRIVER
)

# Bring-up modes.  Use ONE of:
#   cmake ... -DCAN_LOOPBACK_INTERNAL=1   (peripheral test, pin disconnected)
#   cmake ... -DCAN_LOOPBACK_EXTERNAL=1   (pin driven, FDCAN self-ACKs, no BO)
option(CAN_LOOPBACK_INTERNAL "FDCAN internal loopback (pin disconnected)" OFF)
option(CAN_LOOPBACK_EXTERNAL "FDCAN external loopback (pin driven, self-ACK)" OFF)
option(CAN_HAMMER "Transmit at max rate (1 ms heartbeat) for scoping" OFF)
option(PA12_TOGGLE_TEST "Drive PA12 as plain GPIO ~500 Hz square wave (bypasses FDCAN)" OFF)
if(PA12_TOGGLE_TEST)
    message(STATUS "PA12_TOGGLE_TEST: PA12 plain-GPIO square wave")
    add_compile_definitions(PA12_TOGGLE_TEST=1)
endif()
if(CAN_LOOPBACK_INTERNAL)
    message(STATUS "FDCAN1 = INTERNAL LOOPBACK MODE")
    add_compile_definitions(CAN_LOOPBACK_INTERNAL=1)
endif()
if(CAN_LOOPBACK_EXTERNAL)
    message(STATUS "FDCAN1 = EXTERNAL LOOPBACK MODE")
    add_compile_definitions(CAN_LOOPBACK_EXTERNAL=1)
endif()
if(CAN_HAMMER)
    message(STATUS "CAN HAMMER mode: continuous transmit")
    add_compile_definitions(CAN_HAMMER=1)
endif()

# Compile options
add_compile_options(
    -Wall
    -Wextra
    -Wno-unused-parameter
    -ffunction-sections
    -fdata-sections
    -fno-common
    -fno-exceptions
    $<$<COMPILE_LANGUAGE:ASM>:-x$<SEMICOLON>assembler-with-cpp>
)

# Sources
# Application code (lives in this repo).
file(GLOB APP_SRC CONFIGURE_DEPENDS
    Core/Src/*.c
    App/*.c
    App/sensors/*.c
    App/buzzer/*.c
    App/sd/*.c
    App/fatfs/*.c)

# Startup assembly (CubeMX-generated, kept under firmware/startup/).
file(GLOB STARTUP_SRC CONFIGURE_DEPENDS
    startup/*.s)

# HAL sources we actually use. Listing them explicitly (not glob) keeps the
# image size tight and makes it obvious which peripherals are in play.
set(HAL_SRC
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_cortex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_adc.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_adc_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_dma.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_dma_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_exti.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_flash.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_flash_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_gpio.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_pwr.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_pwr_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_rcc.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_rcc_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_spi.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_tim.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_tim_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_uart.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_uart_ex.c
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Src/stm32h7xx_hal_fdcan.c
)

# Shared protocol code.
set(SHARED_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol/rt_proto.c)

# Executable
add_executable(${PROJECT_NAME}.elf
    ${APP_SRC}
    ${HAL_SRC}
    ${SHARED_SRC}
    ${STARTUP_SRC}
)

target_include_directories(${PROJECT_NAME}.elf PRIVATE
    Core/Inc
    App
    App/sensors
    App/buzzer
    App/sd
    App/fatfs
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Inc
    ${CUBE}/Drivers/STM32H7xx_HAL_Driver/Inc/Legacy
    ${CUBE}/Drivers/CMSIS/Device/ST/STM32H7xx/Include
    ${CUBE}/Drivers/CMSIS/Include
)

# Linker configuration
set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker/STM32H742_FLASH.ld)

target_link_options(${PROJECT_NAME}.elf PRIVATE
    -T${LINKER_SCRIPT}
    -Wl,--gc-sections
    -Wl,--print-memory-usage
    -Wl,-Map=${CMAKE_BINARY_DIR}/${PROJECT_NAME}.map
    --specs=nano.specs
    --specs=nosys.specs
)

target_link_libraries(${PROJECT_NAME}.elf PRIVATE c m nosys)

set_target_properties(${PROJECT_NAME}.elf PROPERTIES
    LINK_DEPENDS ${LINKER_SCRIPT}
)

# Post-build: .hex, .bin, size report
add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE}    $<TARGET_FILE:${PROJECT_NAME}.elf>
    COMMENT "Generating .hex / .bin and printing size")
