/* The driver translates raw codes to milliamps using the datasheet full-scale range of +/- 1.2 V at gain 1 (default) */
#ifndef ADS131_H
#define ADS131_H

#include <stdint.h>
#include <stdbool.h>

/* One sample-set across all four channels */
typedef struct {
    int32_t raw[4];
    float   mA[4];
    uint8_t connected_mask;
    uint8_t saturated_mask;
    uint8_t error_mask;
} ads131_sample_t;

void ads131_init(void);

/* True when DRDY (PB7) is low, i.e. a fresh conversion is waiting to be read. */
bool ads131_data_ready(void);

bool ads131_try_read(ads131_sample_t *out);

#endif
