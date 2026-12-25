/* sd_spi.c: see sd_spi.h. FatFs disk_* glue over SPI3 for a microSD card. */
#include "sd_spi.h"
#include "stm32h7xx_hal.h"

void Error_Handler(void);

/* Pin / handle SCK  PC10   MISO PC11   MOSI PC12   (SPI3 AF6) CS   PD2    (GPIO output, active low) */
#define SD_CS_PORT   GPIOD
#define SD_CS_PIN    GPIO_PIN_2
#define SPI_TIMEOUT  100u            /* per-byte HAL_SPI timeout, ms */

static SPI_HandleTypeDef hspi3;

#define CMD0   (0x40+0)    /* GO_IDLE_STATE */
#define CMD1   (0x40+1)    /* SEND_OP_COND (MMC) */
#define CMD8   (0x40+8)    /* SEND_IF_COND */
#define CMD9   (0x40+9)    /* SEND_CSD */
#define CMD10  (0x40+10)   /* SEND_CID */
#define CMD12  (0x40+12)   /* STOP_TRANSMISSION */
#define CMD16  (0x40+16)   /* SET_BLOCKLEN */
#define CMD17  (0x40+17)   /* READ_SINGLE_BLOCK */
#define CMD18  (0x40+18)   /* READ_MULTIPLE_BLOCK */
#define CMD23  (0x40+23)   /* SET_BLOCK_COUNT (MMC) */
#define CMD24  (0x40+24)   /* WRITE_BLOCK */
#define CMD25  (0x40+25)   /* WRITE_MULTIPLE_BLOCK */
#define CMD41  (0x40+41)   /* SEND_OP_COND (ACMD) */
#define CMD55  (0x40+55)   /* APP_CMD */
#define CMD58  (0x40+58)   /* READ_OCR */

#define CT_MMC    0x01
#define CT_SD1    0x02
#define CT_SD2    0x04
#define CT_BLOCK  0x08

static volatile DSTATUS s_stat = STA_NOINIT;
static uint8_t s_card_type;

/* SPI clock-rate control SPI3 kernel = per_ck = HSI = 64 MHz */
static void spi_reinit(uint32_t prescaler)
{
    hspi3.Instance               = SPI3;
    hspi3.Init.Mode              = SPI_MODE_MASTER;
    hspi3.Init.Direction         = SPI_DIRECTION_2LINES;
    hspi3.Init.DataSize          = SPI_DATASIZE_8BIT;
    hspi3.Init.CLKPolarity       = SPI_POLARITY_LOW;     /* mode 0 */
    hspi3.Init.CLKPhase          = SPI_PHASE_1EDGE;
    hspi3.Init.NSS               = SPI_NSS_SOFT;
    hspi3.Init.BaudRatePrescaler = prescaler;
    hspi3.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    hspi3.Init.TIMode            = SPI_TIMODE_DISABLE;
    hspi3.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    hspi3.Init.CRCPolynomial     = 0x0;
    hspi3.Init.NSSPMode          = SPI_NSS_PULSE_DISABLE;
    hspi3.Init.NSSPolarity       = SPI_NSS_POLARITY_LOW;
    hspi3.Init.FifoThreshold     = SPI_FIFO_THRESHOLD_01DATA;
    hspi3.Init.TxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
    hspi3.Init.RxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
    hspi3.Init.MasterSSIdleness        = SPI_MASTER_SS_IDLENESS_00CYCLE;
    hspi3.Init.MasterInterDataIdleness = SPI_MASTER_INTERDATA_IDLENESS_00CYCLE;
    hspi3.Init.MasterReceiverAutoSusp  = SPI_MASTER_RX_AUTOSUSP_DISABLE;
    hspi3.Init.MasterKeepIOState       = SPI_MASTER_KEEP_IO_STATE_DISABLE;
    hspi3.Init.IOSwap                  = SPI_IO_SWAP_DISABLE;
    if (HAL_SPI_Init(&hspi3) != HAL_OK) Error_Handler();
}

static void spi_slow(void) { spi_reinit(SPI_BAUDRATEPRESCALER_256); }  /* ~250 kHz */
static void spi_fast(void) { spi_reinit(SPI_BAUDRATEPRESCALER_8);   }  /* ~8 MHz   */

static void cs_low(void)  { HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_RESET); }
static void cs_high(void) { HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_SET); }

static void spi_tx(uint8_t d)
{
    HAL_SPI_Transmit(&hspi3, &d, 1, SPI_TIMEOUT);
}
static void spi_tx_buf(const uint8_t *b, uint16_t n)
{
    HAL_SPI_Transmit(&hspi3, (uint8_t *)b, n, SPI_TIMEOUT);
}
static uint8_t spi_rx(void)
{
    uint8_t dummy = 0xFF, data = 0xFF;
    HAL_SPI_TransmitReceive(&hspi3, &dummy, &data, 1, SPI_TIMEOUT);
    return data;
}

/* Wait until the card releases the line (returns 0xFF). Bounded by deadline. */
static uint8_t sd_ready_wait(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    uint8_t res;
    do {
        res = spi_rx();
    } while (res != 0xFF && (HAL_GetTick() - t0) < timeout_ms);
    return res;
}

static void sd_power_on(void)
{
    cs_high();
    for (int i = 0; i < 10; i++) spi_tx(0xFF);   /* >=74 clocks with CS high */
}

/* Receive a 512-byte data block (after a start token). */
static int sd_rx_block(uint8_t *buff, uint32_t len)
{
    uint8_t token;
    uint32_t t0 = HAL_GetTick();
    do {
        token = spi_rx();
    } while (token == 0xFF && (HAL_GetTick() - t0) < 200u);
    if (token != 0xFE) return 0;
    do { *buff++ = spi_rx(); } while (--len);
    spi_rx(); spi_rx();           /* discard CRC */
    return 1;
}

/* Transmit a 512-byte data block with the given token (0xFE/0xFC), or the stop token (0xFD) */
static int sd_tx_block(const uint8_t *buff, uint8_t token)
{
    if (sd_ready_wait(500u) != 0xFF) return 0;
    spi_tx(token);
    if (token != 0xFD) {
        spi_tx_buf(buff, 512);
        spi_rx(); spi_rx();       /* discard CRC */
        uint8_t resp = spi_rx();  /* data response */
        if ((resp & 0x1F) != 0x05) return 0;
        uint32_t t0 = HAL_GetTick();
        while (spi_rx() == 0x00 && (HAL_GetTick() - t0) < 500u) { }
    }
    return 1;
}

static uint8_t sd_send_cmd(uint8_t cmd, uint32_t arg)
{
    uint8_t crc, res, n;
    if (sd_ready_wait(500u) != 0xFF) return 0xFF;

    spi_tx(cmd);
    spi_tx((uint8_t)(arg >> 24));
    spi_tx((uint8_t)(arg >> 16));
    spi_tx((uint8_t)(arg >> 8));
    spi_tx((uint8_t)arg);

    if      (cmd == CMD0) crc = 0x95;   /* valid CRC for CMD0(0)     */
    else if (cmd == CMD8) crc = 0x87;   /* valid CRC for CMD8(0x1AA) */
    else                  crc = 0x01;   /* dummy; CRC ignored in SPI */
    spi_tx(crc);

    if (cmd == CMD12) spi_rx();         /* skip a stuff byte */

    n = 10;
    do { res = spi_rx(); } while ((res & 0x80) && --n);
    return res;
}

DSTATUS disk_initialize(BYTE drv)
{
    uint8_t n, type, ocr[4];
    if (drv) return STA_NOINIT;

    spi_slow();
    sd_power_on();

    cs_low();
    type = 0;
    if (sd_send_cmd(CMD0, 0) == 1) {
        uint32_t t0 = HAL_GetTick();
        if (sd_send_cmd(CMD8, 0x1AA) == 1) {              /* SDv2 */
            for (n = 0; n < 4; n++) ocr[n] = spi_rx();
            if (ocr[2] == 0x01 && ocr[3] == 0xAA) {       /* 2.7-3.6 V */
                while ((HAL_GetTick() - t0) < 1000u) {
                    if (sd_send_cmd(CMD55, 0) <= 1 &&
                        sd_send_cmd(CMD41, 1UL << 30) == 0) break;   /* ACMD41 HCS */
                }
                if ((HAL_GetTick() - t0) < 1000u && sd_send_cmd(CMD58, 0) == 0) {
                    for (n = 0; n < 4; n++) ocr[n] = spi_rx();
                    type = (ocr[0] & 0x40) ? (CT_SD2 | CT_BLOCK) : CT_SD2;
                }
            }
        } else {                                          /* SDv1 / MMC */
            type = (sd_send_cmd(CMD55, 0) <= 1 && sd_send_cmd(CMD41, 0) <= 1)
                 ? CT_SD1 : CT_MMC;
            while ((HAL_GetTick() - t0) < 1000u) {
                if (type == CT_SD1) {
                    if (sd_send_cmd(CMD55, 0) <= 1 && sd_send_cmd(CMD41, 0) == 0) break;
                } else {
                    if (sd_send_cmd(CMD1, 0) == 0) break;
                }
            }
            if ((HAL_GetTick() - t0) >= 1000u || sd_send_cmd(CMD16, 512) != 0) type = 0;
        }
    }
    s_card_type = type;
    cs_high();
    spi_rx();

    if (type) {
        s_stat &= ~STA_NOINIT;
        spi_fast();                  /* switch to fast clock for data transfer */
    } else {
        s_stat = STA_NOINIT;         /* init failed: no/unsupported card */
    }
    return s_stat;
}

DSTATUS disk_status(BYTE drv)
{
    if (drv) return STA_NOINIT;
    return s_stat;
}

DRESULT disk_read(BYTE drv, BYTE *buff, LBA_t sector, UINT count)
{
    if (drv || !count) return RES_PARERR;
    if (s_stat & STA_NOINIT) return RES_NOTRDY;
    if (!(s_card_type & CT_BLOCK)) sector *= 512;     /* byte addressing */

    cs_low();
    if (count == 1) {
        if (sd_send_cmd(CMD17, (uint32_t)sector) == 0 && sd_rx_block(buff, 512)) count = 0;
    } else {
        if (sd_send_cmd(CMD18, (uint32_t)sector) == 0) {
            do {
                if (!sd_rx_block(buff, 512)) break;
                buff += 512;
            } while (--count);
            sd_send_cmd(CMD12, 0);
        }
    }
    cs_high();
    spi_rx();
    return count ? RES_ERROR : RES_OK;
}

DRESULT disk_write(BYTE drv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (drv || !count) return RES_PARERR;
    if (s_stat & STA_NOINIT) return RES_NOTRDY;
    if (s_stat & STA_PROTECT) return RES_WRPRT;
    if (!(s_card_type & CT_BLOCK)) sector *= 512;

    cs_low();
    if (count == 1) {
        if (sd_send_cmd(CMD24, (uint32_t)sector) == 0 && sd_tx_block(buff, 0xFE)) count = 0;
    } else {
        if (s_card_type & CT_SD1) { sd_send_cmd(CMD55, 0); sd_send_cmd(CMD23, count); }
        if (sd_send_cmd(CMD25, (uint32_t)sector) == 0) {
            do {
                if (!sd_tx_block(buff, 0xFC)) break;
                buff += 512;
            } while (--count);
            if (!sd_tx_block(0, 0xFD)) count = 1;   /* STOP_TRAN */
        }
    }
    cs_high();
    spi_rx();
    return count ? RES_ERROR : RES_OK;
}

DRESULT disk_ioctl(BYTE drv, BYTE ctrl, void *buff)
{
    DRESULT res = RES_ERROR;
    uint8_t n, csd[16];
    if (drv) return RES_PARERR;
    if (s_stat & STA_NOINIT) return RES_NOTRDY;

    cs_low();
    switch (ctrl) {
    case CTRL_SYNC:
        if (sd_ready_wait(500u) == 0xFF) res = RES_OK;
        break;
    case GET_SECTOR_COUNT:
        if (sd_send_cmd(CMD9, 0) == 0 && sd_rx_block(csd, 16)) {
            if ((csd[0] >> 6) == 1) {                       /* SDC v2 */
                uint32_t csize = csd[9] + ((uint16_t)csd[8] << 8) + 1;
                *(LBA_t *)buff = (LBA_t)csize << 10;
            } else {                                        /* MMC / SDC v1 */
                n = (csd[5] & 15) + ((csd[10] & 128) >> 7) + ((csd[9] & 3) << 1) + 2;
                uint32_t csize = (csd[8] >> 6) + ((uint16_t)csd[7] << 2)
                               + ((uint16_t)(csd[6] & 3) << 10) + 1;
                *(LBA_t *)buff = (LBA_t)csize << (n - 9);
            }
            res = RES_OK;
        }
        break;
    case GET_SECTOR_SIZE:
        *(WORD *)buff = 512;
        res = RES_OK;
        break;
    case GET_BLOCK_SIZE:
        *(DWORD *)buff = 1;          /* erase block size unknown to 1 sector */
        res = RES_OK;
        break;
    default:
        res = RES_PARERR;
        break;
    }
    cs_high();
    spi_rx();
    return res;
}

void sd_spi_init(void)
{
    /* This build runs no PLL, so the default PLL1Q source would be dead; per_ck = HSI = 64 MHz */
    RCC_PeriphCLKInitTypeDef p = {0};
    p.PeriphClockSelection = RCC_PERIPHCLK_SPI3;
    p.Spi123ClockSelection = RCC_SPI123CLKSOURCE_CLKP;
    if (HAL_RCCEx_PeriphCLKConfig(&p) != HAL_OK) Error_Handler();

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_SPI3_CLK_ENABLE();

    HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_SET);
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Pin   = SD_CS_PIN;
    HAL_GPIO_Init(SD_CS_PORT, &g);

    /* Pull MISO up so a missing card idles the line high (reads 0xFF) instead of floating */
    g.Mode      = GPIO_MODE_AF_PP;
    g.Alternate = GPIO_AF6_SPI3;
    g.Pin       = GPIO_PIN_10 | GPIO_PIN_12;
    HAL_GPIO_Init(GPIOC, &g);
    g.Pull      = GPIO_PULLUP;
    g.Pin       = GPIO_PIN_11;
    HAL_GPIO_Init(GPIOC, &g);

    spi_slow();
    s_stat = STA_NOINIT;
}
