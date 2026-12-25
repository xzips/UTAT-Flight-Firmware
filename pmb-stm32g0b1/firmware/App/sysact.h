/* sysact.h: SYS_ACT activity LED (breathing PWM on PA15 / TIM2_CH1). */
#ifndef PMB_SYSACT_H
#define PMB_SYSACT_H

#include <stdint.h>

void sysact_init(void);            /* set up TIM2_CH1 PWM on PA15 */
void sysact_update(uint32_t now_ms); /* call often; self-throttles to ~60 Hz */

#endif /* PMB_SYSACT_H */
