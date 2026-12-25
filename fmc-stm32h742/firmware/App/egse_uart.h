/* EGSE RS-422 UART (ground station link). Framed transport for rt_proto. */
#ifndef EGSE_UART_H
#define EGSE_UART_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void egse_uart_init(void);

/* Push raw bytes from the IRQ-or-poll RX into the framing state machine */
void egse_rx_feed(const uint8_t *bytes, size_t n);

/* Drain framing state machine */
bool egse_frame_take(uint32_t *id, uint8_t *data, uint8_t *len);

/* Build and queue one frame back to GS over RS-422 (non-blocking */
void egse_frame_send(uint32_t id, const uint8_t *data, uint8_t len);

/* Drain the TX FIFO to the UART data register (non-blocking) */
void egse_uart_tx_task(void);

bool egse_uart_try_rx_byte(uint8_t *b);

#endif
