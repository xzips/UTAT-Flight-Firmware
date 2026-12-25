/**
 * @file mag.h
 * @brief Driver for the MMC5983MA 3-axis magnetometer.
 *
 * Output units: milligauss (mG).
 * Default resolution: 18-bit (0.0625 mG/LSB).
 *
 * Calibration workflow:
 *   1. Call Mag_Calibrate_MotionCal() in a loop while rotating the sensor
 *      through all orientations; this streams data to MotionCal over printf.
 *   2. Enter the hard/soft iron values MotionCal produces into the arrays at
 *      the top of MMC5983MA.c.
 *   3. Call Mag_Calibrate_Apply() after each Mag_Read() to correct the output.
 *
 * @authors Eric Chiang, Amelia Ellis
 * @date 2025-10-18
 */

#ifndef MMC5983MA_H
#define MMC5983MA_H

#include "sensors_defs.h"

/* --------------------------------------------------------------------------
 * Register addresses
 * -------------------------------------------------------------------------- */
#define MMC5983MA_WHO_AM_I   0x2F
#define MMC5983MA_XOUT_H     0x00
#define MMC5983MA_XOUT_L     0x01
#define MMC5983MA_YOUT_H     0x02
#define MMC5983MA_YOUT_L     0x03
#define MMC5983MA_ZOUT_H     0x04
#define MMC5983MA_ZOUT_L     0x05
#define MMC5983MA_XYZOUT     0x06  /**< Extra 2 bits of each axis in 18-bit mode */
#define MMC5983MA_TOUT       0x07
#define MMC5983MA_STATUS     0x08
#define MMC5983MA_CTRL0      0x09
#define MMC5983MA_CTRL1      0x0A
#define MMC5983MA_CTRL2      0x0B
#define MMC5983MA_CTRL3      0x0C

#define MMC5983MA_WHO_AM_I_VALUE  0x30

/* --------------------------------------------------------------------------
 * Configuration enumerations
 * -------------------------------------------------------------------------- */

typedef enum {
    MMC5983MA_BANDWIDTH_100HZ = 0b00,
    MMC5983MA_BANDWIDTH_200HZ = 0b01,
    MMC5983MA_BANDWIDTH_400HZ = 0b10,
    MMC5983MA_BANDWIDTH_800HZ = 0b11,
} mmc5983ma_bandwidth_t;

// When chip is in continuous measurement mode, this sets the output data rate (ODR).
typedef enum {
    MMC5983MA_RATE_OFF    = 0b000,
    MMC5983MA_RATE_1HZ    = 0b001,
    MMC5983MA_RATE_10HZ   = 0b010,
    MMC5983MA_RATE_20HZ   = 0b011,
    MMC5983MA_RATE_50HZ   = 0b100,
    MMC5983MA_RATE_100HZ  = 0b101,
    MMC5983MA_RATE_200HZ  = 0b110, // BW = 200Hz only
    MMC5983MA_RATE_1000HZ = 0b111, // BW = 800Hz only
} mmc5983ma_rate_t;

typedef enum {
    MMC5983MA_SET_1    = 0b000,
    MMC5983MA_SET_25   = 0b001,
    MMC5983MA_SET_75   = 0b010,
    MMC5983MA_SET_100  = 0b011,
    MMC5983MA_SET_250  = 0b100,
    MMC5983MA_SET_500  = 0b101,
    MMC5983MA_SET_1000 = 0b110,
    MMC5983MA_SET_2000 = 0b111,
} mmc5983ma_set_count_t;

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/**
 * @brief  Verify device identity and configure defaults:
 *         Auto-SET enabled, 100 Hz continuous mode.
 * @return 0 on success, 1 on failure.
 */
uint8_t Mag_Init(void);

/**
 * @brief  Read 18-bit magnetic field data and convert to milligauss.
 * @param  pData  Output vector (x, y, z) in mG.
 * @return 0 on success, 1 on failure.
 */
uint8_t Mag_Read(vector_t *pData);

/**
 * @brief  Print the most recent magnetometer reading via printf.
 * @param  pData  Pointer to a populated vector_t (from Mag_Read).
 * @return 0 on success, 1 on failure.
 */
uint8_t Mag_Print(vector_t *pData);

/**
 * @brief  Apply stored hard/soft iron calibration in-place.
 *         Call after Mag_Read() on every sample once coefficients are set.
 * @param  pData  Vector to correct in-place.
 * @return 0 on success, 1 on failure.
 */
uint8_t Mag_Calibrate(vector_t *pData);

/**
 * @brief  Stream raw magnetometer data in MotionCal format via printf.
 *         Format: "Raw:0,0,0,0,0,0,{x},{y},{z}\r\n"
 *         Call in a loop while rotating the sensor through all orientations.
 * @param  pData  Raw (uncalibrated) vector in mG.
 * @return 0 on success, 1 on failure.
 */
uint8_t Mag_Calibrate_MotionCal(vector_t *pData);

/**
 * @brief  Read the die temperature.
 * @return Temperature in °C.
 */
float Mag_Get_Temp(void);

/**
 * @brief  Software reset; clears all registers, 10 ms power-up wait.
 */
void Mag_SW_Reset(void);

#endif /* MMC5983MA_H */
