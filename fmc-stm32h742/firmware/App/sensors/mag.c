/**
 * @file mag.c
 * @brief Implementation of magnetometer driver
 *
 * This file contains the implementation of the magnetometer driver
 * using the MMC5983MA sensor. It includes functions for initializing,
 * configuring, and reading data from the magnetometer.
 *
 * @authors Eric Chiang, Amelia Ellis
 * @date 2025-10-18
 * @version 0.2
 */

#include "mag.h"

/* --------------------------------------------------------------------------
 * Calibration coefficients
 *
 * Set these to the values produced by MotionCal after running
 * Mag_Calibrate_MotionCal().  Hard iron = additive bias offsets (mG).
 * Soft iron = 3×3 correction matrix (dimensionless).
 * -------------------------------------------------------------------------- */
static float s_hard_iron[3] = {0.0f, 0.0f, 0.0f};
static float s_soft_iron[3][3] = {
    {1.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 1.0f},
};

/* --------------------------------------------------------------------------
 * Private SPI helpers MMC5983MA
 * -------------------------------------------------------------------------- */

static void mmc5983ma_write_reg(uint8_t addr, uint8_t value) {
    uint8_t buf[2] = {addr, value};
    MAG_CS_LOW();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(HSPI_SENSORS, buf, 2, SENSORS_SPI_TIMEOUT);
    MAG_CS_HIGH();
    if (status != HAL_OK) {
        printf("Mag SPI write error on reg 0x%02X: %d\n", addr, status);
    }
}

/* Single full-duplex transaction (address + dummies). The split Transmit-then-
 * Receive is unreliable on the STM32H7 SPIv2 (1-bit slip); the continuous
 * transfer fixes it. Verified on hardware 2026-06-06. */
static uint8_t mmc5983ma_read_reg(uint8_t addr) {
    uint8_t tx[2] = { (uint8_t)(addr | 0x80), 0xFF };
    uint8_t rx[2] = { 0, 0 };
    MAG_CS_LOW();
    HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, 2, SENSORS_SPI_TIMEOUT);
    MAG_CS_HIGH();
    if (status != HAL_OK) {
        printf("Mag SPI error on reg 0x%02X: %d\n", addr, status);
    }
    return rx[1];
}

static void mmc5983ma_read_regs(uint8_t addr, uint8_t *buf, uint8_t len) {
    uint8_t tx[1 + 8] = { (uint8_t)(addr | 0x80) };  /* MSB=1 read; addr auto-increments */
    uint8_t rx[1 + 8] = { 0 };
    if (len > 8) len = 8;
    MAG_CS_LOW();
    HAL_StatusTypeDef status =
        HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, (uint16_t)(1 + len), SENSORS_SPI_TIMEOUT);
    MAG_CS_HIGH();
    if (status != HAL_OK) {
        printf("Mag SPI error on reg 0x%02X: %d\n", addr, status);
    }
    for (uint8_t i = 0; i < len; i++) buf[i] = rx[1 + i];
}

/** Convert a 16-bit raw count to milligauss (offset-binary, centre = 32768). */
static float mmc5983ma_16bit_to_mgauss(uint16_t raw) {
    return ((float)raw - 32768.0f) / 32768.0f * 8000.0f; /* ±8 G range */
}

/** Convert an 18-bit raw count to milligauss (offset-binary, centre = 131072). */
static float mmc5983ma_18bit_to_mgauss(uint32_t raw) {
    return ((float)raw - 131072.0f) / 131072.0f * 8000.0f; /* ±8 G range */
}


static void mmc5983ma_read_magnetic_field16(vector_t* pData) {
    uint8_t buffer[6];
    mmc5983ma_read_regs(MMC5983MA_XOUT_H, buffer, 6);

	uint16_t x_raw = (uint16_t)(buffer[0] << 8 | buffer[1]);
	uint16_t y_raw = (uint16_t)(buffer[2] << 8 | buffer[3]);
	uint16_t z_raw = (uint16_t)(buffer[4] << 8 | buffer[5]);

	pData->x = mmc5983ma_16bit_to_mgauss(x_raw);
    pData->y = mmc5983ma_16bit_to_mgauss(y_raw);
    pData->z = mmc5983ma_16bit_to_mgauss(z_raw);
}

static void mmc5983ma_read_magnetic_field18(vector_t* pData) {
    uint8_t buffer[7];
    mmc5983ma_read_regs(MMC5983MA_XOUT_H, buffer, 7);

    // buffer[6] contains two additional bits of x, y, z mag readings
	uint32_t x_raw = (uint32_t)(buffer[0] << 10 | buffer[1] << 2 | buffer[6] >> 6);
	uint32_t y_raw = (uint32_t)(buffer[2] << 10 | buffer[3] << 2 | (buffer[6] & 0x30) >> 4);
	uint32_t z_raw = (uint32_t)(buffer[4] << 10 | buffer[5] << 2 | (buffer[6] & 0x0C) >> 2);

	pData->x = mmc5983ma_18bit_to_mgauss(x_raw);
    pData->y = mmc5983ma_18bit_to_mgauss(y_raw);
    pData->z = mmc5983ma_18bit_to_mgauss(z_raw);
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

uint8_t Mag_Init(void) {
    uint8_t whoami = mmc5983ma_read_reg(MMC5983MA_WHO_AM_I);
    if (whoami != MMC5983MA_WHO_AM_I_VALUE) {
        printf("Mag Init Failed: unexpected WHO_AM_I 0x%02X\n", whoami);
        return 1;
    }

    /* Enable Auto-SET (de-gauss every N measurements).
     * FIX (verified vs MEMSIC MMC5983MA datasheet, 2026-06-06): Auto_SR_en is
     * CTRL0 bit 5 (0x20), NOT bit 1 (0x02 = TM_T, a temperature trigger). The
     * original 1<<1 never enabled automatic set/reset, so the CTRL2 periodic-SET
     * below was inert and the temperature-dependent null-field offset was never
     * cancelled (heading/bias drift). */
    mmc5983ma_write_reg(MMC5983MA_CTRL0, 1 << 5);   /* Auto_SR_en */

    /* CTRL2: continuous mode @ 100 Hz, auto-SET every 1000 measurements */
    mmc5983ma_write_reg(MMC5983MA_CTRL2, 0b11101101);

    return 0;
}

uint8_t Mag_Read(vector_t *pData) {
    mmc5983ma_read_magnetic_field18(pData);
    return 0;
}

uint8_t Mag_Print(vector_t *pData) {
    printf("Mag  (mG)   X: %8.2f  Y: %8.2f  Z: %8.2f\n",
           pData->x, pData->y, pData->z);
    return 0;
}

uint8_t Mag_Calibrate(vector_t *pData) {
    /* Remove hard-iron bias */
    float tmp[3] = {
        pData->x - s_hard_iron[0],
        pData->y - s_hard_iron[1],
        pData->z - s_hard_iron[2],
    };

    /* Apply soft-iron matrix */
    pData->x = s_soft_iron[0][0]*tmp[0] + s_soft_iron[0][1]*tmp[1] + s_soft_iron[0][2]*tmp[2];
    pData->y = s_soft_iron[1][0]*tmp[0] + s_soft_iron[1][1]*tmp[1] + s_soft_iron[1][2]*tmp[2];
    pData->z = s_soft_iron[2][0]*tmp[0] + s_soft_iron[2][1]*tmp[1] + s_soft_iron[2][2]*tmp[2];

    return 0;
}

/*
 * More in depth explanation of this function:
 * We are using MotionCal (https://github.com/PaulStoffregen/MotionCal) to calibrate the magnetometer.
 * MotionCal reads in sensor data over UART in a very specific format, and then automatically performs
 * calibration and outputs calibration values for the magnetometer.
 * Required output format for MotionCal: "Raw:{accX},{accY},{accZ},{gyrX},{gyrY},{gyrZ},{magX},{magY},{magZ}\r\n"
 *
 * Either way, these calibrations need to happen after the magnetometer has been installed onto the rocket system for accurate
 * bias values.
 */
uint8_t Mag_Calibrate_MotionCal(vector_t *pData) {
    printf("Raw:0,0,0,0,0,0,%d,%d,%d\r\n",
           (int16_t)pData->x,
           (int16_t)pData->y,
           (int16_t)pData->z);
    return 0;
}

float Mag_Get_Temp(void) {
    uint8_t raw = mmc5983ma_read_reg(MMC5983MA_TOUT);
    return (float)raw * 0.8f - 75.0f;
}

void Mag_SW_Reset(void) {
    mmc5983ma_write_reg(MMC5983MA_CTRL1, 0x80); /* SW_RST is MSB of CTRL1 */
    HAL_Delay(10);                         /* 10 ms power-up time    */
}
