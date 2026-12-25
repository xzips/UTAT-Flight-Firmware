/* leds.h: PMB indicator LED array (firmware-driven */
#ifndef PMB_LEDS_H
#define PMB_LEDS_H

#include <stdint.h>
#include <stdbool.h>

void pmb_leds_init(void);

/* Update the three category gauges */
void pmb_leds_update(uint32_t power_mw, int16_t tmax_cc, uint16_t v_batt_mv);

#endif /* PMB_LEDS_H */
