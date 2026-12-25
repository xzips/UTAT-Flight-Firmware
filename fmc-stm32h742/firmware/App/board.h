/* FMC pin map. STM32H742VGT6 in LQFP100 */
#ifndef FMC_BOARD_H
#define FMC_BOARD_H

#include "stm32h7xx_hal.h"

/* Status LED. PD13 = pin 59 in the netlist, drives R8 / D2. */
#define STATUS_LED_PORT          GPIOD
#define STATUS_LED_PIN           GPIO_PIN_13
#define STATUS_LED_CLK_ENABLE()  __HAL_RCC_GPIOD_CLK_ENABLE()

/* EGSE RS-422 link to the ground station, through U9 (SP3077EEN-L) */
#define EGSE_UART                UART7
#define EGSE_UART_IRQn           UART7_IRQn
#define EGSE_UART_IRQHandler     UART7_IRQHandler
#define EGSE_UART_CLK_ENABLE()   __HAL_RCC_UART7_CLK_ENABLE()
#define EGSE_UART_TX_PORT        GPIOE
#define EGSE_UART_TX_PIN         GPIO_PIN_8             /* UART7_TX AF7 */
#define EGSE_UART_RX_PORT        GPIOE
#define EGSE_UART_RX_PIN         GPIO_PIN_7             /* UART7_RX AF7 */
#define EGSE_UART_AF             GPIO_AF7_UART7
#define EGSE_UART_GPIO_CLK_EN()  __HAL_RCC_GPIOE_CLK_ENABLE()
/* The GS must run with --baud 460800 to match (see gs/start.bat) */
#define EGSE_UART_BAUD           460800u

/* USART2 is the default mapping for pins 86/87 (PD5/PD6) */
#define RAB_UART                 USART2
#define RAB_UART_IRQn            USART2_IRQn
#define RAB_UART_IRQHandler      USART2_IRQHandler
#define RAB_UART_CLK_ENABLE()    __HAL_RCC_USART2_CLK_ENABLE()
#define RAB_UART_TX_PORT         GPIOD
#define RAB_UART_TX_PIN          GPIO_PIN_5             /* USART2_TX AF7 */
#define RAB_UART_RX_PORT         GPIOD
#define RAB_UART_RX_PIN          GPIO_PIN_6             /* USART2_RX AF7 */
#define RAB_UART_AF              GPIO_AF7_USART2
#define RAB_UART_GPIO_CLK_EN()   __HAL_RCC_GPIOD_CLK_ENABLE()
#define RAB_UART_BAUD            115200u

/* FDCAN2 link to the EPBs / IMC through U1 (MCP2562FD) */
#define CAN_FDCAN                FDCAN2
#define CAN_FDCAN_CLK_ENABLE()   __HAL_RCC_FDCAN_CLK_ENABLE()
#define CAN_TX_PORT              GPIOB
#define CAN_TX_PIN               GPIO_PIN_13
#define CAN_RX_PORT              GPIOB
#define CAN_RX_PIN               GPIO_PIN_12
#define CAN_AF                   GPIO_AF9_FDCAN2
#define CAN_GPIO_CLK_EN()        __HAL_RCC_GPIOB_CLK_ENABLE()
#define CAN_BITRATE_BPS          500000u

#endif /* FMC_BOARD_H */
