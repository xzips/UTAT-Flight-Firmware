/* FDCAN1 link from FMC to EPB / IMC. Classic CAN 2.0B at 500 kbit/s. */
#ifndef CAN_LINK_H
#define CAN_LINK_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "rt_proto.h"

void can_link_init(void);

/* Send a frame. extId is the 29-bit packed rt_can_id. Returns false on TX-full. */
bool can_link_send(uint32_t extId, const uint8_t *data, uint8_t len);

/* Buffer must be at least 8 bytes */
bool can_link_recv(uint32_t *extId, uint8_t *data, uint8_t *len);

#endif
