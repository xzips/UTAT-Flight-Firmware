/* The stock FMC firmware initialised no such thing, which is why the GPS "never worked": there was nothing behind huart3, so not a single byte could ever be received (verified root cause, 2026-06-06) */
#ifndef GNSS_UART_H
#define GNSS_UART_H

void gnss_uart_init(void);

#endif /* GNSS_UART_H */
