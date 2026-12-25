/**
 * @file imu.c
 * @brief Driver for the LSM6DSOX 6-axis IMU.
 *
 * @authors Amelia Ellis
 * @date 2025-04-11
 */

#include "imu.h"

/* --------------------------------------------------------------------------
 * Private SPI helpers
 * -------------------------------------------------------------------------- */

/* Single full-duplex transaction (address + dummies, read trailing RX bytes).
 * The split Transmit-then-Receive is unreliable on the STM32H7 SPIv2 (1-bit
 * slip); the continuous transfer fixes it. Verified on hardware 2026-06-06. */
static HAL_StatusTypeDef lsm6dsox_read_reg(uint8_t reg, uint8_t *data, uint16_t len) {
    uint8_t tx[1 + 12] = { (uint8_t)(reg | 0x80) };  /* MSB set for read */
    uint8_t rx[1 + 12] = { 0 };
    if (len > 12) len = 12;
    IMU_CS_LOW();
    HAL_StatusTypeDef status =
        HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, (uint16_t)(1 + len), SENSORS_SPI_TIMEOUT);
    IMU_CS_HIGH();
    if (status != HAL_OK) {
        printf("IMU SPI error on reg 0x%02X: %d\n", reg, status);
        return status;
    }
    for (uint16_t i = 0; i < len; i++) data[i] = rx[1 + i];
    return status;
}

static HAL_StatusTypeDef lsm6dsox_write_reg(uint8_t reg, uint8_t data) {
    uint8_t tx[2] = {reg & 0x7F, data}; /* Clear MSB for write */
    IMU_CS_LOW();
    HAL_StatusTypeDef status = HAL_SPI_Transmit(HSPI_SENSORS, tx, 2, SENSORS_SPI_TIMEOUT);
    if (status != HAL_OK) {
        printf("IMU SPI write error on reg 0x%02X: %d\n", reg, status);
    }
    IMU_CS_HIGH();
    return status;
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

uint8_t IMU_Init(void) {
    uint8_t who_am_i = 0;
    if (lsm6dsox_read_reg(LSM6DSOX_WHO_AM_I_ADDR, &who_am_i, 1) != HAL_OK ||
        who_am_i != LSM6DSOX_WHO_AM_I_ID) {
        printf("IMU Init Failed: unexpected WHO_AM_I 0x%02X\n", who_am_i);
        return 1;
    }

    /* Soft reset: device reloads trimming from NVM */
    lsm6dsox_write_reg(LSM6DSOX_CTRL3_C_ADDR, 0x01);
    HAL_Delay(100);

    /* CTRL3_C = 0x44: BDU=1 (bit6) + IF_INC=1 (bit2). Verified vs LSM6DSOX
     * datasheet (2026-06-06). IF_INC must stay set for the multi-byte output
     * bursts to auto-increment (the only burst mechanism on this part); it
     * defaults to 1 but we set it explicitly so a later CTRL3_C write can't drop
     * it. BDU prevents the high/low bytes of one sample tearing across the
     * 104 Hz update while we read the 6-byte block. */
    lsm6dsox_write_reg(LSM6DSOX_CTRL3_C_ADDR, 0x44);

    /* Accelerometer: ODR = 104 Hz, FS = ±2 g */
    lsm6dsox_write_reg(LSM6DSOX_CTRL1_XL_ADDR, 0x40);

    /* Gyroscope: ODR = 104 Hz, FS = ±250 dps */
    lsm6dsox_write_reg(LSM6DSOX_CTRL2_G_ADDR, 0x40);

    return 0;
}

uint8_t IMU_Read(vector_t *pAccelData, vector_t *pGyroData) {
    uint8_t buf[12];

    /* Read 6 bytes of gyro data starting at OUTX_L_G */
    if (lsm6dsox_read_reg(LSM6DSOX_OUTX_L_G_ADDR, buf, 6) != HAL_OK) return 1;

    /* Read 6 bytes of accel data starting at OUTX_L_XL */
    if (lsm6dsox_read_reg(LSM6DSOX_OUTX_L_XL_ADDR, buf + 6, 6) != HAL_OK) return 1;

    /* Gyroscope: raw counts (dps scaling applied at higher layer if needed) */
    pGyroData->x = (float)(int16_t)(buf[1]  << 8 | buf[0]);
    pGyroData->y = (float)(int16_t)(buf[3]  << 8 | buf[2]);
    pGyroData->z = (float)(int16_t)(buf[5]  << 8 | buf[4]);

    /* Accelerometer: raw counts (g scaling applied at higher layer if needed) */
    pAccelData->x = (float)(int16_t)(buf[7]  << 8 | buf[6]);
    pAccelData->y = (float)(int16_t)(buf[9]  << 8 | buf[8]);
    pAccelData->z = (float)(int16_t)(buf[11] << 8 | buf[10]);

    return 0;
}

uint8_t IMU_Print(vector_t *pAccelData, vector_t *pGyroData) {
    printf("IMU  Accel (g)   X: %7.3f  Y: %7.3f  Z: %7.3f\n",
           pAccelData->x, pAccelData->y, pAccelData->z);
    printf("IMU  Gyro  (dps) X: %7.2f  Y: %7.2f  Z: %7.2f\n",
           pGyroData->x, pGyroData->y, pGyroData->z);
    return 0;
}
