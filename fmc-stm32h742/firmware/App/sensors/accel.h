/**
 * @file accel.h
 * @brief Driver for the ADXL375 high-g accelerometer.
 *
 * Output units: g (1 g ≈ 9.807 m/s²).
 * Calibration targets X=0, Y=0, Z=-1 g (sensor mounted with Z axis pointing down).
 */

#ifndef ACCEL_H
#define ACCEL_H

#include "sensors_defs.h"

/* --------------------------------------------------------------------------
 * Register map
 * -------------------------------------------------------------------------- */
#define ADXL375_REG_DEVID        0x00
#define ADXL375_REG_BW_RATE      0x2C
#define ADXL375_REG_POWER_CTL    0x2D
#define ADXL375_REG_DATA_FORMAT  0x31
#define ADXL375_REG_DATAX0       0x32
#define ADXL375_REG_FIFO_CTL     0x38

/* --------------------------------------------------------------------------
 * Constants
 * -------------------------------------------------------------------------- */
#define ADXL375_DEVICE_ID    0xE5
#define ADXL375_SPI_TIMEOUT  100U  /**< SPI timeout (ms) */

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/**
 * @brief  Initialise the ADXL375 and verify device identity.
 * @return 0 on success, 1 on failure.
 */
uint8_t Accel_Init(void);

/**
 * @brief  Collect 50 samples at rest and compute axis offsets.
 *         Must be called with the sensor stationary and Z pointing down.
 * @return 0 on success, 1 on failure.
 */
uint8_t Accel_Calibrate(void);

/**
 * @brief  Read calibrated acceleration.
 * @param  pData  Output vector in g.
 * @return 0 on success, 1 on failure.
 */
uint8_t Accel_Read(vector_t *pData);

/**
 * @brief  Print the most recent acceleration reading via printf.
 * @param  pData  Pointer to a populated vector_t (from Accel_Read).
 * @return 0 on success, 1 on failure.
 */
uint8_t Accel_Print(vector_t *pData);

#endif /* ACCEL_H */
