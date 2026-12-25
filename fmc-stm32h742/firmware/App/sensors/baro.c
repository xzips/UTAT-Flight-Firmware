/**
 * @file barometer.c
 * @brief Driver for the MS5611 barometric pressure sensor.
 *
 * PROM calibration coefficients are read once in Baro_Init and stored
 * in a static array.  The OSR is set via Baro_Configure and defaults
 * to MS5611_OSR_4096.
 *
 * @author Sebastian Southworth
 * @date 2026-01-25
 */

#include <baro.h>

/* --------------------------------------------------------------------------
 * MS5611 command bytes
 * -------------------------------------------------------------------------- */
#define CMD_RESET  0x1E
#define CMD_ADC    0x00
#define CMD_PROM   0xA0

/* --------------------------------------------------------------------------
 * Module-level state
 * -------------------------------------------------------------------------- */
static uint16_t  s_prom[8];
static ms5611_osr_t s_osr = MS5611_OSR_4096;

/* --------------------------------------------------------------------------
 * Private SPI helpers
 * -------------------------------------------------------------------------- */

/**
 * @brief Trigger a D1 (pressure, base=0x40) or D2 (temperature, base=0x50)
 *        conversion and read back the 24-bit ADC result.
 */
static uint32_t ms5611_get_raw(uint8_t base_cmd) {
    uint8_t start_cmd = base_cmd + (uint8_t)s_osr;
    uint8_t read_cmd[4] = {CMD_ADC, 0, 0, 0};
    uint8_t rx[4];

    BAROM_CS_LOW();
    HAL_SPI_Transmit(HSPI_SENSORS, &start_cmd, 1, HAL_MAX_DELAY);
    BAROM_CS_HIGH();

    /* Conversion wait derived from the configured OSR (max t_c per datasheet,
     * rounded up): 256=1, 512=2, 1024=3, 2048=5, 4096=10 ms. Previously hard-
     * coded to 10 ms regardless of OSR; deriving it lets the FMC run a lower OSR
     * so each Baro_Read blocks less, keeping the CAN bridge latency budget. */
    static const uint8_t osr_wait_ms[] = {
        [MS5611_OSR_256]  = 1, [MS5611_OSR_512]  = 2, [MS5611_OSR_1024] = 3,
        [MS5611_OSR_2048] = 5, [MS5611_OSR_4096] = 10,
    };
    HAL_Delay(osr_wait_ms[s_osr]);

    BAROM_CS_LOW();
    HAL_SPI_TransmitReceive(HSPI_SENSORS, read_cmd, rx, 4, HAL_MAX_DELAY);
    BAROM_CS_HIGH();

    return ((uint32_t)rx[1] << 16) | ((uint32_t)rx[2] << 8) | rx[3];
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

uint8_t Baro_Init(void) {
    uint8_t reset = CMD_RESET;
    BAROM_CS_LOW();
    HAL_SPI_Transmit(HSPI_SENSORS, &reset, 1, HAL_MAX_DELAY);
    BAROM_CS_HIGH();
    HAL_Delay(5);

    /* Read PROM calibration coefficients C0-C7 */
    for (uint8_t i = 0; i < 8; i++) {
        uint8_t tx[3] = {CMD_PROM + (i * 2), 0, 0};
        uint8_t rx[3];
        BAROM_CS_LOW();
        HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, 3, HAL_MAX_DELAY);
        BAROM_CS_HIGH();
        s_prom[i] = (uint16_t)((rx[1] << 8) | rx[2]);
    }

    return 0;
}

uint8_t Baro_Configure(ms5611_osr_t osr) {
    s_osr = osr;
    return 0;
}

uint8_t Baro_Read(baro_data_t *pData) {
    uint32_t D1 = ms5611_get_raw(0x40); /* Pressure    */
    uint32_t D2 = ms5611_get_raw(0x50); /* Temperature */

    /* First-order temperature */
    int32_t dT   = (int32_t)D2 - ((int32_t)s_prom[5] << 8);
    int32_t temp = 2000 + (int32_t)(((int64_t)dT * s_prom[6]) >> 23);

    /* Second-order compensation */
    int64_t T2 = 0, OFF2 = 0, SENS2 = 0;
    if (temp < 2000) {
        T2 = ((int64_t)dT * dT) >> 31;
        int64_t d = (int64_t)temp - 2000;
        OFF2  = (5 * (d * d)) >> 1;
        SENS2 = (5 * (d * d)) >> 2;
        if (temp < -1500) {
            int64_t v = (int64_t)temp + 1500;
            OFF2  += 7 * (v * v);
            SENS2 += (11 * (v * v)) >> 1;
        }
    }

    int64_t off  = ((int64_t)s_prom[2] << 16) + (((int64_t)s_prom[4] * dT) >> 7)  - OFF2;
    int64_t sens = ((int64_t)s_prom[1] << 15) + (((int64_t)s_prom[3] * dT) >> 8)  - SENS2;

    int32_t press = (int32_t)(((((int64_t)D1 * sens) >> 21) - off) >> 15);

    pData->temp     = (float)(temp - (int32_t)T2) / 100.0f;
    pData->pressure = (float)press / 100.0f;
    pData->altitude = 44330.0f * (1.0f - powf(pData->pressure / 1013.25f, 0.1902949f));

    return 0;
}

uint8_t Baro_Print(baro_data_t *pData) {
    printf("Baro   Temp: %6.2f C   Pressure: %7.2f mbar   Altitude: %7.2f m\n",
           pData->temp, pData->pressure, pData->altitude);
    return 0;
}
