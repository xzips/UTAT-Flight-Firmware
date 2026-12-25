/**
 * @file barometer.h
 * @brief Driver for the MS5611 barometric pressure sensor.
 *
 * Outputs compensated temperature (°C), pressure (mbar), and altitude (m).
 * Because barometer data is not a spatial vector, a dedicated baro_data_t
 * struct is used for _Read and _Print instead of vector_t.
 *
 * @author Sebastian Southworth
 * @date 2026-01-25
 */

#ifndef BAROMETER_H
#define BAROMETER_H

#include "sensors_defs.h"
#include <math.h>

/* --------------------------------------------------------------------------
 * Configuration types
 * -------------------------------------------------------------------------- */

/**
 * @brief Over-Sampling Ratio: controls conversion time and resolution.
 *        OSR_4096 gives the highest resolution (~10 ms conversion time).
 */
typedef enum {
    MS5611_OSR_256  = 0x00,
    MS5611_OSR_512  = 0x02,
    MS5611_OSR_1024 = 0x04,
    MS5611_OSR_2048 = 0x06,
    MS5611_OSR_4096 = 0x08
} ms5611_osr_t;

/* --------------------------------------------------------------------------
 * Data type
 * -------------------------------------------------------------------------- */

/**
 * @brief Compensated barometer output.
 *        Not a spatial vector, so a named struct is used instead of vector_t.
 */
typedef struct {
    float temp;      /**< Temperature (°C)   */
    float pressure;  /**< Pressure    (mbar) */
    float altitude;  /**< Altitude    (m)    */
} baro_data_t;

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

/**
 * @brief  Reset the MS5611 and read factory calibration coefficients from PROM.
 * @return 0 on success, 1 on failure.
 */
uint8_t Baro_Init(void);

/**
 * @brief  Set the over-sampling ratio used by Baro_Read.
 *         Defaults to MS5611_OSR_4096 if never called.
 * @param  osr  Desired OSR value.
 * @return 0 on success, 1 on failure.
 */
uint8_t Baro_Configure(ms5611_osr_t osr);

/**
 * @brief  Trigger a pressure + temperature conversion and return compensated data.
 * @param  pData  Output struct populated with temp, pressure, and altitude.
 * @return 0 on success, 1 on failure.
 */
uint8_t Baro_Read(baro_data_t *pData);

/**
 * @brief  Print the most recent barometer reading via printf.
 * @param  pData  Pointer to a populated baro_data_t (from Baro_Read).
 * @return 0 on success, 1 on failure.
 */
uint8_t Baro_Print(baro_data_t *pData);

#endif /* BAROMETER_H */
