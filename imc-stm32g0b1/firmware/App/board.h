/* IMC (Ignition Management Controller), STM32G0B1, MVP scaffold */
#ifndef IMC_BOARD_H
#define IMC_BOARD_H
#include "stm32g0xx_hal.h"

#define DEBUG_LED_PORT          GPIOB
#define DEBUG_LED_PIN           GPIO_PIN_6

/* CAN to FMC: PLACEHOLDER pins (PB0/PB1) */
#define CAN_FDCAN               FDCAN1
#define CAN_FDCAN_CLK_ENABLE()  __HAL_RCC_FDCAN_CLK_ENABLE()
#define CAN_TX_PORT             GPIOB
#define CAN_TX_PIN              GPIO_PIN_1
#define CAN_RX_PORT             GPIOB
#define CAN_RX_PIN              GPIO_PIN_0
#define CAN_AF                  GPIO_AF3_FDCAN1
#define CAN_GPIO_CLK_ENABLE()   __HAL_RCC_GPIOB_CLK_ENABLE()
#define CAN_BITRATE_BPS         500000u

#define IGN_OUT_PORT            GPIOA
#define IGN_OUT_PIN             GPIO_PIN_4
#define IGN_OUT_CLK_ENABLE()    __HAL_RCC_GPIOA_CLK_ENABLE()

#endif
