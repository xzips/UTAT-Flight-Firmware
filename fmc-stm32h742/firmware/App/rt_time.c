/* The FMC is the time master: it never applies a sync, so its offset stays 0 and global == local */
#include "rt_time.h"
#include "board.h"

static volatile int32_t s_offset_us;   /* global = local + offset */
static volatile int     s_synced;

void rt_time_init(void)
{
    __HAL_RCC_TIM2_CLK_ENABLE();
    TIM2->CR1 = 0;
    TIM2->PSC = (uint32_t)(SystemCoreClock / 1000000u) - 1u;   /* 1 us / tick */
    TIM2->ARR = 0xFFFFFFFFu;                                   /* 32-bit free run */
    TIM2->EGR = TIM_EGR_UG;                                    /* latch PSC/ARR */
    TIM2->CNT = 0;
    TIM2->CR1 = TIM_CR1_CEN;                                   /* start up-count */
    s_offset_us = 0;
    s_synced = 0;
}

uint32_t rt_time_local_us(void)  { return TIM2->CNT; }
uint32_t rt_time_global_us(void) { return (uint32_t)(TIM2->CNT + (uint32_t)s_offset_us); }

void rt_time_apply_sync(uint32_t master_us, uint32_t local_us_at_rx)
{
    s_offset_us = (int32_t)(master_us - local_us_at_rx);
    s_synced = 1;
}

int rt_time_is_synced(void) { return s_synced; }
