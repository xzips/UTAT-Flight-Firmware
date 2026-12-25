#ifndef IMC_H
#define IMC_H
#include <stdint.h>

void imc_init(void);

/* pulse_ms > 0 so momentary pulse of that length; pulse_ms == 0 so latch the line asserted until the opposite command */
void imc_arm(uint16_t pulse_ms);

/* Assert the disarm line (same pulse/latch semantics). */
void imc_disarm(uint16_t pulse_ms);

void imc_tick(uint32_t now_ms);

void imc_get_state(uint8_t *armed, uint8_t *arm_line, uint8_t *disarm_line);

#endif
