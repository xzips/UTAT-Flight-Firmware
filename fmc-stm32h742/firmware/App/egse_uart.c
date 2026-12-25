/* EGSE RS-422 link (FMC to ground station, bidirectional) Wire frame layout (see rt_proto.h) */
#include "egse_uart.h"
#include "board.h"
#include "rt_proto.h"
#include <string.h>

void Error_Handler(void);

static UART_HandleTypeDef hegse;

#define EGSE_RX_RING_SZ 256
static volatile uint8_t  rx_ring[EGSE_RX_RING_SZ];
static volatile uint16_t rx_head, rx_tail;

static void rx_push(uint8_t b)
{
    uint16_t next = (uint16_t)(rx_head + 1) % EGSE_RX_RING_SZ;
    if (next != rx_tail) {              /* drop on overflow */
        rx_ring[rx_head] = b;
        rx_head = next;
    }
}

static bool rx_pop(uint8_t *b)
{
    if (rx_head == rx_tail) return false;
    *b = rx_ring[rx_tail];
    rx_tail = (uint16_t)(rx_tail + 1) % EGSE_RX_RING_SZ;
    return true;
}

/* Frames are now built into this ring and shifted out one byte per TXE interrupt, so the loop never blocks and the link runs at full 460800-baud bandwidth */
#define EGSE_TX_RING_SZ 8192u            /* power of two */
static uint8_t  tx_ring[EGSE_TX_RING_SZ];
static volatile uint32_t tx_head, tx_tail;
static uint32_t tx_dropped;              /* frames dropped on ring overflow */

static uint32_t egse_tx_used(void) { return (tx_head - tx_tail) & (EGSE_TX_RING_SZ - 1); }
static uint32_t egse_tx_free(void) { return EGSE_TX_RING_SZ - 1 - egse_tx_used(); }

static void egse_tx_push(const uint8_t *b, uint32_t n)
{
    if (n > egse_tx_free()) { tx_dropped++; return; }   /* drop the whole frame */
    for (uint32_t i = 0; i < n; i++) {
        tx_ring[tx_head] = b[i];
        tx_head = (tx_head + 1) & (EGSE_TX_RING_SZ - 1);
    }
}

void egse_uart_init(void)
{
    GPIO_InitTypeDef g = {0};
    EGSE_UART_GPIO_CLK_EN();
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = EGSE_UART_AF;
    g.Pin       = EGSE_UART_TX_PIN; HAL_GPIO_Init(EGSE_UART_TX_PORT, &g);
    g.Pin       = EGSE_UART_RX_PIN; HAL_GPIO_Init(EGSE_UART_RX_PORT, &g);

    EGSE_UART_CLK_ENABLE();
    hegse.Instance              = EGSE_UART;
    hegse.Init.BaudRate         = EGSE_UART_BAUD;
    hegse.Init.WordLength       = UART_WORDLENGTH_8B;
    hegse.Init.StopBits         = UART_STOPBITS_1;
    hegse.Init.Parity           = UART_PARITY_NONE;
    hegse.Init.Mode             = UART_MODE_TX_RX;
    hegse.Init.HwFlowCtl        = UART_HWCONTROL_NONE;
    hegse.Init.OverSampling     = UART_OVERSAMPLING_16;
    hegse.Init.OneBitSampling   = UART_ONE_BIT_SAMPLE_DISABLE;
    hegse.Init.ClockPrescaler   = UART_PRESCALER_DIV1;
    hegse.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&hegse) != HAL_OK) { Error_Handler(); }

    __HAL_UART_ENABLE_IT(&hegse, UART_IT_RXNE);
    HAL_NVIC_SetPriority(EGSE_UART_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(EGSE_UART_IRQn);
}

void EGSE_UART_IRQHandler(void)
{
    if (__HAL_UART_GET_FLAG(&hegse, UART_FLAG_RXNE)) {
        uint8_t b = (uint8_t)(EGSE_UART->RDR & 0xFF);
        rx_push(b);
    }
    if (__HAL_UART_GET_IT_SOURCE(&hegse, UART_IT_TXE) &&
        (EGSE_UART->ISR & USART_ISR_TXE_TXFNF)) {
        if (egse_tx_used()) {
            EGSE_UART->TDR = tx_ring[tx_tail];
            tx_tail = (tx_tail + 1) & (EGSE_TX_RING_SZ - 1);
        } else {
            __HAL_UART_DISABLE_IT(&hegse, UART_IT_TXE);
        }
    }
    /* Clear errors so framing/noise don't latch us. */
    if (EGSE_UART->ISR & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) {
        EGSE_UART->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;
    }
}

bool egse_uart_try_rx_byte(uint8_t *b)
{
    return rx_pop(b);
}

typedef enum { WAIT_MAGIC, WAIT_LEN_LO, WAIT_LEN_HI, READ_PAYLOAD,
               WAIT_CRC_LO, WAIT_CRC_HI } fsm_t;

#define FRAME_MAX_LEN 12              /* 4 byte ID + 8 byte data */

static fsm_t    fsm     = WAIT_MAGIC;
static uint16_t need_len;
static uint16_t got_len;
static uint8_t  buf[FRAME_MAX_LEN];
static uint16_t crc_lo;
static bool     frame_ready;
static uint32_t out_id;
static uint8_t  out_data[8];
static uint8_t  out_len;

static void fsm_reset(void) { fsm = WAIT_MAGIC; got_len = 0; }

static void fsm_byte(uint8_t b)
{
    switch (fsm) {
    case WAIT_MAGIC:
        if (b == RT_RS422_MAGIC) { fsm = WAIT_LEN_LO; }
        break;
    case WAIT_LEN_LO:
        need_len = b;
        fsm = WAIT_LEN_HI;
        break;
    case WAIT_LEN_HI:
        need_len |= (uint16_t)b << 8;
        if (need_len < 4 || need_len > FRAME_MAX_LEN) { fsm_reset(); break; }
        got_len = 0;
        fsm = READ_PAYLOAD;
        break;
    case READ_PAYLOAD:
        buf[got_len++] = b;
        if (got_len == need_len) { fsm = WAIT_CRC_LO; }
        break;
    case WAIT_CRC_LO:
        crc_lo = b;
        fsm = WAIT_CRC_HI;
        break;
    case WAIT_CRC_HI: {
        uint16_t crc_rx = (uint16_t)crc_lo | ((uint16_t)b << 8);
        uint8_t hdr[2] = { (uint8_t)(need_len & 0xFF), (uint8_t)(need_len >> 8) };
        uint16_t crc_calc = rt_crc16(hdr, 2);
        for (uint16_t i = 0; i < need_len; ++i) {
            uint8_t one = buf[i];
            uint16_t c = crc_calc;
            c ^= (uint16_t)one << 8;
            for (int k = 0; k < 8; ++k)
                c = (c & 0x8000u) ? (uint16_t)((c << 1) ^ 0x1021u) : (uint16_t)(c << 1);
            crc_calc = c;
        }
        if (crc_rx == crc_calc) {
            out_id  = (uint32_t)buf[0]
                    | (uint32_t)buf[1] << 8
                    | (uint32_t)buf[2] << 16
                    | (uint32_t)buf[3] << 24;
            out_len = (uint8_t)(need_len - 4);
            if (out_len > 8) out_len = 8;
            memcpy(out_data, &buf[4], out_len);
            frame_ready = true;
        }
        fsm_reset();
        break;
    }
    }
}

void egse_rx_feed(const uint8_t *bytes, size_t n)
{
    for (size_t i = 0; i < n; ++i) fsm_byte(bytes[i]);
}

bool egse_frame_take(uint32_t *id, uint8_t *data, uint8_t *len)
{
    if (!frame_ready) return false;
    *id  = out_id;
    *len = out_len;
    memcpy(data, out_data, out_len);
    frame_ready = false;
    return true;
}

/* Safety kick: if the ring has bytes but the TXE interrupt is somehow off, re-arm it */
void egse_uart_tx_task(void)
{
    if (egse_tx_used()) __HAL_UART_ENABLE_IT(&hegse, UART_IT_TXE);
}

void egse_frame_send(uint32_t id, const uint8_t *data, uint8_t len)
{
    if (len > 8) len = 8;
    uint8_t payload[12];
    payload[0] = (uint8_t)(id      );
    payload[1] = (uint8_t)(id >>  8);
    payload[2] = (uint8_t)(id >> 16);
    payload[3] = (uint8_t)(id >> 24);
    memcpy(&payload[4], data, len);
    uint16_t plen = (uint16_t)(4 + len);

    uint8_t hdr2[2] = { (uint8_t)(plen & 0xFF), (uint8_t)(plen >> 8) };

    uint16_t crc = rt_crc16(hdr2, 2);
    for (uint16_t i = 0; i < plen; ++i) {
        uint16_t c = crc;
        c ^= (uint16_t)payload[i] << 8;
        for (int k = 0; k < 8; ++k)
            c = (c & 0x8000u) ? (uint16_t)((c << 1) ^ 0x1021u) : (uint16_t)(c << 1);
        crc = c;
    }

    uint8_t frame[3 + 12 + 2];
    uint16_t p = 0;
    frame[p++] = RT_RS422_MAGIC;
    frame[p++] = hdr2[0];
    frame[p++] = hdr2[1];
    memcpy(&frame[p], payload, plen); p += plen;
    frame[p++] = (uint8_t)(crc & 0xFF);
    frame[p++] = (uint8_t)(crc >> 8);
    egse_tx_push(frame, p);
    __HAL_UART_ENABLE_IT(&hegse, UART_IT_TXE);   /* kick the TX interrupt */
}
