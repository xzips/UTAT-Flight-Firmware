/* sd_log.h: crash-safe CSV telemetry logger on the SD card (SPI3) */
#ifndef FMC_SD_LOG_H
#define FMC_SD_LOG_H

#include <stdint.h>

void sd_log_init(void);                 /* mount + open session file (best effort) */
void sd_log_task(uint32_t now_ms);      /* drain ring, periodic sync, retry mount  */

/* Append one telemetry frame as a CSV row (non-blocking; safe to call often). */
void sd_log_frame(uint32_t can_id, const uint8_t *data, uint8_t len);

void sd_log_get_status(uint8_t *state, uint8_t *err,
                       uint16_t *free_mb, uint32_t *written_kb);

#endif /* FMC_SD_LOG_H */
