/**
 * @file sensors_defs.h
 * @brief Shared definitions for all sensor drivers.
 *
 * Defines the common vector type, physical constants, unit conversion factors,
 * SPI/UART handle aliases, and per-sensor CS macros used across all drivers.
 * All drivers include only this file for HAL and peripheral access; no driver
 * should reference a peripheral handle or GPIO directly.
 *
 * @authors Amelia Ellis
 * @date 2025-04-10
 */

#ifndef SENSORS_DEFS_H
#define SENSORS_DEFS_H

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "spi.h"
#include "main.h"
#include "stm32h7xx_hal.h"

/* --------------------------------------------------------------------------
 * Physical / unit-conversion constants
 * -------------------------------------------------------------------------- */
#define SENSORS_MAGFIELD_EARTH_MAX   (60.0F)       /**< Max magnetic field on Earth's surface (uT) */
#define SENSORS_MAGFIELD_EARTH_MIN   (30.0F)       /**< Min magnetic field on Earth's surface (uT) */
#define SENSORS_PRESSURE_SEALEVELHPA (1013.25F)    /**< Average sea-level pressure (hPa) */
#define SENSORS_DPS_TO_RADS          (0.017453293F) /**< deg/s  to rad/s */
#define SENSORS_RADS_TO_DPS          (57.29577793F) /**< rad/s  to deg/s */
#define SENSORS_GAUSS_TO_MICROTESLA  (100)          /**< Gauss  to µT */
#define SENSORS_MICROTESLA_TO_GAUSS  (0.01F)        /**< µT     to Gauss */
#define SENSORS_MG_TO_MS2            (0.00980665F)  /**< mg     to m/s² */
#define SENSORS_MS2_TO_MG            (101.971621F)  /**< m/s²   to mg */
#define SENSORS_GRAVITY_STANDARD     (9.80665F)     /**< Standard gravity (m/s²) */

/* --------------------------------------------------------------------------
 * Shared SPI / UART handle aliases
 *
 * CubeMX generates concrete handles (hspi1, huart2, and so on).  Every driver
 * accesses them through these aliases so a peripheral reassignment is a
 * one-line change here rather than a grep across all source files.
 * -------------------------------------------------------------------------- */
extern SPI_HandleTypeDef  SENSORS_SPI;
extern UART_HandleTypeDef SENSORS_UART;

#define HSPI_SENSORS         (&SENSORS_SPI)
#define HUART_SENSORS        (&SENSORS_UART)
#define SENSORS_SPI_TIMEOUT  2000U  /**< SPI timeout  (ms) */
#define SENSORS_UART_TIMEOUT 1000U  /**< UART timeout (ms) */

/* --------------------------------------------------------------------------
 * Per-sensor chip-select macros
 *
 * Port and pin symbols (e.g. ACCEL_CS_GPIO_Port, ACCEL_CS_Pin) are generated
 * by CubeMX and live in main.h.  Each driver uses only its own pair.
 * -------------------------------------------------------------------------- */

/* Each CS-assert selects the device's SPI clock mode first: the sensors on this
 * shared bus disagree: ADXL375 = mode 3, LSM6DSOX/MMC5983MA/MS5611 = mode 0
 * (verified on hardware 2026-06-06). CS-deassert just releases the line.
 * SENSORS_SPI_MODE0/3() are declared in spi.h (included above). */

/* Accelerometer: ADXL375 (SPI mode 3) */
#define ACCEL_CS_LOW()   do { SENSORS_SPI_MODE3(); HAL_GPIO_WritePin(ACCEL_CS_GPIO_Port, ACCEL_CS_Pin, GPIO_PIN_RESET); } while (0)
#define ACCEL_CS_HIGH()  HAL_GPIO_WritePin(ACCEL_CS_GPIO_Port,  ACCEL_CS_Pin,  GPIO_PIN_SET)

/* Barometer: MS5611 (SPI mode 0) */
#define BAROM_CS_LOW()   do { SENSORS_SPI_MODE0(); HAL_GPIO_WritePin(BAROM_CS_GPIO_Port, BAROM_CS_Pin, GPIO_PIN_RESET); } while (0)
#define BAROM_CS_HIGH()  HAL_GPIO_WritePin(BAROM_CS_GPIO_Port,  BAROM_CS_Pin,  GPIO_PIN_SET)

/* Magnetometer: MMC5983MA (SPI mode 0) */
#define MAG_CS_LOW()     do { SENSORS_SPI_MODE0(); HAL_GPIO_WritePin(MAG_CS_GPIO_Port, MAG_CS_Pin, GPIO_PIN_RESET); } while (0)
#define MAG_CS_HIGH()    HAL_GPIO_WritePin(MAG_CS_GPIO_Port,    MAG_CS_Pin,    GPIO_PIN_SET)

/* IMU: LSM6DSOX (SPI mode 0) */
#define IMU_CS_LOW()     do { SENSORS_SPI_MODE0(); HAL_GPIO_WritePin(IMU_CS_GPIO_Port, IMU_CS_Pin, GPIO_PIN_RESET); } while (0)
#define IMU_CS_HIGH()    HAL_GPIO_WritePin(IMU_CS_GPIO_Port,    IMU_CS_Pin,    GPIO_PIN_SET)

/* --------------------------------------------------------------------------
 * Common data type
 * -------------------------------------------------------------------------- */

/**
 * @brief Generic 3-axis float vector used by all sensor drivers.
 *        Axis semantics (G, dps, mGauss, etc.) are defined per driver.
 */
typedef struct {
    float x, y, z;
} vector_t;

#endif /* SENSORS_DEFS_H */
