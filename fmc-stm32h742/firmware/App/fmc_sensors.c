#include "fmc_sensors.h"
#include "main.h"
#include "board.h"
#include "rt_proto.h"
#include "rt_time.h"
#include "egse_uart.h"
#include "sensors_periph.h"
#include "gnss_uart.h"
#include "fmc_temp.h"
#include "rfd_uart.h"
#include "sd/sd_log.h"

#include "sensors/sensors_defs.h"
#include "sensors/accel.h"
#include "sensors/baro.h"
#include "sensors/imu.h"
#include "sensors/mag.h"
#include "sensors/gps.h"

#include <string.h>

/* Sample cadences (ms) */
#define IMU_PERIOD_MS    20   /* 50 Hz: IMU accel+gyro, high-g accel, mag */
#define BARO_PERIOD_MS  200   /* 5 Hz  */
#define GPS_PERIOD_MS  1000   /* 1 Hz  */
#define DIAG_PERIOD_MS 1000   /* 1 Hz sensor-health beacon (RT_MSG_DEBUG_LOG) */
#define TEMP_PERIOD_MS 1000   /* 1 Hz board thermistor temps */
#define SD_PERIOD_MS   1000   /* 1 Hz SD-card logger status */
#define RFD_PERIOD_MS  1000   /* 1 Hz RFD900x radio status */

static uint8_t s_present;
static uint8_t s_seq;

static uint16_t baro_probe_c1(void);   /* defined below; used for presence gating */

static uint8_t next_seq(void) { return ++s_seq; }

void fmc_downlink(uint32_t can_id, const uint8_t *data, uint8_t len)
{
    egse_frame_send(can_id, data, len);
    rfd_mirror_frame(can_id, data, len);
    sd_log_frame(can_id, data, len);
}

static void send_fmc(uint8_t msg, uint8_t channel, const void *payload, uint8_t len)
{
    uint32_t id = rt_can_id_pack((rt_msg_t)msg, RT_BOARD_FMC, 0, channel, 0, next_seq());
    fmc_downlink(id, (const uint8_t *)payload, len);
}

uint8_t fmc_sensors_init(void)
{
    sensors_periph_init();          /* SPI4 + chip selects + buzzer TIM4 */
    gnss_uart_init();               /* USART3 + RX DMA + GPS reset release */
    fmc_temp_init();                /* ADC1: board thermistors (PC4, PB1) */
    rfd_uart_init();                /* USART1 + RFD900x load switch (PA15) */
    sd_log_init();                  /* SPI3 SD card + mount + open session log */

    s_present = 0;

    /* LSM6DSOX 6-axis IMU. */
    if (IMU_Init() == 0) s_present |= FMC_SENS_IMU;

    /* ADXL375 high-g accel */
    if (Accel_Init() == 0) s_present |= FMC_SENS_ACCEL;

    /* The MS5611 has no WHO_AM_I, so confirm presence via a sane PROM C1 (a missing sensor reads 0x0000 or 0xFFFF) to avoid streaming bogus pressure */
    if (Baro_Init() == 0) {
        Baro_Configure(MS5611_OSR_2048);
        uint16_t c1 = baro_probe_c1();
        if (c1 != 0x0000 && c1 != 0xFFFF) s_present |= FMC_SENS_BARO;
    }

    /* MMC5983MA magnetometer. */
    Mag_SW_Reset();
    if (Mag_Init() == 0) s_present |= FMC_SENS_MAG;

    /* u-blox NEO-M9N over USART3 DMA */
    if (GPS_Init() == GPS_OK) s_present |= FMC_SENS_GPS;

    return s_present;
}

static void emit_inertial(void)
{
    /* One acquisition timestamp for this sampling pass, on the FMC global clock (the same timeline the EPB telemetry uses) */
    uint16_t t_ms = (uint16_t)(rt_time_global_us() / 1000U);

    if (s_present & FMC_SENS_IMU) {
        vector_t a, g;
        if (IMU_Read(&a, &g) == 0) {
            rt_fmc_vec3_t av = { (int16_t)a.x, (int16_t)a.y, (int16_t)a.z, t_ms };
            rt_fmc_vec3_t gv = { (int16_t)g.x, (int16_t)g.y, (int16_t)g.z, t_ms };
            send_fmc(RT_MSG_FMC_IMU_ACCEL, 0, &av, sizeof(av));
            send_fmc(RT_MSG_FMC_IMU_GYRO,  1, &gv, sizeof(gv));
        }
    }
    if (s_present & FMC_SENS_ACCEL) {
        vector_t a;
        if (Accel_Read(&a) == 0) {
            /* driver returns g; ship centi-g so it fits int16 over the +/-200g FS */
            rt_fmc_vec3_t v = { (int16_t)(a.x * 100.0f),
                                (int16_t)(a.y * 100.0f),
                                (int16_t)(a.z * 100.0f), t_ms };
            send_fmc(RT_MSG_FMC_ACCEL_HG, 0, &v, sizeof(v));
        }
    }
    if (s_present & FMC_SENS_MAG) {
        vector_t m;
        if (Mag_Read(&m) == 0) {
            rt_fmc_vec3_t v = { (int16_t)m.x, (int16_t)m.y, (int16_t)m.z, t_ms };  /* milligauss */
            send_fmc(RT_MSG_FMC_MAG, 0, &v, sizeof(v));
        }
    }
}

static void emit_baro(void)
{
    if (!(s_present & FMC_SENS_BARO)) return;
    baro_data_t b;
    if (Baro_Read(&b) == 0) {
        rt_fmc_baro_t p = {
            .pressure_pa = (int32_t)(b.pressure * 100.0f),  /* mbar to Pa */
            .temp_cc     = (int16_t)(b.temp * 100.0f),      /* degC to centi-degC */
        };
        send_fmc(RT_MSG_FMC_BARO, 0, &p, sizeof(p));
    }
}

/* Single-register read over the shared bus in a given SPI mode (full-duplex), for the health beacon */
static uint8_t spi_probe_id(GPIO_TypeDef *cs_port, uint16_t cs_pin, uint8_t reg,
                            uint32_t cpol, uint32_t cpha)
{
    sensors_spi_set_mode(cpol, cpha);
    uint8_t tx[2] = { (uint8_t)(reg | 0x80), 0xFF };
    uint8_t rx[2] = { 0, 0 };
    HAL_GPIO_WritePin(cs_port, cs_pin, GPIO_PIN_RESET);
    HAL_SPI_TransmitReceive(&hspi4, tx, rx, 2, 100);
    HAL_GPIO_WritePin(cs_port, cs_pin, GPIO_PIN_SET);
    return rx[1];
}

/* MS5611 has no ID register; read PROM coefficient C1 (cmd 0xA2) instead */
static uint16_t baro_probe_c1(void)
{
    uint8_t tx[3] = { 0xA2, 0, 0 };
    uint8_t rx[3] = { 0, 0, 0 };
    BAROM_CS_LOW();
    HAL_SPI_TransmitReceive(&hspi4, tx, rx, 3, 100);
    BAROM_CS_HIGH();
    return (uint16_t)((rx[1] << 8) | rx[2]);
}

/* Sensor-health beacon */
static void emit_health(void)
{
    rt_fmc_health_t h = {
        .imu_id       = spi_probe_id(IMU_CS_GPIO_Port,   IMU_CS_Pin,   0x0F, SPI_POLARITY_LOW,  SPI_PHASE_1EDGE),
        .accel_id     = spi_probe_id(ACCEL_CS_GPIO_Port, ACCEL_CS_Pin, 0x00, SPI_POLARITY_HIGH, SPI_PHASE_2EDGE),
        .mag_id       = spi_probe_id(MAG_CS_GPIO_Port,   MAG_CS_Pin,   0x2F, SPI_POLARITY_LOW,  SPI_PHASE_1EDGE),
        .present_mask = s_present,
        .baro_c1      = baro_probe_c1(),
        .gps_fix      = gps.fix_quality,
        .gps_sats     = gps.satellites,
    };
    send_fmc(RT_MSG_FMC_HEALTH, 0, &h, sizeof(h));
}

static void emit_temps(void)
{
    int16_t t_h7, t_pwr;
    fmc_temp_read(&t_h7, &t_pwr);
    rt_fmc_temp_t t = { .temp_h7_cc = t_h7, .temp_pwr_cc = t_pwr, .reserved = 0 };
    send_fmc(RT_MSG_FMC_TEMP, 0, &t, sizeof(t));
}

static void emit_sd_status(void)
{
    rt_fmc_sd_status_t s = {0};
    sd_log_get_status(&s.state, &s.err, &s.free_mb, &s.written_kb);
    send_fmc(RT_MSG_FMC_SD_STATUS, 0, &s, sizeof(s));
}

static void emit_radio_status(void)
{
    rt_fmc_radio_status_t r = {0};
    rfd_get_status(&r.flags, &r.every_n, &r.tx_frames, &r.tx_bytes);
    send_fmc(RT_MSG_FMC_RADIO_STATUS, 0, &r, sizeof(r));
}

static void emit_gps(void)
{
    if (!(s_present & FMC_SENS_GPS)) return;
    rt_fmc_gps_pos_t pos = {
        .lat_1e7 = (int32_t)(gps.latitude  * 1e7),
        .lon_1e7 = (int32_t)(gps.longitude * 1e7),
    };
    rt_fmc_gps_info_t info = {
        .alt_m       = (int16_t)gps.altitude_m,
        .fix_quality = gps.fix_quality,
        .sats        = gps.satellites,
        .hdop_x10    = (uint16_t)(gps.hdop * 10.0f),
        .speed_cms   = (uint16_t)(gps.speed_mps * 100.0f),
    };
    send_fmc(RT_MSG_FMC_GPS_POS,  0, &pos,  sizeof(pos));
    send_fmc(RT_MSG_FMC_GPS_INFO, 0, &info, sizeof(info));
}

void fmc_sensors_task(uint32_t now_ms)
{
    static uint32_t t_imu, t_baro, t_gps, t_diag, t_temp, t_sd, t_rfd;

    if (s_present & FMC_SENS_GPS) GPS_Read();

    sd_log_task(now_ms);

    if ((now_ms - t_imu) >= IMU_PERIOD_MS) { t_imu = now_ms; emit_inertial(); }
    if ((now_ms - t_baro) >= BARO_PERIOD_MS) { t_baro = now_ms; emit_baro(); }
    if ((now_ms - t_gps) >= GPS_PERIOD_MS) { t_gps = now_ms; emit_gps(); }
    if ((now_ms - t_diag) >= DIAG_PERIOD_MS) { t_diag = now_ms; emit_health(); }
    if ((now_ms - t_temp) >= TEMP_PERIOD_MS) { t_temp = now_ms; emit_temps(); }
    if ((now_ms - t_sd) >= SD_PERIOD_MS) { t_sd = now_ms; emit_sd_status(); }
    if ((now_ms - t_rfd) >= RFD_PERIOD_MS) { t_rfd = now_ms; emit_radio_status(); }
}
