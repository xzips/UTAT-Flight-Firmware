/* spi.h: compatibility shim */
#ifndef FMC_SPI_H
#define FMC_SPI_H

#include "stm32h7xx_hal.h"

extern SPI_HandleTypeDef hspi4;   /* shared sensor SPI bus (SPI4) */

/* Switch the shared bus clock mode (CPOL/CPHA) for the next transaction */
void sensors_spi_set_mode(uint32_t cpol, uint32_t cpha);

#define SENSORS_SPI_MODE0()  sensors_spi_set_mode(SPI_POLARITY_LOW,  SPI_PHASE_1EDGE)
#define SENSORS_SPI_MODE3()  sensors_spi_set_mode(SPI_POLARITY_HIGH, SPI_PHASE_2EDGE)

#endif /* FMC_SPI_H */
