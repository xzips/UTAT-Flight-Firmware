/* IMC clock tree (placeholder, copied from an early EPB HSE config) */
#include "stm32g0xx_hal.h"
#include "board.h"

void Error_Handler(void);

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef pcfg = {0};

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_BYPASS;        /* Y1 is an active CMOS osc */
    osc.PLL.PLLState   = RCC_PLL_OFF;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK
                       | RCC_CLOCKTYPE_PCLK1;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_HSE;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0) != HAL_OK) Error_Handler();

    pcfg.PeriphClockSelection = RCC_PERIPHCLK_FDCAN;
    pcfg.FdcanClockSelection  = RCC_FDCANCLKSOURCE_PCLK1;   /* 8 MHz */
    if (HAL_RCCEx_PeriphCLKConfig(&pcfg) != HAL_OK) Error_Handler();
}
