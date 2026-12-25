/* pmb_adc.h: PMB analog acquisition */
#ifndef PMB_ADC_H
#define PMB_ADC_H

#include <stdint.h>
#include "board.h"

void pmb_adc_init(void);

/* Fills avg[ADC_N_CH] with the mean raw count per channel since the last call and resets the accumulator */
uint32_t pmb_adc_get_avg(uint16_t avg[ADC_N_CH]);

#endif /* PMB_ADC_H */
