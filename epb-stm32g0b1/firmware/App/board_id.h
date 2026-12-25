#ifndef EPB_BOARD_ID_H
#define EPB_BOARD_ID_H
#include <stdint.h>
void board_id_init(void);
uint8_t board_id_get(void);   /* 0..7 sampled once at boot */
#endif
