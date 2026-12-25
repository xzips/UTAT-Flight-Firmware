/* PMB (Power Management Board) pin map */
#ifndef PMB_BOARD_H
#define PMB_BOARD_H

#include "stm32g0xx_hal.h"

/* Converter enables (existing scaffold */
#define EN_GPIO_PORT            GPIOB
#define EN_GPIO_CLK_ENABLE()    __HAL_RCC_GPIOB_CLK_ENABLE()
#define EN_BUCK_PIN             GPIO_PIN_14
#define EN_BOOST_PIN            GPIO_PIN_15
#define EN_ACTIVE_LEVEL         GPIO_PIN_SET
#define EN_INACTIVE_LEVEL       GPIO_PIN_RESET

/* MCP2562FD STBY on PB13 must be driven LOW for the transceiver to leave standby */
#define CAN_FDCAN               FDCAN1
#define CAN_FDCAN_CLK_ENABLE()  __HAL_RCC_FDCAN_CLK_ENABLE()
#define CAN_RX_PORT             GPIOA
#define CAN_RX_PIN              GPIO_PIN_11
#define CAN_TX_PORT             GPIOA
#define CAN_TX_PIN              GPIO_PIN_12
#define CAN_AF                  GPIO_AF3_FDCAN1
#define CAN_GPIO_CLK_ENABLE()   __HAL_RCC_GPIOA_CLK_ENABLE()
#define CAN_BITRATE_BPS         500000u
#define CAN_STBY_PORT           GPIOB
#define CAN_STBY_PIN            GPIO_PIN_13
#define CAN_STBY_CLK_ENABLE()   __HAL_RCC_GPIOB_CLK_ENABLE()

/* Hardware power-good inputs (from the MIC842 comparators, also driving their own LEDs independently of firmware) */
#define PG_GPIO_PORT            GPIOC
#define PG_GPIO_CLK_ENABLE()    __HAL_RCC_GPIOC_CLK_ENABLE()
#define PG_24V0_PIN             GPIO_PIN_13
#define PG_8V4_PIN              GPIO_PIN_14
#define PG_3V3_PIN              GPIO_PIN_15

/* Battery-charger I2C (LTC4162-L) */
#define CHG_I2C                 I2C1
#define CHG_I2C_CLK_ENABLE()    __HAL_RCC_I2C1_CLK_ENABLE()
#define CHG_I2C_GPIO_PORT       GPIOA
#define CHG_I2C_GPIO_CLK_EN()   __HAL_RCC_GPIOA_CLK_ENABLE()
#define CHG_I2C_SCL_PIN         GPIO_PIN_9
#define CHG_I2C_SDA_PIN         GPIO_PIN_10
#define CHG_I2C_AF              GPIO_AF6_I2C1
#define LTC4162_I2C_ADDR7       0x68u            /* LTC4162 7-bit address */

/* Battery-protection shutdown (LTC4367) */
#define BATT_PROT_SHDN_PORT     GPIOD
#define BATT_PROT_SHDN_PIN      GPIO_PIN_1
#define BATT_PROT_SHDN_CLK_EN() __HAL_RCC_GPIOD_CLK_ENABLE()
#define BATT_PROT_CONNECT_LEVEL GPIO_PIN_RESET   /* low = battery connected */

/* LTC4162-L charger current-sense resistors (from PMB_SCH "Battery Charging") */
#define LTC4162_RSNSB_MILLIOHM  10u
#define LTC4162_RSNSI_MILLIOHM  16u

/* ADC1 channels, in conversion (ascending-channel) order */
enum {
    ADC_IX_V_BATT = 0,   /* PA0  IN0  V_BATT_MON   (/11) */
    ADC_IX_V_GSE,        /* PA1  IN1  V_GSE_MON    (/11) */
    ADC_IX_V_MAIN,       /* PA2  IN2  V_MAIN_MON   (/11) */
    ADC_IX_24V0,         /* PA3  IN3  24V0_MON     (/11) */
    ADC_IX_8V4,          /* PA4  IN4  8V4_MON      (/11) */
    ADC_IX_T_AMB,        /* PA5  IN5  TEMP_AMB         */
    ADC_IX_T_BUCK,       /* PA6  IN6  TEMP_BUCK_FETS   */
    ADC_IX_T_BOOST,      /* PA7  IN7  TEMP_BOOST_FETS  */
    ADC_IX_I_8V4,        /* PB0  IN8  8V4_SNS          */
    ADC_IX_I_24V0,       /* PB1  IN9  24V0_SNS         */
    ADC_IX_VREFINT,      /* internal VREFINT (VDDA measurement) */
    ADC_N_CH
};

#define ADC_FULLSCALE           4095u            /* 12-bit */
#define VMON_DIV_MUL            11u              /* Vrail = Vadc * 11 (100k/10k) */
#define ISNS_SHUNT_MILLIOHM     2u               /* 2 mOhm strip shunt */
#define ISNS_INA_GAIN           50u              /* INA186A2 = 50 V/V */
#define THERM_PULLDOWN_OHM      4700u            /* 4.7k to GND, NTC to 3V3 */

/* NCU18XH103 Steinhart-Hart */
#define THERM_SH_A              8.6883097316e-04f
#define THERM_SH_B              2.5472030822e-04f
#define THERM_SH_C              1.7806447065e-07f

#endif /* PMB_BOARD_H */
