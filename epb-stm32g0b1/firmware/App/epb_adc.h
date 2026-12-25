/* epb_adc.h: EPB internal-ADC system monitor */
#ifndef EPB_ADC_H
#define EPB_ADC_H

#include <stdint.h>
#include "board.h"

void epb_adc_init(void);

/* Fills avg[EPB_ADC_N_CH] with the mean raw count per channel since the last call and resets the accumulator */
uint32_t epb_adc_get_avg(uint16_t avg[EPB_ADC_N_CH]);

#endif /* EPB_ADC_H */
