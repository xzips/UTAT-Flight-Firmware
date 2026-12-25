#include "rfd_uart.h"
#include "rt_proto.h"
#include "stm32h7xx_hal.h"
#include <string.h>

void Error_Handler(void);

/* Bump (and match on the radio) for more downlink throughput; 57600 is the factory default and "just works" */
#ifndef RFD_BAUD
#define RFD_BAUD            57600u
#endif
#ifndef RFD_EVERY_N_DEFAULT
#define RFD_EVERY_N_DEFAULT 1u       /* full rate (overflow just drops frames) */
#endif

#define RFD_EN_PORT   GPIOA
#define RFD_EN_PIN    GPIO_PIN_15
#define TX_RING_SZ    2048u          /* software TX FIFO, power of two */

static UART_HandleTypeDef s_uart;
static uint8_t  s_every_n = RFD_EVERY_N_DEFAULT;
static uint8_t  s_flags;            /* RT_RFD_FLAG_* */
static uint16_t s_tx_frames;
static uint32_t s_tx_bytes;
static uint32_t s_call_count;

/* This decouples mirroring from the slow air link: if the radio can't keep up the FIFO fills and whole frames are dropped (counted), but the CAN to/from RS422 bridge is never blocked */
static uint8_t  s_tx[TX_RING_SZ];
static volatile uint32_t s_tx_head, s_tx_tail;
static uint32_t s_tx_dropped;       /* frames dropped on FIFO overflow */

static uint32_t tx_used(void) { return (s_tx_head - s_tx_tail) & (TX_RING_SZ - 1); }
static uint32_t tx_free(void) { return TX_RING_SZ - 1 - tx_used(); }

void rfd_uart_init(void)
{
    /* Load switch: drive RFD900_EN (PA15) high to power the radio's 5V buck. */
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(RFD_EN_PORT, RFD_EN_PIN, GPIO_PIN_SET);
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = RFD_EN_PIN;
    HAL_GPIO_Init(RFD_EN_PORT, &g);
    s_flags |= RT_RFD_FLAG_POWERED;

    /* USART1: TX PA9 (AF7), RX PB15 (AF4) */
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF7_USART1;
    g.Pin       = GPIO_PIN_9;  HAL_GPIO_Init(GPIOA, &g);
    g.Alternate = GPIO_AF4_USART1;
    g.Pin       = GPIO_PIN_15; HAL_GPIO_Init(GPIOB, &g);

    __HAL_RCC_USART1_CLK_ENABLE();
    s_uart.Instance          = USART1;
    s_uart.Init.BaudRate     = RFD_BAUD;
    s_uart.Init.WordLength   = UART_WORDLENGTH_8B;
    s_uart.Init.StopBits     = UART_STOPBITS_1;
    s_uart.Init.Parity       = UART_PARITY_NONE;
    s_uart.Init.Mode         = UART_MODE_TX_RX;
    s_uart.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    s_uart.Init.OverSampling = UART_OVERSAMPLING_16;
    s_uart.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    s_uart.Init.ClockPrescaler = UART_PRESCALER_DIV1;
    s_uart.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&s_uart) != HAL_OK) Error_Handler();

    s_flags |= RT_RFD_FLAG_ENABLED;
}

static void tx_push(const uint8_t *b, uint32_t n)
{
    if (n > tx_free()) { s_tx_dropped++; return; }    /* drop whole frame */
    for (uint32_t i = 0; i < n; i++) {
        s_tx[s_tx_head] = b[i];
        s_tx_head = (s_tx_head + 1) & (TX_RING_SZ - 1);
    }
}

void rfd_mirror_frame(uint32_t id, const uint8_t *data, uint8_t len)
{
    if (!(s_flags & RT_RFD_FLAG_ENABLED)) return;
    uint8_t n = s_every_n ? s_every_n : 1u;
    if ((s_call_count++ % n) != 0) return;            /* decimate */

    if (len > 8) len = 8;
    uint8_t frame[3 + 12 + 2];
    uint16_t plen = (uint16_t)(4 + len);
    uint8_t payload[12];
    payload[0] = (uint8_t)(id);
    payload[1] = (uint8_t)(id >> 8);
    payload[2] = (uint8_t)(id >> 16);
    payload[3] = (uint8_t)(id >> 24);
    memcpy(&payload[4], data, len);

    /* CRC-16/CCITT-FALSE over LEN + PAYLOAD (same wire format as egse_uart.c). */
    uint8_t hdr2[2] = { (uint8_t)(plen & 0xFF), (uint8_t)(plen >> 8) };
    uint16_t crc = rt_crc16(hdr2, 2);
    for (uint16_t i = 0; i < plen; ++i) {
        uint16_t c = crc;
        c ^= (uint16_t)payload[i] << 8;
        for (int k = 0; k < 8; ++k)
            c = (c & 0x8000u) ? (uint16_t)((c << 1) ^ 0x1021u) : (uint16_t)(c << 1);
        crc = c;
    }

    uint16_t p = 0;
    frame[p++] = RT_RS422_MAGIC;
    frame[p++] = hdr2[0];
    frame[p++] = hdr2[1];
    memcpy(&frame[p], payload, plen); p += plen;
    frame[p++] = (uint8_t)(crc & 0xFF);
    frame[p++] = (uint8_t)(crc >> 8);

    tx_push(frame, p);
    s_tx_frames++;
    s_tx_bytes += p;
}

void rfd_uart_task(void)
{
    while (tx_used() && (s_uart.Instance->ISR & USART_ISR_TXE_TXFNF)) {
        s_uart.Instance->TDR = s_tx[s_tx_tail];
        s_tx_tail = (s_tx_tail + 1) & (TX_RING_SZ - 1);
    }
}

void rfd_set_every_n(uint8_t n) { s_every_n = n ? n : 1u; }

void rfd_get_status(uint8_t *flags, uint8_t *every_n,
                    uint16_t *tx_frames, uint32_t *tx_bytes)
{
    *flags     = s_flags;
    *every_n   = s_every_n ? s_every_n : 1u;
    *tx_frames = s_tx_frames;
    *tx_bytes  = s_tx_bytes;
}
