/**
 * @file accel.c
 * @brief Driver for the ADXL375 high-g accelerometer.
 *
 * Output units: g.  Scale factor: 49 mg/LSB = 0.049 g/LSB.
 * Axes are negated to match the flight-computer body frame convention.
 */

#include "accel.h"

#define SCALE_FACTOR  0.049f   /**< 49 mg/LSB */

/* Internal calibration offsets, zeroed until Accel_Calibrate() is called. */
static vector_t s_offset = {0.0f, 0.0f, 0.0f};

/* --------------------------------------------------------------------------
 * Private SPI helpers
 * -------------------------------------------------------------------------- */

static void adxl375_write_reg(uint8_t reg, uint8_t value) {
    uint8_t tx[2] = {reg, value};
    ACCEL_CS_LOW();
    HAL_SPI_Transmit(HSPI_SENSORS, tx, 2, ADXL375_SPI_TIMEOUT);
    ACCEL_CS_HIGH();
}

/* Reads use a SINGLE full-duplex HAL_SPI_TransmitReceive over the whole CS-low
 * window (address byte + dummy bytes), reading the response from the trailing RX
 * bytes. The original split HAL_SPI_Transmit-then-HAL_SPI_Receive is unreliable
 * on the STM32H7 SPIv2 peripheral (a 1-bit slip, e.g. DEVID 0xE5 read back as
 * 0xCB); the continuous transaction fixes it. Verified on hardware 2026-06-06. */
static uint8_t adxl375_read_reg(uint8_t reg) {
    uint8_t tx[2] = { (uint8_t)(0x80 | reg), 0xFF };
    uint8_t rx[2] = { 0, 0 };
    ACCEL_CS_LOW();
    HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, 2, ADXL375_SPI_TIMEOUT);
    ACCEL_CS_HIGH();
    return rx[1];
}

static void adxl375_read_multi(uint8_t start_reg, uint8_t *buf, uint8_t len) {
    uint8_t tx[1 + 8] = { (uint8_t)(0x80 | 0x40 | start_reg) };  /* read|multi|addr */
    uint8_t rx[1 + 8] = { 0 };
    if (len > 8) len = 8;
    ACCEL_CS_LOW();
    HAL_SPI_TransmitReceive(HSPI_SENSORS, tx, rx, (uint16_t)(1 + len), ADXL375_SPI_TIMEOUT);
    ACCEL_CS_HIGH();
    for (uint8_t i = 0; i < len; i++) buf[i] = rx[1 + i];
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

uint8_t Accel_Init(void) {
    uint8_t devid = adxl375_read_reg(ADXL375_REG_DEVID);
    if (devid != ADXL375_DEVICE_ID) {
        printf("Accel Init Failed: unexpected DEVID 0x%02X\n", devid);
        return 1;
    }

    adxl375_write_reg(ADXL375_REG_POWER_CTL,    0x00); /* Standby            */
    adxl375_write_reg(ADXL375_REG_DATA_FORMAT,  0x0B); /* 4-wire SPI, ±200g  */
    adxl375_write_reg(ADXL375_REG_BW_RATE,      0x0D); /* 800 Hz ODR         */
    adxl375_write_reg(ADXL375_REG_FIFO_CTL,     0x00); /* FIFO bypass        */
    adxl375_write_reg(ADXL375_REG_POWER_CTL,    0x08); /* Measurement mode   */

    return 0;
}

uint8_t Accel_Calibrate(void) {
    const int SAMPLES = 50;
    float sum_x = 0.0f, sum_y = 0.0f, sum_z = 0.0f;
    uint8_t raw[6];

    for (int i = 0; i < SAMPLES; i++) {
        adxl375_read_multi(ADXL375_REG_DATAX0, raw, 6);

        sum_x += (-(int16_t)((raw[1] << 8) | raw[0])) * SCALE_FACTOR;
        sum_y += (-(int16_t)((raw[3] << 8) | raw[2])) * SCALE_FACTOR;
        sum_z += (-(int16_t)((raw[5] << 8) | raw[4])) * SCALE_FACTOR;

        HAL_Delay(10);
    }

    /* Target: X=0 g, Y=0 g, Z=-1 g (gravity pointing down along -Z) */
    s_offset.x =  0.0f - (sum_x / SAMPLES);
    s_offset.y =  0.0f - (sum_y / SAMPLES);
    s_offset.z = -1.0f - (sum_z / SAMPLES);

    return 0;
}

uint8_t Accel_Read(vector_t *pData) {
    uint8_t raw[6];
    adxl375_read_multi(ADXL375_REG_DATAX0, raw, 6);

    pData->x = (-(int16_t)((raw[1] << 8) | raw[0])) * SCALE_FACTOR + s_offset.x;
    pData->y = (-(int16_t)((raw[3] << 8) | raw[2])) * SCALE_FACTOR + s_offset.y;
    pData->z = (-(int16_t)((raw[5] << 8) | raw[4])) * SCALE_FACTOR + s_offset.z;

    return 0;
}

uint8_t Accel_Print(vector_t *pData) {
    printf("Accel (g)   X: %7.3f  Y: %7.3f  Z: %7.3f\n",
           pData->x, pData->y, pData->z);
    return 0;
}
