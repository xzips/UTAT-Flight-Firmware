/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32h7xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define STATUS_LED_Pin GPIO_PIN_13
#define STATUS_LED_GPIO_Port GPIOD

/* USER CODE BEGIN Private defines */

/* FMC onboard-sensor pin map
 * Pin assignments taken from the colleague's CubeMX project and cross-checked
 * against the FMC netlist. The incoming sensor/buzzer
 * drivers (CubeMX style) reference these *_Pin / *_GPIO_Port symbols and the
 * peripheral-handle aliases below directly through main.h.
 */

/* Shared sensor SPI bus: SPI4 on PE12/13/14 (AF5). All four SPI sensors hang
 * off this bus; each driver toggles only its own chip select. */
#define SENSORS_SCLK_Pin        GPIO_PIN_12
#define SENSORS_SCLK_GPIO_Port  GPIOE
#define SENSORS_MISO_Pin        GPIO_PIN_13
#define SENSORS_MISO_GPIO_Port  GPIOE
#define SENSORS_MOSI_Pin        GPIO_PIN_14
#define SENSORS_MOSI_GPIO_Port  GPIOE

/* Per-sensor chip selects (active low, idle high). */
#define ACCEL_CS_Pin            GPIO_PIN_11   /* ADXL375    PE11 */
#define ACCEL_CS_GPIO_Port      GPIOE
#define BAROM_CS_Pin            GPIO_PIN_2    /* MS5611     PB2  */
#define BAROM_CS_GPIO_Port      GPIOB
#define MAG_CS_Pin              GPIO_PIN_15   /* MMC5983MA  PE15 */
#define MAG_CS_GPIO_Port        GPIOE
#define IMU_CS_Pin              GPIO_PIN_7    /* LSM6DSOX   PA7  */
#define IMU_CS_GPIO_Port        GPIOA

/* GNSS (u-blox NEO-M9N): USART3 PB10(TX)/PB11(RX) AF7, reset on PD11. */
#define GNSS_TX_H7_RX_Pin       GPIO_PIN_11   /* USART3_RX (module TX to H7) */
#define GNSS_TX_H7_RX_GPIO_Port GPIOB
#define GNSS_RX_H7_TX_Pin       GPIO_PIN_10   /* USART3_TX (H7 to module RX) */
#define GNSS_RX_H7_TX_GPIO_Port GPIOB
#define RST_GNSS_N_Pin          GPIO_PIN_11   /* active-low GPS reset */
#define RST_GNSS_N_GPIO_Port    GPIOD

/* Buzzer: TIM4_CH4 on PB9 (AF2). */
#define BUZZER_PWM_Pin          GPIO_PIN_9
#define BUZZER_PWM_GPIO_Port    GPIOB

/* Peripheral-handle aliases used by the incoming drivers. The concrete handles
 * are defined in sensors_periph.c (hspi4, htim4) and gnss_uart.c (huart3). */
extern SPI_HandleTypeDef  hspi4;
extern UART_HandleTypeDef huart3;
extern TIM_HandleTypeDef  htim4;
#define SENSORS_SPI   hspi4
#define SENSORS_UART  huart3
#define GNSS_UART     huart3

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
