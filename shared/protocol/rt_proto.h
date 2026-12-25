/* Gigafloss FAS wire protocol */
#ifndef RT_PROTO_H
#define RT_PROTO_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RT_PROTO_VERSION_MAJOR 0
#define RT_PROTO_VERSION_MINOR 3

typedef enum {
    RT_BOARD_GS  = 0,
    RT_BOARD_FMC = 1,
    RT_BOARD_EPB = 2,
    RT_BOARD_IMC = 3,
    RT_BOARD_RAB = 4,
    RT_BOARD_PMB = 5,
} rt_board_kind_t;

/* Message types. Hex literals are stable wire codes; do not renumber. */
typedef enum {
    RT_MSG_HEARTBEAT           = 0x01,  /* every board, ~1 Hz */
    RT_MSG_DISCOVERY_REQ       = 0x02,  /* GS to broadcast, "announce yourself" */
    RT_MSG_DISCOVERY_ANNOUNCE  = 0x03,  /* per-board response with rt_announce_t */
    RT_MSG_TIME_SYNC           = 0x04,  /* FMC to broadcast, rt_time_sync_t (~1 Hz) */

    RT_MSG_PWM_SET             = 0x10,  /* rt_pwm_set_t */
    RT_MSG_LOAD_SW_SET         = 0x11,  /* rt_load_sw_set_t */
    RT_MSG_ACTUATOR_QUERY      = 0x12,  /* GS asks board for actuator config */
    RT_MSG_ACTUATOR_CONFIG     = 0x13,  /* EPB returns rt_actuator_config_t */
    RT_MSG_ACTUATOR_STATE      = 0x14,  /* EPB echoes current state */
    RT_MSG_ACTUATOR_FAILSAFE   = 0x1F,  /* drop all PWM to safe, load switches off */

    RT_MSG_ADC_BURST           = 0x20,  /* rt_adc_burst_t: 4 packed int16 samples (legacy) */
    RT_MSG_SENSOR_STATUS       = 0x21,  /* per-channel connect / saturation flags */
    RT_MSG_BOARD_STATUS        = 0x22,  /* vmon / isense / temp / fault bits */
    RT_MSG_ADC_SAMPLE          = 0x23,  /* rt_adc_sample_t: one stamped 2-channel sample */

    /* (Codes stay <= 0x3F because MSG_TYPE is a 6-bit field in the CAN ID.) */
    RT_MSG_FMC_IMU_ACCEL       = 0x24,  /* rt_fmc_vec3_t: LSM6DSOX accel, raw int16.  g  = raw * 0.000061 */
    RT_MSG_FMC_IMU_GYRO        = 0x25,  /* rt_fmc_vec3_t: LSM6DSOX gyro,  raw int16.  dps= raw * 0.00875  */
    RT_MSG_FMC_ACCEL_HG        = 0x26,  /* rt_fmc_vec3_t: ADXL375 high-g, centi-g.    g  = raw * 0.01     */
    RT_MSG_FMC_MAG             = 0x27,  /* rt_fmc_vec3_t: MMC5983MA, milligauss.       uT = raw * 0.1      */
    RT_MSG_FMC_BARO            = 0x28,  /* rt_fmc_baro_t: MS5611 pressure + temperature */
    RT_MSG_FMC_GPS_POS         = 0x29,  /* rt_fmc_gps_pos_t: lat/lon */
    RT_MSG_FMC_GPS_INFO        = 0x2A,  /* rt_fmc_gps_info_t: fix/sats/alt/hdop/speed */
    RT_MSG_FMC_HEALTH          = 0x2B,  /* rt_fmc_health_t: per-sensor presence/ID beacon (~1 Hz) */

    /* PMB (power management board) telemetry, PMB to CAN to FMC bridge to GS, ~10 Hz, each value the mean of the previous 100 ms of oversampled ADC */
    RT_MSG_PMB_PWR             = 0x2C,  /* rt_pmb_pwr_t:  regulated 8V4/24V0 rail V+I */
    RT_MSG_PMB_VMON            = 0x2D,  /* rt_pmb_vmon_t: VMAIN/VBATT/VGSE + status flags */
    RT_MSG_PMB_TEMP            = 0x2E,  /* rt_pmb_temp_t: ambient/buck-FET/boost-FET temps */
    RT_MSG_FMC_TEMP            = 0x2F,  /* rt_fmc_temp_t: FMC board NTC temperatures */

    /* Ignition (IMC) and recovery (RAB) */
    RT_MSG_IGN_ARM             = 0x30,  /* GS->EPB: pulse IMC arm line (rt_imc_cmd_t) */
    RT_MSG_IGN_FIRE            = 0x31,
    RT_MSG_IGN_DISARM          = 0x32,  /* GS->EPB: pulse IMC disarm line (rt_imc_cmd_t) */
    RT_MSG_IMC_STATUS          = 0x33,  /* EPB->GS: rt_imc_status_t (~2 Hz + on change) */

    /* FMC peripheral status (FMC to GS over RS-422) and the buzzer-melody downlink (GS to FMC) */
    RT_MSG_FMC_SD_STATUS       = 0x34,  /* rt_fmc_sd_status_t: SD-card logger state */
    RT_MSG_FMC_RADIO_STATUS    = 0x35,  /* rt_fmc_radio_status_t: RFD900x mirror state */
    RT_MSG_FMC_BUZZER          = 0x36,  /* rt_fmc_buzzer_t: GS->FMC melody note stream */

    /* Telemetry PMB to GS; the enable command is GS to PMB (charging is DEFAULT-OFF and only started from the GUI) */
    RT_MSG_PMB_CHARGER         = 0x39,  /* rt_pmb_charger_t: charge current + state */
    RT_MSG_PMB_CHG_EN          = 0x3A,  /* GS->PMB: rt_pmb_chg_en_t (allow/suspend) */

    RT_MSG_RECOVERY_ARM        = 0x37,
    RT_MSG_RECOVERY_DEPLOY     = 0x38,

    RT_MSG_DEBUG_LOG           = 0x3E,  /* ASCII (zero-padded) log line */
    RT_MSG_ACK                 = 0x3F,  /* generic ack/nack */
} rt_msg_t;

#define RT_FLAG_NACK    (1u << 0)
#define RT_FLAG_URGENT  (1u << 1)

static inline uint32_t rt_can_id_pack(rt_msg_t msg,
                                      rt_board_kind_t kind,
                                      uint8_t board_id,
                                      uint8_t channel,
                                      uint8_t flags,
                                      uint8_t seq)
{
    return ((uint32_t)(msg      & 0x3F) << 23)
         | ((uint32_t)(kind     & 0x07) << 20)
         | ((uint32_t)(board_id & 0x07) << 17)
         | ((uint32_t)(channel  & 0x3F) << 11)
         | ((uint32_t)(flags    & 0x07) <<  8)
         | ((uint32_t)(seq      & 0xFF));
}

typedef struct {
    uint8_t msg;
    uint8_t kind;
    uint8_t board_id;
    uint8_t channel;
    uint8_t flags;
    uint8_t seq;
} rt_can_id_t;

static inline rt_can_id_t rt_can_id_unpack(uint32_t id)
{
    rt_can_id_t out;
    out.msg      = (uint8_t)((id >> 23) & 0x3F);
    out.kind     = (uint8_t)((id >> 20) & 0x07);
    out.board_id = (uint8_t)((id >> 17) & 0x07);
    out.channel  = (uint8_t)((id >> 11) & 0x3F);
    out.flags    = (uint8_t)((id >>  8) & 0x07);
    out.seq      = (uint8_t)( id        & 0xFF);
    return out;
}

#define RT_CAP_PWM        (1u << 0)   /* channel can drive PWM */
#define RT_CAP_LOAD_SW    (1u << 1)   /* channel has a load switch */
#define RT_CAP_CURRENT    (1u << 2)   /* channel reports sensed current back */

/* Heartbeat payload. Sent ~1 Hz by every board. */
typedef struct __attribute__((packed)) {
    uint32_t uptime_ms;
    uint16_t fw_version;     /* (major << 8) | minor */
    uint8_t  board_id;       /* 0..7, from ID resistors (FMC = 0) */
    uint8_t  flags;          /* bit0 fault, bit1 safe-mode */
} rt_heartbeat_t;

typedef struct __attribute__((packed)) {
    uint8_t  board_kind;     /* rt_board_kind_t */
    uint8_t  board_id;       /* 0..7 */
    uint8_t  num_channels;   /* number of actuator channels exposed */
    uint8_t  num_sensors;    /* number of analog channels exposed */
    uint16_t fw_version;
    uint8_t  caps_mask;      /* board-level capability summary */
    uint8_t  reserved;
} rt_announce_t;

/* PWM set on one channel */
typedef struct __attribute__((packed)) {
    uint16_t duty_q15;
    uint16_t period_us;
    uint32_t reserved;
} rt_pwm_set_t;

/* hold_ms = 0 means latch on/off, non-zero schedules an automatic switch-off after hold_ms */
typedef struct __attribute__((packed)) {
    uint8_t  enable;
    uint8_t  reserved8;
    uint16_t hold_ms;
    uint32_t reserved32;
} rt_load_sw_set_t;

/* Per-channel actuator config reported by the board */
typedef struct __attribute__((packed)) {
    uint8_t  channel_idx;    /* 0..n-1 */
    uint8_t  caps;           /* RT_CAP_* bits */
    uint8_t  safe_state;     /* 0 = off, 1 = on at safe pulse */
    uint8_t  reserved;
    char     short_name[4];  /* zero-padded ASCII, no terminator required */
} rt_actuator_config_t;

typedef struct __attribute__((packed)) {
    uint8_t  channel_idx;
    uint8_t  load_sw_on;     /* 0 or 1 */
    uint16_t pulse_us;       /* current commanded pulse width */
    uint16_t period_us;
    uint8_t  fault_bits;
    uint8_t  reserved;
} rt_actuator_state_t;

/* Packed ADC sample */
typedef struct __attribute__((packed)) {
    int16_t ch[4];
} rt_adc_burst_t;

/* t_us is a uint32 of microseconds; it wraps every ~71.6 min, which is fine because all consumers use modular differences over short windows */
typedef struct __attribute__((packed)) {
    uint32_t t_us;           /* FMC global microsecond clock at send time */
    uint32_t reserved;
} rt_time_sync_t;

/* One fully-timestamped 2-channel ADC sample */
typedef struct __attribute__((packed)) {
    uint32_t t_us;
    int16_t  ch0;
    int16_t  ch1;
} rt_adc_sample_t;

/* FMC onboard sensors */
typedef struct __attribute__((packed)) {
    int16_t  x;
    int16_t  y;
    int16_t  z;
    uint16_t t_ms;           /* FMC global clock low 16 bits, ms (wraps ~65 s).
                              * Lets the host plot each sample at its true
                              * acquisition time instead of its arrival time, so
                              * a bursty link doesn't make the trace look jagged. */
} rt_fmc_vec3_t;

/* MS5611 barometer */
typedef struct __attribute__((packed)) {
    int32_t pressure_pa;     /* absolute pressure, pascals */
    int16_t temp_cc;         /* temperature, centi-degrees C (degC * 100) */
} rt_fmc_baro_t;

/* GPS position. Lat/lon as fixed-point 1e-7 degrees (the u-blox/NMEA convention), which gives ~1.1 cm resolution and fits two int32 in exactly 8 bytes */
typedef struct __attribute__((packed)) {
    int32_t lat_1e7;         /* latitude  in degrees * 1e7, +N */
    int32_t lon_1e7;         /* longitude in degrees * 1e7, +E */
} rt_fmc_gps_pos_t;

typedef struct __attribute__((packed)) {
    int16_t  alt_m;          /* MSL altitude, metres */
    uint8_t  fix_quality;    /* 0=no fix, 1=GPS, 2=DGPS, 4=RTK fixed, ... */
    uint8_t  sats;           /* satellites used in the solution */
    uint16_t hdop_x10;       /* horizontal dilution of precision * 10 */
    uint16_t speed_cms;      /* ground speed, cm/s */
} rt_fmc_gps_info_t;

/* Sensor-health beacon */
typedef struct __attribute__((packed)) {
    uint8_t  imu_id;         /* LSM6DSOX WHO_AM_I  */
    uint8_t  accel_id;       /* ADXL375 DEVID      */
    uint8_t  mag_id;         /* MMC5983MA prod ID  */
    uint8_t  present_mask;   /* which sensors are streaming (FMC_SENS_* in firmware) */
    uint16_t baro_c1;        /* MS5611 PROM coefficient C1 */
    uint8_t  gps_fix;        /* current GPS fix quality */
    uint8_t  gps_sats;       /* satellites used */
} rt_fmc_health_t;

/* PMB regulated output rails */
typedef struct __attribute__((packed)) {
    uint16_t v_8v4_mv;       /* 8V4 rail voltage, mV */
    uint16_t i_8v4_ma;       /* 8V4 rail current, mA */
    uint16_t v_24v0_mv;      /* 24V0 rail voltage, mV */
    uint16_t i_24v0_ma;      /* 24V0 rail current, mA */
} rt_pmb_pwr_t;

/* PMB input / battery voltages (mV, /11 dividers) plus status flags. */
#define RT_PMB_FLAG_BUCK_ON      (1u << 0)  /* 8V4 buck enable asserted */
#define RT_PMB_FLAG_BOOST_ON     (1u << 1)  /* 24V0 boost enable asserted */
#define RT_PMB_FLAG_PG_3V3       (1u << 2)  /* hardware power-good: 3V3 rail */
#define RT_PMB_FLAG_PG_8V4       (1u << 3)  /* hardware power-good: 8V4 rail */
#define RT_PMB_FLAG_PG_24V0      (1u << 4)  /* hardware power-good: 24V0 rail */
#define RT_PMB_FLAG_CHARGER      (1u << 5)  /* LTC4162 charger ACKed on I2C */
#define RT_PMB_FLAG_BATT_SRC     (1u << 6)  /* running from battery (VMAIN tracks VBATT) */
typedef struct __attribute__((packed)) {
    uint16_t v_main_mv;      /* VMAIN (selected input rail), mV */
    uint16_t v_batt_mv;      /* battery voltage, mV */
    uint16_t v_gse_mv;       /* ground-support-equipment input, mV */
    uint8_t  flags;          /* RT_PMB_FLAG_* */
    uint8_t  reserved;
} rt_pmb_vmon_t;

/* PMB temperatures from NCU18XH103 NTCs (10k, NTC-on-top / 4.7k-bottom), centi-degrees C */
typedef struct __attribute__((packed)) {
    int16_t  temp_amb_cc;        /* ambient */
    int16_t  temp_buck_cc;       /* 8V4 buck FETs */
    int16_t  temp_boost_cc;      /* 24V0 boost FETs */
    uint16_t reserved;
} rt_pmb_temp_t;

/* Charging is DEFAULT-OFF; the GUI must explicitly allow it (RT_MSG_PMB_CHG_EN) */
#define RT_CHG_FLAG_PRESENT  (1u << 0)  /* LTC4162 ACKed on I2C */
#define RT_CHG_FLAG_ENABLED  (1u << 1)  /* charging allowed (suspend bit clear) */
#define RT_CHG_FLAG_VIN_GOOD (1u << 2)  /* input (VGSE) sufficient to charge */
#define RT_CHG_FLAG_CHARGING (1u << 3)  /* actively in a charge state (CC/CV/pre) */
typedef struct __attribute__((packed)) {
    int16_t  i_chg_ma;       /* battery charge current (IBAT), mA, signed */
    uint16_t v_bat_mv;       /* battery voltage (charger telemetry), mV */
    uint8_t  flags;          /* RT_CHG_FLAG_* */
    uint8_t  state;          /* compacted charger_state (see gs decode) */
    uint8_t  status;         /* compacted charge_status */
    uint8_t  cells;          /* configured cell count */
} rt_pmb_charger_t;

/* Default is suspended */
typedef struct __attribute__((packed)) {
    uint8_t  enable;         /* 0 = suspend, 1 = allow */
    uint8_t  i_setting;      /* CHARGE_CURRENT_SETTING 0..31, 0xFF = leave */
    uint8_t  v_setting;      /* VCHARGE_SETTING 0..31, 0xFF = leave */
    uint8_t  reserved[5];
} rt_pmb_chg_en_t;

/* FMC board temperatures from NCU18XH103 NTCs (10k, NTC-on-top to 3V3 / 5.0k-bottom to GND), centi-degrees C */
typedef struct __attribute__((packed)) {
    int16_t  temp_h7_cc;
    int16_t  temp_pwr_cc;
    uint32_t reserved;
} rt_fmc_temp_t;

/* FMC SD-card logger status */
#define RT_SD_STATE_ABSENT    0  /* no card detected */
#define RT_SD_STATE_NO_FS     1  /* card present but no usable filesystem */
#define RT_SD_STATE_MOUNTED   2  /* mounted, ready to log */
#define RT_SD_STATE_LOGGING   3  /* actively appending the CSV log */
#define RT_SD_STATE_ERROR     4  /* fault, see err (FRESULT) */
typedef struct __attribute__((packed)) {
    uint8_t  state;          /* RT_SD_STATE_* */
    uint8_t  err;            /* last FatFs FRESULT, 0 = OK */
    uint16_t free_mb;        /* approximate free space, MB */
    uint32_t written_kb;     /* bytes appended this session / 1024 */
} rt_fmc_sd_status_t;

/* FMC RFD900x telemetry-radio mirror status */
#define RT_RFD_FLAG_POWERED   (1u << 0)  /* load switch (PA15) enabled */
#define RT_RFD_FLAG_ENABLED   (1u << 1)  /* downlink mirroring active */
typedef struct __attribute__((packed)) {
    uint8_t  flags;          /* RT_RFD_FLAG_* */
    uint8_t  every_n;        /* downlink decimation, 1 = every frame */
    uint16_t tx_frames;      /* frames mirrored this session (wraps) */
    uint32_t tx_bytes;       /* bytes mirrored this session */
} rt_fmc_radio_status_t;

/* Buzzer melody command, GS to FMC */
#define RT_BUZZER_OP_BEGIN    0
#define RT_BUZZER_OP_NOTE     1
#define RT_BUZZER_OP_PLAY     2
#define RT_BUZZER_OP_STOP     3
typedef struct __attribute__((packed)) {
    uint8_t  op;             /* RT_BUZZER_OP_* */
    uint8_t  idx;            /* note index (ordering / debug) */
    uint16_t freq_hz;        /* tone frequency, Hz (0 = rest) */
    uint16_t dur_ms;         /* note duration, ms */
    uint16_t reserved;
} rt_fmc_buzzer_t;

/* 0 = latch the line until the opposite command (level mode) */
typedef struct __attribute__((packed)) {
    uint16_t pulse_ms;
    uint8_t  reserved8;
    uint8_t  reserved8b;
    uint32_t reserved32;
} rt_imc_cmd_t;

/* IMC status echoed by the EPB (~2 Hz and on every change) */
typedef struct __attribute__((packed)) {
    uint8_t  armed;
    uint8_t  arm_line;
    uint8_t  disarm_line;
    uint8_t  flags;
    uint32_t reserved;
} rt_imc_status_t;

/* Per-channel sensor status reported a few times per second */
typedef struct __attribute__((packed)) {
    uint8_t  connected_mask;
    uint8_t  saturated_mask;
    uint8_t  error_mask;
    uint8_t  reserved;
    uint32_t reserved32;
} rt_sensor_status_t;

typedef struct __attribute__((packed)) {
    uint16_t vmon_8v4_mv;
    uint16_t vmon_24v_mv;
    uint16_t isense_8v4_ma;
    uint16_t isense_24v_ma;
} rt_board_status_t;

/* Generic ack. nack_code = 0 means OK. */
typedef struct __attribute__((packed)) {
    uint8_t  acked_msg;
    uint8_t  acked_seq;
    uint8_t  nack_code;
    uint8_t  reserved;
    uint32_t reserved32;
} rt_ack_t;

/* RS-422 framing between the GS and the FMC */
#define RT_RS422_MAGIC           0xAA
#define RT_RS422_MAX_PAYLOAD     (4 + 8)
#define RT_RS422_FRAME_MAX_BYTES (1 + 2 + RT_RS422_MAX_PAYLOAD + 2)

uint16_t rt_crc16(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
#endif /* RT_PROTO_H */
