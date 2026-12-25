/* On STM32G0B1, SYSCFG_CFGR1.PA11_RMP and PA12_RMP control whether the physical PA11/PA12 pads expose the PA11/PA12 lines (default, what we want) or are remapped to PA9/PA10 */
#ifndef EPB_BOARD_H
#define EPB_BOARD_H

#include "stm32g0xx_hal.h"

/* No dedicated status LED on the EPB */
#define DEBUG_LED_PORT          GPIOB
#define DEBUG_LED_PIN           GPIO_PIN_13

/* ID_0  PA15  netlist pin 36 ID_1  PD0   netlist pin 38 ID_2  PD1   netlist pin 39 Default board ID is therefore 0 with no resistors fitted */
#define ID0_PORT                GPIOA
#define ID0_PIN                 GPIO_PIN_15
#define ID0_CLK_ENABLE()        __HAL_RCC_GPIOA_CLK_ENABLE()
#define ID1_PORT                GPIOD
#define ID1_PIN                 GPIO_PIN_0
#define ID1_CLK_ENABLE()        __HAL_RCC_GPIOD_CLK_ENABLE()
#define ID2_PORT                GPIOD
#define ID2_PIN                 GPIO_PIN_1
#define ID2_CLK_ENABLE()        __HAL_RCC_GPIOD_CLK_ENABLE()

/* FDCAN1 to the FMC */
#define CAN_FDCAN               FDCAN1
#define CAN_FDCAN_CLK_ENABLE()  __HAL_RCC_FDCAN_CLK_ENABLE()
#define CAN_RX_PORT             GPIOA
#define CAN_RX_PIN              GPIO_PIN_11
#define CAN_TX_PORT             GPIOA
#define CAN_TX_PIN              GPIO_PIN_12
#define CAN_AF                  GPIO_AF3_FDCAN1
#define CAN_GPIO_CLK_ENABLE()   __HAL_RCC_GPIOA_CLK_ENABLE()
#define CAN_BITRATE_BPS         500000u

/* (This is also why PA9 must NOT be used for an MCO clock output: it is the PWM_1 pin.) The PWM hardware runs at 1 us tick (TIM1 prescaler set so it ticks at 1 MHz) */
#define ACT_TIM                 TIM1
#define ACT_TIM_CLK_ENABLE()    __HAL_RCC_TIM1_CLK_ENABLE()

#define PWM1_PORT               GPIOA
#define PWM1_PIN                GPIO_PIN_9
#define PWM1_TIM_CHANNEL        TIM_CHANNEL_2
#define PWM2_PORT               GPIOA
#define PWM2_PIN                GPIO_PIN_10
#define PWM2_TIM_CHANNEL        TIM_CHANNEL_3
#define PWM_AF                  GPIO_AF2_TIM1
#define PWM_GPIO_CLK_ENABLE()   __HAL_RCC_GPIOA_CLK_ENABLE()

#define PWM_PERIOD_US_DEFAULT   20000u   /* 50 Hz servo frame */
#define PWM_PULSE_US_SAFE       1500u    /* center / safe */

#define EN1_PORT                GPIOB
#define EN1_PIN                 GPIO_PIN_13
#define EN2_PORT                GPIOB
#define EN2_PIN                 GPIO_PIN_15
#define EN_GPIO_CLK_ENABLE()    __HAL_RCC_GPIOB_CLK_ENABLE()

/* ADS131B04-Q1 on SPI1 */
#define ADS_SPI                 SPI1
#define ADS_SPI_CLK_ENABLE()    __HAL_RCC_SPI1_CLK_ENABLE()
#define ADS_SPI_AF              GPIO_AF0_SPI1

#define ADS_SCK_PORT            GPIOA
#define ADS_SCK_PIN             GPIO_PIN_1
#define ADS_SCK_CLK_EN()        __HAL_RCC_GPIOA_CLK_ENABLE()

#define ADS_DATA_PORT           GPIOB
#define ADS_MISO_PIN            GPIO_PIN_4
#define ADS_MOSI_PIN            GPIO_PIN_5
#define ADS_DATA_CLK_EN()       __HAL_RCC_GPIOB_CLK_ENABLE()

#define ADS_CS_PORT             GPIOB
#define ADS_CS_PIN              GPIO_PIN_6
#define ADS_DRDY_PORT           GPIOB
#define ADS_DRDY_PIN            GPIO_PIN_7
#define ADS_RST_PORT            GPIOB
#define ADS_RST_PIN             GPIO_PIN_8

/* The macros below are retained for reference but the USART2 peripheral is never initialised in flight builds */
#define DBG_UART                USART2
#define DBG_UART_CLK_ENABLE()   __HAL_RCC_USART2_CLK_ENABLE()
#define DBG_UART_PORT           GPIOA
#define DBG_UART_AF             GPIO_AF1_USART2
#define DBG_UART_TX_PIN         GPIO_PIN_2
#define DBG_UART_RX_PIN         GPIO_PIN_3
#define DBG_UART_BAUD           115200u
#define DBG_UART_GPIO_CLK_EN()  __HAL_RCC_GPIOA_CLK_ENABLE()

/* That peripheral is never initialised; these pins are now owned by the IMC driver (imc.c) and must not be configured as USART2 AF pins */
#define IMC_GPIO_CLK_ENABLE()   __HAL_RCC_GPIOA_CLK_ENABLE()
#define IMC_ARM_PORT            GPIOA
#define IMC_ARM_PIN             GPIO_PIN_2     /* arm / lim switch 1 (output) */
#define IMC_DISARM_PORT         GPIOA
#define IMC_DISARM_PIN          GPIO_PIN_3     /* disarm / lim switch 2 (output) */
#define IMC_STATUS_PORT         GPIOA
#define IMC_STATUS_PIN          GPIO_PIN_4     /* status input: 1 = armed (3.3 V) */
#define IMC_ACTIVE_HIGH         1              /* arm/disarm lines asserted high */
#define IMC_PULSE_MS_DEFAULT    250u           /* momentary pulse length when cmd asks for default */

/* Internal-ADC system monitors (added for current-sense bring-up) */
enum {
    EPB_ADC_IX_V_8V4 = 0,   /* PB0  IN8   8V4_VMON   (/11) */
    EPB_ADC_IX_V_24V0,      /* PB1  IN9   24V0_VMON  (/11) */
    EPB_ADC_IX_I_8V4,       /* PB2  IN10  ISENSE_8V4 (INA186A3 x100, 2 mOhm) */
    EPB_ADC_IX_I_24V0,      /* PB10 IN11  ISENSE_24V0 */
    EPB_ADC_IX_VREFINT,     /* internal VREFINT (recovers VDDA) */
    EPB_ADC_N_CH
};

#define EPB_ADC_FULLSCALE        4095u   /* 12-bit */
#define EPB_VMON_DIV_MUL         11u     /* 100k/10k so Vrail = Vadc * 11 */
#define EPB_ISNS_SHUNT_MILLIOHM  2u      /* WSLF2512 2 mOhm strip shunt (R31/R32) */
#define EPB_ISNS_INA_GAIN        100u    /* INA186A3 = 100 V/V (IC1/IC2) */

#endif /* EPB_BOARD_H */
