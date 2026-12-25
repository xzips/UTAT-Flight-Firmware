/* fmc_temp.h: FMC board temperatures from two NCU18XH103 NTC thermistors */
#ifndef FMC_TEMP_H
#define FMC_TEMP_H

#include <stdint.h>

#define FMC_TEMP_INVALID_CC  0x7FFF   /* open / short / out of range */

void fmc_temp_init(void);

void fmc_temp_read(int16_t *t_h7_cc, int16_t *t_pwr_cc);

#endif /* FMC_TEMP_H */
