/**
 * @file imu.h
 * @brief Driver for the LSM6DSOX 6-axis IMU (accelerometer + gyroscope).
 *
 * Accel output units: g (±2 g default range).
 * Gyro  output units: dps (±250 dps default range).
 *
 * @authors Amelia Ellis
 * @date 2025-04-11
 */

#ifndef IMU_H
#define IMU_H

#include "sensors_defs.h"

/* --------------------------------------------------------------------------
 * Device identity
 * -------------------------------------------------------------------------- */
#define LSM6DSOX_WHO_AM_I_ID   0x6C

/* --------------------------------------------------------------------------
 * Register map
 * -------------------------------------------------------------------------- */
#define LSM6DSOX_WHO_AM_I_ADDR    0x0F
#define LSM6DSOX_FUNC_CFG_ACCESS  0x01
#define LSM6DSOX_PIN_CTRL_ADDR    0x02
#define LSM6DSOX_INT1_CTRL_ADDR   0x0D
#define LSM6DSOX_CTRL1_XL_ADDR    0x10  /**< Accelerometer config */
#define LSM6DSOX_CTRL2_G_ADDR     0x11  /**< Gyroscope config     */
#define LSM6DSOX_CTRL3_C_ADDR     0x12  /**< Main config (reset)  */
#define LSM6DSOX_CTRL8_XL_ADDR    0x17  /**< Accel HP/LP filter   */
#define LSM6DSOX_CTRL10_C_ADDR    0x19
#define LSM6DSOX_STATUS_REG_ADDR  0x1E
#define LSM6DSOX_OUT_TEMP_L_ADDR  0x20
#define LSM6DSOX_OUTX_L_G_ADDR    0x22  /**< First gyro  output register */
#define LSM6DSOX_OUTX_L_XL_ADDR   0x28  /**< First accel output register */
#define LSM6DSOX_STEPCOUNTER_ADDR  0x4B
#define LSM6DSOX_TAP_CFG_ADDR      0x58
#define LSM6DSOX_WAKEUP_THS_ADDR   0x5B
#define LSM6DSOX_WAKEUP_DUR_ADDR   0x5C

/* --------------------------------------------------------------------------
 * Configuration enumerations
 * -------------------------------------------------------------------------- */

/** Output data rate */
typedef enum {
    LSM6DS_RATE_SHUTDOWN  = 0,
    LSM6DS_RATE_12_5_HZ,
    LSM6DS_RATE_26_HZ,
    LSM6DS_RATE_52_HZ,
    LSM6DS_RATE_104_HZ,
    LSM6DS_RATE_208_HZ,
    LSM6DS_RATE_416_HZ,
    LSM6DS_RATE_833_HZ,
    LSM6DS_RATE_1_66K_HZ,
    LSM6DS_RATE_3_33K_HZ,
    LSM6DS_RATE_6_66K_HZ,
} lsm6ds_data_rate_t;

/** Accelerometer full-scale range */
typedef enum {
    LSM6DS_ACCEL_RANGE_2_G  = 0,
    LSM6DS_ACCEL_RANGE_16_G,
    LSM6DS_ACCEL_RANGE_4_G,
    LSM6DS_ACCEL_RANGE_8_G,
} lsm6ds_accel_range_t;

/** Gyroscope full-scale range */
typedef enum {
    LSM6DS_GYRO_RANGE_125_DPS       = 0b0010,
    LSM6DS_GYRO_RANGE_250_DPS       = 0b0000,
    LSM6DS_GYRO_RANGE_500_DPS       = 0b0100,
    LSM6DS_GYRO_RANGE_1000_DPS      = 0b1000,
    LSM6DS_GYRO_RANGE_2000_DPS      = 0b1100,
    ISM330DHCX_GYRO_RANGE_4000_DPS  = 0b0001,
} lsm6ds_gyro_range_t;

/** High-pass filter bandwidth */
typedef enum {
    LSM6DS_HPF_ODR_DIV_50  = 0,
    LSM6DS_HPF_ODR_DIV_100 = 1,
    LSM6DS_HPF_ODR_DIV_9   = 2,
    LSM6DS_HPF_ODR_DIV_400 = 3,
} lsm6ds_hp_filter_t;

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/**
 * @brief  Verify device identity, soft-reset, and configure default ODR/range.
 *         Default: accel 104 Hz ±2 g, gyro 104 Hz ±250 dps.
 * @return 0 on success, 1 on failure.
 */
uint8_t IMU_Init(void);

/**
 * @brief  Read accelerometer and gyroscope data in a single burst.
 * @param  pAccelData  Output vector in g.
 * @param  pGyroData   Output vector in dps.
 * @return 0 on success, 1 on failure.
 */
uint8_t IMU_Read(vector_t *pAccelData, vector_t *pGyroData);

/**
 * @brief  Print the most recent IMU reading via printf.
 * @param  pAccelData  Pointer to a populated accel vector (from IMU_Read).
 * @param  pGyroData   Pointer to a populated gyro  vector (from IMU_Read).
 * @return 0 on success, 1 on failure.
 */
uint8_t IMU_Print(vector_t *pAccelData, vector_t *pGyroData);

#endif /* IMU_H */
