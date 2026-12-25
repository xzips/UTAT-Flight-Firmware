/* sd_spi.h: SPI SD/MMC block driver for FatFs (FMC, SPI3).
 *
 * Implements the FatFs disk_* interface (diskio.h) over SPI3:
 *   SCK  PC10   MISO PC11   MOSI PC12   (AF6)      CS  PD2 (GPIO, active low)
 *
 * Adapted from the standard Elm-Chan SPI/MMC sample, hardened for an
 * unattended logger: all command/ready waits use HAL_GetTick() deadlines (so a
 * missing or yanked card can never hang the loop), and the bus runs slow
 * (<400 kHz) through card initialisation then switches to a fast clock for
 * data transfer. SPI3's kernel clock is taken from per_ck (CLKP) because this
 * build runs no PLL.
 */
#ifndef FMC_SD_SPI_H
#define FMC_SD_SPI_H

#include "ff.h"
#include "diskio.h"

/* Bring up SPI3 + the CS GPIO. Call once before the first f_mount(). */
void sd_spi_init(void);

#endif /* FMC_SD_SPI_H */
