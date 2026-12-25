/* The master simply never applies a sync, so its offset stays 0 and global == local */
#ifndef RT_TIME_H
#define RT_TIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Start the 1 MHz free-running counter (TIM2) */
void rt_time_init(void);

uint32_t rt_time_local_us(void);

uint32_t rt_time_global_us(void);

void rt_time_apply_sync(uint32_t master_us, uint32_t local_us_at_rx);

int rt_time_is_synced(void);

#ifdef __cplusplus
}
#endif
#endif /* RT_TIME_H */
