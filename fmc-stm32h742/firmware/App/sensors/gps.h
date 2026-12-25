/*
 * gps.c
 *
 *  Created on: Mar 30, 2026
 *      Author: Amelia
 */

#ifndef INC_GPS_H_
#define INC_GPS_H_

#include "main.h"
#include "usart.h"
#include "stm32h7xx_hal.h"
#include <stdint.h>
#include <stdbool.h>

/* Peripheral binding */
#define GPS_UART            huart3          /* swap to your actual handle     */
#define GPS_DMA_BUF_SIZE    256             /* circular DMA receive buffer    */

/* Parsed data */
typedef struct {
    /* Position */
    double   latitude;          /* degrees, positive = N                      */
    double   longitude;         /* degrees, positive = E                      */
    float    altitude_m;        /* MSL altitude in metres                     */

    /* Velocity */
    float    speed_mps;         /* ground speed in m/s                        */
    float    course_deg;        /* true course over ground, degrees           */

    /* Time (UTC) */
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;

    /* Quality */
    uint8_t  fix_quality;       /* 0=invalid, 1=GPS, 2=DGPS, 4=RTK           */
    uint8_t  satellites;        /* satellites in use                          */
    float    hdop;              /* horizontal dilution of precision           */

    /* Status */
    bool     valid;             /* true when fix_quality > 0 and data fresh   */
} GPS_Data_t;

/* Return codes (match project convention) */
#define GPS_OK      0
#define GPS_ERROR   1
#define GPS_TIMEOUT 2

/* Public API */
uint8_t GPS_Init(void);
uint8_t GPS_Read(void);         /* call periodically; parses buffered NMEA    */
uint8_t GPS_Print(void);

extern GPS_Data_t gps;
extern uint32_t   GPS_bytes_seen;   /* RX liveness counter (bytes drained) */
extern UART_HandleTypeDef GPS_UART;

#endif /* INC_GPS_H_ */
