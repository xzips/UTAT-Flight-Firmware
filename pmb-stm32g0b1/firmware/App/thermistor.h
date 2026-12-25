/* thermistor.h: NCU18XH103 (10k NTC) raw-ADC to temperature */
#ifndef THERMISTOR_H
#define THERMISTOR_H

#include <stdint.h>

#define THERM_INVALID_CC  0x7FFF   /* open / short / out of range */

int16_t thermistor_raw_to_cc(uint16_t raw);

#endif /* THERMISTOR_H */
