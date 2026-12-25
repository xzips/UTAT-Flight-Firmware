/* TIM2 is otherwise unused on the PMB */
#include "sysact.h"
#include "board.h"
#include "stm32g0xx_hal.h"
#include <math.h>

#define SYSACT_ARR        999u     /* 16 MHz / (PSC+1=16) / 1000 = 1 kHz PWM   */
#define SYSACT_PSC        15u
#define SYSACT_PERIOD_MS  2500u    /* one breath in/out                         */
#define SYSACT_PEAK       0.50f    /* peak duty (~50 % brightness)              */

void sysact_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF2_TIM2;
    g.Pin       = GPIO_PIN_15;
    HAL_GPIO_Init(GPIOA, &g);

    __HAL_RCC_TIM2_CLK_ENABLE();
    TIM2->CR1   = 0;
    TIM2->PSC   = SYSACT_PSC;
    TIM2->ARR   = SYSACT_ARR;
    TIM2->CCR1  = 0;
    TIM2->CCMR1 = (6u << 4) | (1u << 3);   /* OC1M=PWM1 (110), OC1PE=1 */
    TIM2->CCER  = 1u;                       /* CC1E=1, active high       */
    TIM2->EGR   = TIM_EGR_UG;               /* latch PSC/ARR/CCMR        */
    TIM2->CR1   = TIM_CR1_ARPE | TIM_CR1_CEN;
}

void sysact_update(uint32_t now_ms)
{
    static uint32_t last;
    if ((uint32_t)(now_ms - last) < 16u) return;   /* ~60 Hz update is smooth */
    last = now_ms;

    float ph = (float)(now_ms % SYSACT_PERIOD_MS) / (float)SYSACT_PERIOD_MS; /* 0..1 */
    float b  = 0.5f - 0.5f * cosf(6.2831853f * ph);   /* raised cosine 0..1 */
    b = b * b;                                         /* gamma ~2: smooth low end */
    TIM2->CCR1 = (uint32_t)(b * SYSACT_PEAK * (float)(SYSACT_ARR + 1u));
}
