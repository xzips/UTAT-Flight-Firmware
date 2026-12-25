/* RAB (Recovery Arming Board), STM32G0B1, MVP scaffold */
#ifndef RAB_BOARD_H
#define RAB_BOARD_H
#include "stm32g0xx_hal.h"

#define DEBUG_LED_PORT          GPIOB
#define DEBUG_LED_PIN           GPIO_PIN_6

/* RS-422 link to FMC */
#define LINK_UART               USART2
#define LINK_UART_CLK_ENABLE()  __HAL_RCC_USART2_CLK_ENABLE()
#define LINK_UART_PORT          GPIOA
#define LINK_UART_AF            GPIO_AF1_USART2
#define LINK_UART_TX_PIN        GPIO_PIN_2
#define LINK_UART_RX_PIN        GPIO_PIN_3
#define LINK_UART_GPIO_CLK_EN() __HAL_RCC_GPIOA_CLK_ENABLE()
#define LINK_UART_BAUD          115200u

#define DEPLOY_OUT_PORT         GPIOA
#define DEPLOY_OUT_PIN          GPIO_PIN_4
#define DEPLOY_OUT_CLK_ENABLE() __HAL_RCC_GPIOA_CLK_ENABLE()

#endif
