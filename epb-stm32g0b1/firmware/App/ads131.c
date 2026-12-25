/* ADS131B04-Q1 driver.
 *
 * This driver mirrors the known-good reference driver (William Gomez,
 * "Discovery-Driver-Dev-ADS131B04Q1") that ran the same chip on an L4 dev
 * board with CLKIN grounded and the internal oscillator. The proven facts
 * carried over from that driver:
 *
 *   - The chip runs on its INTERNAL oscillator (CLOCK.CLK_SEL = 0, the reset
 *     default). CLKIN tied to GND on the EPB is correct for this mode; no
 *     external master clock is required.
 *   - SPI mode 1 (CPOL = 0, CPHA = 1), 8-bit, MSB first, software CS,
 *     ~500 kHz SCK.
 *   - Commands are framed by CS. The response to a command word appears in
 *     the FIRST word of the NEXT CS frame (read with a NULL command).
 *   - A WREG frame is { WREG-command word, data word } inside one CS pulse.
 *   - A data frame is read as a NULL command; the device streams back
 *     STATUS word, then one 24-bit word per channel, then a CRC word.
 *
 * Frame layout when all four ADCs are enabled (24-bit words):
 *
 *   byte    0..2   3..5   6..8   9..11   12..14  15..17
 *   word    STATUS CH0    CH1    CH2     CH3     CRC
 *
 * SWD-visible globals expose the init progression and the last raw frame so
 * the bring-up can be introspected from a debugger without reflashing. See
 * epb-stm32g0b1/scripts/dump-ads.ps1.
 */
#include "ads131.h"
#include "board.h"
#include <string.h>

void Error_Handler(void);

#define ADS_CMD_NULL      0x0000u
#define ADS_CMD_RESET     0x0011u
#define ADS_WORD_BYTES    3                 /* 24-bit device word */
#define ADS_FRAME_BYTES   18                /* STATUS + 4 channels + CRC */

#define ADS_FS_CODE       8388607
#define MA_CONNECTED_LOW   3.5f
#define MA_CONNECTED_HIGH  22.0f

#define REG_ID            0x00
#define REG_STATUS        0x01
#define REG_MODE          0x02
#define REG_CLOCK         0x03

/* CLOCK register value written at init */
#define CLOCK_VAL_INTERNAL 0x0F16u

static SPI_HandleTypeDef hspi;

/* SWD-readable debug hooks */
volatile uint8_t  ads131_last_raw[ADS_FRAME_BYTES] __attribute__((used));
volatile uint16_t ads131_id_reg                    __attribute__((used));
volatile uint32_t ads131_frame_count               __attribute__((used));
volatile uint8_t  ads131_init_step                 __attribute__((used));
volatile uint8_t  ads131_init_miso_idle            __attribute__((used));
volatile uint16_t ads131_clock_readback            __attribute__((used));
volatile uint16_t ads131_status_readback           __attribute__((used));
volatile uint16_t ads131_wreg_resp                 __attribute__((used));

/* DRDY liveness: if the chip is converting, DRDY (PB7) pulses low at the data rate */
volatile uint8_t  ads131_drdy_seen_low                __attribute__((used));
volatile uint8_t  ads131_drdy_now                     __attribute__((used));
volatile uint32_t ads131_drdy_low_count               __attribute__((used));
volatile uint8_t  ads131_miso_samples[3]              __attribute__((used));
volatile uint16_t ads131_reset_cmd_resp               __attribute__((used));

static inline void cs_low (void) { HAL_GPIO_WritePin(ADS_CS_PORT, ADS_CS_PIN, GPIO_PIN_RESET); }
static inline void cs_high(void) { HAL_GPIO_WritePin(ADS_CS_PORT, ADS_CS_PIN, GPIO_PIN_SET);   }

/* One CS-framed SPI transfer of n bytes */
static void ads_xfer(const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    cs_low();
    HAL_SPI_TransmitReceive(&hspi, (uint8_t *)tx, rx, n, 100);
    cs_high();
}

/* Send a single 16-bit command word (MSB-aligned in a 24-bit word) and return the response that the device latched from the PREVIOUS frame, captured here as rx[0..1] */
static uint16_t ads_command(uint16_t cmd)
{
    uint8_t tx[ADS_WORD_BYTES] = { (uint8_t)(cmd >> 8), (uint8_t)cmd, 0 };
    uint8_t rx[ADS_WORD_BYTES] = { 0 };
    ads_xfer(tx, rx, ADS_WORD_BYTES);
    return (uint16_t)((rx[0] << 8) | rx[1]);
}

static void ads_wreg(uint8_t reg_addr, uint16_t value)
{
    /* 011a aaaa annn nnnn : WREG opcode 011, 6-bit addr, count-1 = 0 */
    uint16_t cmd = (uint16_t)(0x6000u | ((uint16_t)(reg_addr & 0x3Fu) << 7));
    uint8_t tx[2 * ADS_WORD_BYTES] = {
        (uint8_t)(cmd >> 8), (uint8_t)cmd, 0,
        (uint8_t)(value >> 8), (uint8_t)value, 0
    };
    uint8_t rx[2 * ADS_WORD_BYTES] = { 0 };
    ads_xfer(tx, rx, sizeof(tx));
}

static uint16_t ads_rreg(uint8_t reg_addr)
{
    /* 101a aaaa annn nnnn : RREG opcode 101, 6-bit addr, count-1 = 0 */
    uint16_t cmd = (uint16_t)(0xA000u | ((uint16_t)(reg_addr & 0x3Fu) << 7));
    (void)ads_command(cmd);
    HAL_Delay(1);
    return ads_command(ADS_CMD_NULL);
}

void ads131_init(void)
{
    GPIO_InitTypeDef g = {0};

    ads131_init_step = 1;

    /* SCK is on GPIOA (PA1); MISO/MOSI and the control lines on GPIOB. */
    ADS_SCK_CLK_EN();
    ADS_DATA_CLK_EN();

    /* Pre-probe: configure MISO (PB4) as input with internal pull-up before the AF takes over, to confirm the trace is not shorted to ground */
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = ADS_MISO_PIN;
    HAL_GPIO_Init(ADS_DATA_PORT, &g);
    for (volatile int i = 0; i < 5000; ++i) { __NOP(); }
    ads131_init_miso_idle =
        (HAL_GPIO_ReadPin(ADS_DATA_PORT, ADS_MISO_PIN) == GPIO_PIN_SET) ? 1u : 0u;

    /* SCK on PA1, AF0, no pull. */
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = ADS_SPI_AF;
    g.Pin       = ADS_SCK_PIN;
    HAL_GPIO_Init(ADS_SCK_PORT, &g);

    /* MOSI on PB5, AF0, no pull. */
    g.Pull      = GPIO_NOPULL;
    g.Pin       = ADS_MOSI_PIN;
    HAL_GPIO_Init(ADS_DATA_PORT, &g);

    /* MISO on PB4, AF0, keep the pull-up so the diagnostic can still tell "chip silent, line floats high" from "chip driving low" */
    g.Pull      = GPIO_PULLUP;
    g.Pin       = ADS_MISO_PIN;
    HAL_GPIO_Init(ADS_DATA_PORT, &g);

    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Pin  = ADS_CS_PIN;
    HAL_GPIO_Init(ADS_CS_PORT, &g);
    cs_high();

    /* RST: plain GPIO output, driven high (board also has a 10k pull-up). */
    g.Pin = ADS_RST_PIN;
    HAL_GPIO_Init(ADS_RST_PORT, &g);
    HAL_GPIO_WritePin(ADS_RST_PORT, ADS_RST_PIN, GPIO_PIN_SET);

    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    g.Pin  = ADS_DRDY_PIN;
    HAL_GPIO_Init(ADS_DRDY_PORT, &g);

    ads131_init_step = 2;

    /* Hardware reset: drive RST low then high */
    HAL_GPIO_WritePin(ADS_RST_PORT, ADS_RST_PIN, GPIO_PIN_RESET);
    HAL_Delay(2);
    HAL_GPIO_WritePin(ADS_RST_PORT, ADS_RST_PIN, GPIO_PIN_SET);
    HAL_Delay(10);

    /* SPI peripheral: master, mode 1, 8-bit, MSB first, software NSS */
    ADS_SPI_CLK_ENABLE();
    hspi.Instance              = ADS_SPI;
    hspi.Init.Mode             = SPI_MODE_MASTER;
    hspi.Init.Direction        = SPI_DIRECTION_2LINES;
    hspi.Init.DataSize         = SPI_DATASIZE_8BIT;
    hspi.Init.CLKPolarity      = SPI_POLARITY_LOW;
    hspi.Init.CLKPhase         = SPI_PHASE_2EDGE;
    hspi.Init.NSS              = SPI_NSS_SOFT;
    hspi.Init.FirstBit         = SPI_FIRSTBIT_MSB;
    hspi.Init.TIMode           = SPI_TIMODE_DISABLE;
    hspi.Init.CRCCalculation   = SPI_CRCCALCULATION_DISABLE;
    hspi.Init.BaudRatePrescaler= SPI_BAUDRATEPRESCALER_32;
    if (HAL_SPI_Init(&hspi) != HAL_OK) Error_Handler();

    HAL_Delay(5);

    (void)ads_command(ADS_CMD_NULL);
    (void)ads_command(ADS_CMD_NULL);
    HAL_Delay(1);

    /* === Enable the internal oscillator FIRST === Per the datasheet (8.4.2): after any reset the device defaults to an EXTERNAL clock (CLK_SEL = 1) */
    ads_wreg(REG_CLOCK, CLOCK_VAL_INTERNAL);

    /* Give the internal oscillator time to start and the device its (256 + 44) x tMOD power-up settling before we expect valid responses */
    HAL_Delay(20);
    ads131_init_step = 3;

    /* WREG acknowledge from the following frame (expect 0x4180). */
    ads131_wreg_resp = ads_command(ADS_CMD_NULL);

    ads131_id_reg          = ads_rreg(REG_ID);       /* expect 0x44xx */
    ads131_clock_readback  = ads_rreg(REG_CLOCK);    /* expect 0x0F16 (OSR 4096, ~1 kSPS) */
    ads131_status_readback = ads_rreg(REG_STATUS);   /* expect 0x05xx  */
    ads131_init_step = 7;
}

static int32_t decode_24(const uint8_t *p)
{
    int32_t v = ((int32_t)p[0] << 16) | ((int32_t)p[1] << 8) | (int32_t)p[2];
    if (v & 0x00800000) v |= (int32_t)0xFF000000;
    return v;
}

bool ads131_data_ready(void)
{
    /* DRDY (PB7) is active low: low so a new conversion is waiting. */
    return ((GPIOB->IDR >> 7) & 1u) == 0u;
}

bool ads131_try_read(ads131_sample_t *out)
{
    /* We don't gate the read on it (frames flow continuously, like the reference) but we count how often it is low so SWD can confirm the converter clock is alive */
    uint8_t drdy = (uint8_t)((GPIOB->IDR >> 7) & 1u);
    ads131_drdy_now = drdy;
    if (drdy == 0) {
        ads131_drdy_seen_low = 1;
        ads131_drdy_low_count++;
    }

    uint8_t tx[ADS_FRAME_BYTES] = { 0 };
    uint8_t r[ADS_FRAME_BYTES];

    ads131_miso_samples[0] = (uint8_t)((GPIOB->IDR >> 4) & 1u);
    cs_low();
    ads131_miso_samples[1] = (uint8_t)((GPIOB->IDR >> 4) & 1u);
    HAL_SPI_TransmitReceive(&hspi, tx, r, ADS_FRAME_BYTES, 100);
    cs_high();
    ads131_miso_samples[2] = (uint8_t)((GPIOB->IDR >> 4) & 1u);

    for (int i = 0; i < ADS_FRAME_BYTES; ++i) ads131_last_raw[i] = r[i];
    ads131_frame_count++;

    static const float mA_per_code = 1.43051e-6f;

    uint8_t conn_mask = 0, sat_mask = 0, err_mask = 0;
    for (int i = 0; i < 4; ++i) {
        int32_t raw = decode_24(&r[3 + 3 * i]);
        float mA = (float)raw * mA_per_code;
        out->raw[i] = raw;
        out->mA[i]  = mA;

        if (raw == ADS_FS_CODE || raw == -ADS_FS_CODE - 1) {
            sat_mask |= (uint8_t)(1u << i);
        }
        float aMA = mA < 0.0f ? -mA : mA;
        if (aMA > MA_CONNECTED_HIGH)      { err_mask  |= (uint8_t)(1u << i); }
        else if (aMA >= MA_CONNECTED_LOW) { conn_mask |= (uint8_t)(1u << i); }
    }
    out->connected_mask  = conn_mask;
    out->saturated_mask  = sat_mask;
    out->error_mask      = err_mask;
    return true;
}
