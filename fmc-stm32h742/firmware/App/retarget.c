/* newlib's _write (see syscalls.c) funnels each byte to __io_putchar, which is otherwise an undefined weak symbol; calling it would branch to 0 and HardFault */
#include "stm32h7xx_hal.h"

int __io_putchar(int ch)
{
    ITM_SendChar((uint32_t)ch);
    return ch;
}
