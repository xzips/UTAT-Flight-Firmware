/* fmc_sensors.h: FMC onboard-sensor integration layer */
#ifndef FMC_SENSORS_H
#define FMC_SENSORS_H

#include <stdint.h>

#define FMC_SENS_IMU    (1u << 0)
#define FMC_SENS_ACCEL  (1u << 1)
#define FMC_SENS_BARO   (1u << 2)
#define FMC_SENS_MAG    (1u << 3)
#define FMC_SENS_GPS    (1u << 4)

uint8_t fmc_sensors_init(void);

void fmc_sensors_task(uint32_t now_ms);

/* Single downlink chokepoint */
void fmc_downlink(uint32_t can_id, const uint8_t *data, uint8_t len);

#endif /* FMC_SENSORS_H */
