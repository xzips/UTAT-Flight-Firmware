#ifndef CAN_LINK_H
#define CAN_LINK_H
#include <stdint.h>
#include <stdbool.h>
#include "rt_proto.h"

void can_link_init(void);
bool can_link_send(uint32_t extId, const uint8_t *data, uint8_t len);
bool can_link_recv(uint32_t *extId, uint8_t *data, uint8_t *len);
#endif
