/**
 * @file    gps.c
 * @brief   NEO-M9N GPS driver over UART (NMEA 0183: GGA + RMC sentences)
 * @author  Amelia
 *
 * Strategy:
 *  - UART idle-line interrupt + DMA circular buffer (HAL_UARTEx_ReceiveToIdle_DMA)
 *    fills GPS_dma_buf[] continuously without blocking.
 *  - GPS_Read() drains new bytes into a line accumulator, splits on '\n',
 *    and dispatches complete sentences to the NMEA parser.
 *  - Only GGA (fix quality, position, altitude, satellites, HDOP) and
 *    RMC (position, speed, course, UTC time, validity) are parsed.
 *    Both sentences are emitted at 1 Hz by default; no UBX config needed.
 */

#include "gps.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

/* Module-level state */
GPS_Data_t gps = {0};
uint32_t   GPS_bytes_seen = 0;   /* total bytes drained from the RX DMA ring */

/* The USART3 RX DMA writes here. On STM32H7 the DMA1 controller (D2 domain)
 * CANNOT reach DTCM (0x20000000), where this firmware's .bss normally lives, so
 * the buffer is forced into AXI SRAM via a dedicated linker section (.dma_buffer
 * to RAM @ 0x24000000). Without this the DMA never updates the buffer and the
 * parser sees nothing. (Verified root cause, 2026-06-06.) */
static uint8_t  GPS_dma_buf[GPS_DMA_BUF_SIZE] __attribute__((section(".dma_buffer")));
static uint16_t GPS_dma_head = 0;                 /* last read position       */

static char     GPS_line_buf[128];                /* accumulates one sentence */
static uint8_t  GPS_line_len = 0;

/* Forward declarations */
static void     Parse_Sentence(const char *sentence);
static void     Parse_GGA(char *s);
static void     Parse_RMC(char *s);
static double   NMEA_Coord(const char *field);
static uint8_t  NMEA_Checksum_Valid(const char *sentence);
static char    *Next_Field(char **cursor);

/* Public API */

/**
 * @brief  Initialise UART and start DMA circular receive.
 * @retval GPS_OK / GPS_ERROR
 */
uint8_t GPS_Init(void)
{
    /* NEO-M9N default baud is 38400; match in CubeMX / your UART init.
     * The module outputs NMEA GGA + RMC at 1 Hz out of the box: no UBX
     * configuration messages are required for basic operation.             */

    HAL_StatusTypeDef status =
        HAL_UARTEx_ReceiveToIdle_DMA(&GPS_UART, GPS_dma_buf, GPS_DMA_BUF_SIZE);
#ifdef GPS_DEBUG
    printf("[GPS_INIT] HAL status: %d\r\n", status);
#endif
    /* Disable DMA half-transfer interrupt; we use the idle callback only. */
    __HAL_DMA_DISABLE_IT(GPS_UART.hdmarx, DMA_IT_HT);

    GPS_dma_head = 0;
    GPS_line_len = 0;
    memset(&gps, 0, sizeof(gps));

    if (status != HAL_OK){
    	//printf("GPS Init Failed\n");
    }
    return (status == HAL_OK) ? GPS_OK : GPS_ERROR;
}

/**
 * @brief  Drain DMA buffer, parse any complete NMEA sentences.
 *         Call this from your task loop (e.g. every 100 ms).
 * @retval GPS_OK always (data validity reflected in gps.valid)
 */
uint8_t GPS_Read(void)
{
    /* Current write position of DMA within the circular buffer */
    uint16_t tail = GPS_DMA_BUF_SIZE -
                    (uint16_t)__HAL_DMA_GET_COUNTER(GPS_UART.hdmarx);

#ifdef GPS_DEBUG
    printf("[GPS_DBG] DMA counter raw: %lu  tail: %u\r\n",
           __HAL_DMA_GET_COUNTER(GPS_UART.hdmarx),
           tail);
    static uint16_t last_tail = 0;
	if (tail != last_tail) {
		printf("[GPS_DBG] tail=%u  buf[0..7]: %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
			   tail,
			   GPS_dma_buf[0], GPS_dma_buf[1], GPS_dma_buf[2], GPS_dma_buf[3],
			   GPS_dma_buf[4], GPS_dma_buf[5], GPS_dma_buf[6], GPS_dma_buf[7]);
		last_tail = tail;
	}
#endif
    while (GPS_dma_head != tail)
    {
        char c = (char)GPS_dma_buf[GPS_dma_head];
        GPS_dma_head = (GPS_dma_head + 1) % GPS_DMA_BUF_SIZE;
        GPS_bytes_seen++;   /* liveness counter: nonzero so UART RX is alive */

        if (c == '\r') continue;  /* ignore CR */

        if (c == '\n')
        {
            /* Null-terminate and dispatch */
            if (GPS_line_len > 0 && GPS_line_len < (uint8_t)sizeof(GPS_line_buf))
            {
                GPS_line_buf[GPS_line_len] = '\0';
                Parse_Sentence(GPS_line_buf);
            }
            GPS_line_len = 0;
        }
        else if (GPS_line_len < (uint8_t)(sizeof(GPS_line_buf) - 1))
        {
            GPS_line_buf[GPS_line_len++] = c;
        }
        else
        {
            /* Overrun: discard and reset */
            GPS_line_len = 0;
        }
    }

    return GPS_OK;
}

/**
 * @brief  Print latest GPS data over SWO / ITM (retarget printf as needed).
 * @retval GPS_OK
 */
uint8_t GPS_Print(void)
{
    printf("[GPS] Fix:%u Sats:%u HDOP:%.1f\r\n",
           gps.fix_quality, gps.satellites, (double)gps.hdop);
    printf("      Lat:%.7f  Lon:%.7f  Alt:%.1f m\r\n",
           gps.latitude, gps.longitude, (double)gps.altitude_m);
    printf("      Speed:%.2f m/s  Course:%.1f deg\r\n",
           (double)gps.speed_mps, (double)gps.course_deg);
    printf("      UTC: %02u:%02u:%02u  Valid:%s\r\n",
           gps.hour, gps.minute, gps.second, gps.valid ? "YES" : "NO");
    return GPS_OK;
}

/* UART idle-line callback (called by HAL from ISR) */

/**
 * @brief  Override weak HAL callback.  We do nothing here because GPS_Read()
 *         polls the DMA write pointer directly, so no flag is needed.
 *         Add an RTOS task notification here if you want event-driven reads.
 */
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    (void)Size;
    if (huart->Instance == GPS_UART.Instance)
    {
        /* Optional: set an RTOS event flag / semaphore here */
    }
}

/* Internal: sentence dispatch */

static void Parse_Sentence(const char *sentence)
{
    /* Must start with '$' and have a valid checksum */
    if (sentence[0] != '$') return;
    if (!NMEA_Checksum_Valid(sentence)) return;

    /* Copy so we can tokenise in-place */
    static char buf[128];
    strncpy(buf, sentence, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    /* Strip checksum suffix (*XX) before parsing fields */
    char *star = strchr(buf, '*');
    if (star) *star = '\0';

    /* Identify sentence type (talker-agnostic: GPGGA, GNGGA, etc.) */
    const char *type = buf + 3;   /* skip $GP / $GN / $GL ... */

    if      (strncmp(type, "GGA", 3) == 0) Parse_GGA(buf);
    else if (strncmp(type, "RMC", 3) == 0) Parse_RMC(buf);
}

/* Internal: GGA parser
 *
 *  $xxGGA,hhmmss.ss,Lat,N,Lon,E,Q,NN,HDOP,Alt,M,Sep,M,Age,Ref*cs
 *  Field indices (0-based after splitting on ','):
 *   0=type  1=time  2=lat  3=N/S  4=lon  5=E/W  6=quality  7=sats
 *   8=hdop  9=alt  10=M  11=sep  12=M  13=age  14=ref
 */

static void Parse_GGA(char *s)
{
    char *cur = s;
    char *fields[15];
    int n = 0;

    while (n < 15)
    {
        fields[n++] = Next_Field(&cur);
        if (!cur) break;
    }
    if (n < 10) return;

    /* UTC time */
    if (fields[1] && strlen(fields[1]) >= 6)
    {
        gps.hour   = (uint8_t)((fields[1][0] - '0') * 10 + (fields[1][1] - '0'));
        gps.minute = (uint8_t)((fields[1][2] - '0') * 10 + (fields[1][3] - '0'));
        gps.second = (uint8_t)((fields[1][4] - '0') * 10 + (fields[1][5] - '0'));
    }

    gps.fix_quality = (uint8_t)atoi(fields[6] ? fields[6] : "0");
    gps.satellites  = (uint8_t)atoi(fields[7] ? fields[7] : "0");
    gps.hdop        = fields[8] ? (float)atof(fields[8]) : 99.9f;

    if (gps.fix_quality > 0)
    {
        double lat = NMEA_Coord(fields[2]);
        if (fields[3] && fields[3][0] == 'S') lat = -lat;
        gps.latitude = lat;

        double lon = NMEA_Coord(fields[4]);
        if (fields[5] && fields[5][0] == 'W') lon = -lon;
        gps.longitude = lon;

        gps.altitude_m = fields[9] ? (float)atof(fields[9]) : 0.0f;
    }

    gps.valid = (gps.fix_quality > 0);
}

/* Internal: RMC parser
 *
 *  $xxRMC,hhmmss.ss,A,Lat,N,Lon,E,Speed,Course,DDMMYY,Mag,MagDir*cs
 *   0=type  1=time  2=status(A/V)  3=lat  4=N/S  5=lon  6=E/W
 *   7=speed(knots)  8=course  9=date
 */

static void Parse_RMC(char *s)
{
    char *cur = s;
    char *fields[12];
    int n = 0;

    while (n < 12)
    {
        fields[n++] = Next_Field(&cur);
        if (!cur) break;
    }
    if (n < 9) return;

    if (!fields[2] || fields[2][0] != 'A') return;   /* 'V' = void/no fix */

    /* Speed: knots to m/s */
    gps.speed_mps  = fields[7] ? (float)(atof(fields[7]) * 0.51444) : 0.0f;
    gps.course_deg = fields[8] ? (float)atof(fields[8]) : 0.0f;

    /* Position (RMC also carries lat/lon; use as cross-check / fallback) */
    double lat = NMEA_Coord(fields[3]);
    if (fields[4] && fields[4][0] == 'S') lat = -lat;

    double lon = NMEA_Coord(fields[5]);
    if (fields[6] && fields[6][0] == 'W') lon = -lon;

    /* Only update position from RMC if GGA hasn't already provided a fix */
    if (!gps.valid && lat != 0.0 && lon != 0.0)
    {
        gps.latitude  = lat;
        gps.longitude = lon;
        gps.valid     = true;
    }
}

/* Helpers */

/**
 * @brief  Convert NMEA dddmm.mmmm coordinate to decimal degrees.
 */
static double NMEA_Coord(const char *field)
{
    if (!field || field[0] == '\0') return 0.0;

    double raw = atof(field);
    int    deg = (int)(raw / 100.0);
    double min = raw - (deg * 100.0);
    return deg + min / 60.0;
}

/**
 * @brief  Validate XOR checksum.  sentence must include leading '$'.
 *         Returns 1 if valid, 0 otherwise.
 */
static uint8_t NMEA_Checksum_Valid(const char *sentence)
{
    const char *p   = sentence + 1;   /* skip '$' */
    const char *star = strchr(p, '*');
    if (!star || strlen(star) < 3) return 0;

    uint8_t calc = 0;
    while (p != star) calc ^= (uint8_t)*p++;

    uint8_t given = (uint8_t)strtol(star + 1, NULL, 16);
    return (calc == given) ? 1 : 0;
}

/**
 * @brief  Tokenise comma-separated NMEA string in-place.
 *         Returns pointer to current field; advances *cursor to next field.
 */
static char *Next_Field(char **cursor)
{
    if (!cursor || !*cursor) return NULL;

    char *start = *cursor;
    char *comma = strchr(start, ',');

    if (comma)
    {
        *comma  = '\0';
        *cursor = comma + 1;
    }
    else
    {
        *cursor = NULL;
    }

    return start;
}
