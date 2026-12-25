/* No inbound commands are parsed yet, but the RX pin is configured so that can be added without touching wiring */
#ifndef FMC_RFD_UART_H
#define FMC_RFD_UART_H

#include <stdint.h>

void rfd_uart_init(void);   /* enable load switch, bring up USART1 */

/* Applies the every-N decimation and RS-422 framing, then queues the bytes in a software FIFO; cheap and never blocks */
void rfd_mirror_frame(uint32_t can_id, const uint8_t *data, uint8_t len);

/* Drain the TX FIFO to USART1 (non-blocking). Call every super-loop iteration. */
void rfd_uart_task(void);

void rfd_set_every_n(uint8_t n);   /* 0/1 = every frame, N = 1 of every N */

void rfd_get_status(uint8_t *flags, uint8_t *every_n,
                    uint16_t *tx_frames, uint32_t *tx_bytes);

#endif /* FMC_RFD_UART_H */
