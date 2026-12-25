cmake_minimum_required(VERSION 3.22)
project(firmware C ASM)

if(NOT DEFINED ENV{STM32CUBE_G0_DIR})
    message(FATAL_ERROR "Build inside the toolchain Docker image (STM32CUBE_G0_DIR unset).")
endif()
set(CUBE $ENV{STM32CUBE_G0_DIR})

add_compile_definitions(STM32G0B1xx USE_HAL_DRIVER)
add_compile_options(-Wall -Wextra -Wno-unused-parameter
    -ffunction-sections -fdata-sections -fno-common -fno-exceptions
    $<$<COMPILE_LANGUAGE:ASM>:-x$<SEMICOLON>assembler-with-cpp>)

file(GLOB APP_SRC     CONFIGURE_DEPENDS Core/Src/*.c App/*.c)
file(GLOB STARTUP_SRC CONFIGURE_DEPENDS startup/*.s)

set(HAL_SRC
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_cortex.c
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
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_uart.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_uart_ex.c
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Src/stm32g0xx_hal_fdcan.c
)
set(SHARED_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol/rt_proto.c)

add_executable(${PROJECT_NAME}.elf ${APP_SRC} ${HAL_SRC} ${SHARED_SRC} ${STARTUP_SRC})

target_include_directories(${PROJECT_NAME}.elf PRIVATE
    Core/Inc App
    ${CMAKE_CURRENT_SOURCE_DIR}/../../shared/protocol
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Inc
    ${CUBE}/Drivers/STM32G0xx_HAL_Driver/Inc/Legacy
    ${CUBE}/Drivers/CMSIS/Device/ST/STM32G0xx/Include
    ${CUBE}/Drivers/CMSIS/Include
)

set(LINKER_SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/linker/STM32G0B1_FLASH.ld)
target_link_options(${PROJECT_NAME}.elf PRIVATE
    -T${LINKER_SCRIPT} -Wl,--gc-sections -Wl,--print-memory-usage
    -Wl,-Map=${CMAKE_BINARY_DIR}/${PROJECT_NAME}.map
    --specs=nano.specs --specs=nosys.specs)
target_link_libraries(${PROJECT_NAME}.elf PRIVATE c m nosys)
set_target_properties(${PROJECT_NAME}.elf PROPERTIES LINK_DEPENDS ${LINKER_SCRIPT})

add_custom_command(TARGET ${PROJECT_NAME}.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}.elf> ${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE}    $<TARGET_FILE:${PROJECT_NAME}.elf>)
