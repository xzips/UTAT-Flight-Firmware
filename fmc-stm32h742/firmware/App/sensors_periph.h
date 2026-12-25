/* The four sensors do NOT share one SPI mode: the ADXL375 needs mode 3 (CPOL=1, CPHA=1) while the LSM6DSOX, MMC5983MA and MS5611 need mode 0 */
#ifndef SENSORS_PERIPH_H
#define SENSORS_PERIPH_H

void sensors_periph_init(void);

#endif /* SENSORS_PERIPH_H */
