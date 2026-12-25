/* Voltage scale: VOS3 (default after reset) */
#include "stm32h7xx_hal.h"
#include "board.h"

void Error_Handler(void);

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef pcfg = {0};

    /* Power: keep VOS3 (default after reset). LDO supply. */
    HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE3);
    while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) { /* spin */ }

    /* HSI on (always default), HSE in bypass for FDCAN kernel clock. */
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSE;
    osc.HSIState       = RCC_HSI_DIV1;             /* HSI ON, divider /1 gives 64 MHz */
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.HSEState       = RCC_HSE_BYPASS;           /* Y2 = active CMOS osc */
    osc.PLL.PLLState   = RCC_PLL_OFF;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) { Error_Handler(); }

    /* SYSCLK = HSI. All bus prescalers = /1, giving AHB=64, APB1=64, APB2=64. */
    clk.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK
                  | RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2
                  | RCC_CLOCKTYPE_D1PCLK1 | RCC_CLOCKTYPE_D3PCLK1;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_HSI;
    clk.SYSCLKDivider  = RCC_SYSCLK_DIV1;
    clk.AHBCLKDivider  = RCC_HCLK_DIV1;
    clk.APB1CLKDivider = RCC_APB1_DIV1;
    clk.APB2CLKDivider = RCC_APB2_DIV1;
    clk.APB3CLKDivider = RCC_APB3_DIV1;
    clk.APB4CLKDivider = RCC_APB4_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0) != HAL_OK) { Error_Handler(); }

    /* Peripheral kernel clocks. FDCAN from HSE (8 MHz). */
    pcfg.PeriphClockSelection = RCC_PERIPHCLK_FDCAN;
    pcfg.FdcanClockSelection  = RCC_FDCANCLKSOURCE_HSE;
    if (HAL_RCCEx_PeriphCLKConfig(&pcfg) != HAL_OK) { Error_Handler(); }
}
