/* The board fits an 8 MHz CMOS oscillator (Y1) on the HSE input, but we deliberately do not use it */
#include "stm32g0xx_hal.h"
#include "board.h"

void Error_Handler(void);

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef pcfg = {0};

    /* Enable HSI16, /1, no PLL. HSE is left in its reset state (off). */
    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSIDiv              = RCC_HSI_DIV1;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState        = RCC_PLL_OFF;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    /* Switch SYSCLK to HSI, AHB /1, APB /1 */
    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK
                       | RCC_CLOCKTYPE_PCLK1;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_HSI;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0) != HAL_OK) Error_Handler();

    /* FDCAN kernel from PCLK1 = 16 MHz */
    pcfg.PeriphClockSelection = RCC_PERIPHCLK_FDCAN;
    pcfg.FdcanClockSelection  = RCC_FDCANCLKSOURCE_PCLK1;
    if (HAL_RCCEx_PeriphCLKConfig(&pcfg) != HAL_OK) Error_Handler();

    /* No MCO output. An earlier revision exported HSI16/4 = 4 MHz on PA9 as a "bodge" master clock for the ADS131B04-Q1, on the theory the chip needed an external clock */
}
