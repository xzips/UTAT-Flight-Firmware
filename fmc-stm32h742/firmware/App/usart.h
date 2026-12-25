/* usart.h: compatibility shim */
#ifndef FMC_USART_H
#define FMC_USART_H

#include "stm32h7xx_hal.h"

extern UART_HandleTypeDef huart3;   /* GNSS UART (USART3, 38400 8N1) */

#endif /* FMC_USART_H */
