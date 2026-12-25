/* Responsibilities: - On boot, read the strap-resistor board ID, bring up the actuator block in its safe state, and start the ADC driver */
#include "main.h"
#include "board.h"
#include "board_id.h"
#include "actuator.h"
#include "imc.h"
#include "ads131.h"
#include "epb_adc.h"
#include "can_link.h"
#include "rt_proto.h"
#include "rt_time.h"
#include <string.h>

void SystemClock_Config(void);

#define STATE_PERIOD_MS       250   /* echo actuator state 4 Hz */
#define STATUS_PERIOD_MS      1000  /* sensor connect/sat/err masks 1 Hz */
#define HEARTBEAT_PERIOD_MS   1000
#define IMC_PERIOD_MS         500   /* IMC status heartbeat ~2 Hz */
#define PWRMON_PERIOD_MS      100   /* bus V+I monitor 10 Hz, each a 100 ms mean */

static uint8_t s_seq;

static uint8_t next_seq(void) { return s_seq++; }

static void send_announce(void)
{
    rt_announce_t a = {
        .board_kind   = RT_BOARD_EPB,
        .board_id     = board_id_get(),
        .num_channels = 2,
        .num_sensors  = 4,
        .fw_version   = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
        .caps_mask    = RT_CAP_PWM | RT_CAP_LOAD_SW | RT_CAP_CURRENT,
        .reserved     = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_DISCOVERY_ANNOUNCE, RT_BOARD_EPB,
                                 board_id_get(), 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&a, sizeof(a));
}

static void send_actuator_config(uint8_t channel)
{
    rt_actuator_config_t cfg = {
        .channel_idx = channel,
        .caps        = RT_CAP_PWM | RT_CAP_LOAD_SW | RT_CAP_CURRENT,
        .safe_state  = 0,
        .reserved    = 0,
    };
    /* Short names embedded so the GS can show something useful before any user configuration is loaded */
    const char *name = (channel == 0) ? "CH_A" : "CH_B";
    memcpy(cfg.short_name, name, 4);

    uint32_t id = rt_can_id_pack(RT_MSG_ACTUATOR_CONFIG, RT_BOARD_EPB,
                                 board_id_get(), channel, 0, next_seq());
    can_link_send(id, (uint8_t *)&cfg, sizeof(cfg));
}

static void send_actuator_state(uint8_t channel)
{
    uint16_t pulse, period;
    uint8_t  enable;
    actuator_get_state(channel, &pulse, &period, &enable);

    rt_actuator_state_t st = {
        .channel_idx = channel,
        .load_sw_on  = enable,
        .pulse_us    = pulse,
        .period_us   = period,
        .fault_bits  = 0,
        .reserved    = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_ACTUATOR_STATE, RT_BOARD_EPB,
                                 board_id_get(), channel, 0, next_seq());
    can_link_send(id, (uint8_t *)&st, sizeof(st));
}

static void send_heartbeat(uint32_t now)
{
    rt_heartbeat_t hb = {
        .uptime_ms  = now,
        .fw_version = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
        .board_id   = board_id_get(),
        .flags      = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_HEARTBEAT, RT_BOARD_EPB,
                                 board_id_get(), 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&hb, sizeof(hb));
}

/* Latest sensor masks, refreshed on every sample, published at 1 Hz. */
static uint8_t s_conn_mask, s_sat_mask, s_err_mask;

/* Stream one fully-timestamped 2-channel sample */
static void send_adc_sample(uint32_t t_us)
{
    ads131_sample_t s;
    if (!ads131_try_read(&s)) return;

    int32_t v0 = s.raw[0] >> 8;
    int32_t v1 = s.raw[1] >> 8;
    if (v0 >  32767) v0 =  32767; else if (v0 < -32768) v0 = -32768;
    if (v1 >  32767) v1 =  32767; else if (v1 < -32768) v1 = -32768;

    rt_adc_sample_t smp = { .t_us = t_us, .ch0 = (int16_t)v0, .ch1 = (int16_t)v1 };
    uint32_t id = rt_can_id_pack(RT_MSG_ADC_SAMPLE, RT_BOARD_EPB,
                                 board_id_get(), 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&smp, sizeof(smp));

    s_conn_mask = s.connected_mask;
    s_sat_mask  = s.saturated_mask;
    s_err_mask  = s.error_mask;
}

static void send_sensor_status(void)
{
    rt_sensor_status_t st = {
        .connected_mask = s_conn_mask,
        .saturated_mask = s_sat_mask,
        .error_mask     = s_err_mask,
        .reserved       = 0,
        .reserved32     = 0,
    };
    uint32_t sid = rt_can_id_pack(RT_MSG_SENSOR_STATUS, RT_BOARD_EPB,
                                  board_id_get(), 0, 0, next_seq());
    can_link_send(sid, (uint8_t *)&st, sizeof(st));
}

/* Bus-current + rail-voltage monitor (RT_MSG_BOARD_STATUS, 10 Hz) */
static void send_board_status(void)
{
    uint16_t avg[EPB_ADC_N_CH];
    if (epb_adc_get_avg(avg) == 0) return;   /* no scans captured yet */

    uint32_t vdda_mv = __HAL_ADC_CALC_VREFANALOG_VOLTAGE(avg[EPB_ADC_IX_VREFINT],
                                                         ADC_RESOLUTION_12B);
    if (vdda_mv < 2500u || vdda_mv > 3800u) vdda_mv = 3300u;   /* sanity fallback */

    /* Per-channel ADC node voltage in mV: Vadc_mv = raw * VDDA / 4095. */
    uint32_t v8_mv  = (uint32_t)avg[EPB_ADC_IX_V_8V4]  * vdda_mv / EPB_ADC_FULLSCALE;
    uint32_t v24_mv = (uint32_t)avg[EPB_ADC_IX_V_24V0] * vdda_mv / EPB_ADC_FULLSCALE;
    uint32_t i8_mv  = (uint32_t)avg[EPB_ADC_IX_I_8V4]  * vdda_mv / EPB_ADC_FULLSCALE;
    uint32_t i24_mv = (uint32_t)avg[EPB_ADC_IX_I_24V0] * vdda_mv / EPB_ADC_FULLSCALE;

    uint32_t i_div  = (uint32_t)EPB_ISNS_SHUNT_MILLIOHM * EPB_ISNS_INA_GAIN;  /* 200 */
    uint32_t rail8  = v8_mv  * EPB_VMON_DIV_MUL;
    uint32_t rail24 = v24_mv * EPB_VMON_DIV_MUL;
    uint32_t ima8   = i8_mv  * 1000u / i_div;   /* mA = Vadc_mv * 1000 / (mOhm*gain) */
    uint32_t ima24  = i24_mv * 1000u / i_div;

    rt_board_status_t st = {
        .vmon_8v4_mv   = (rail8  > 0xFFFFu) ? 0xFFFFu : (uint16_t)rail8,
        .vmon_24v_mv   = (rail24 > 0xFFFFu) ? 0xFFFFu : (uint16_t)rail24,
        .isense_8v4_ma = (ima8   > 0xFFFFu) ? 0xFFFFu : (uint16_t)ima8,
        .isense_24v_ma = (ima24  > 0xFFFFu) ? 0xFFFFu : (uint16_t)ima24,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_BOARD_STATUS, RT_BOARD_EPB,
                                 board_id_get(), 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&st, sizeof(st));
}

static void send_imc_status(void)
{
    uint8_t armed, arm_line, disarm_line;
    imc_get_state(&armed, &arm_line, &disarm_line);

    rt_imc_status_t st = {
        .armed       = armed,
        .arm_line    = arm_line,
        .disarm_line = disarm_line,
        .flags       = 0,
        .reserved    = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_IMC_STATUS, RT_BOARD_EPB,
                                 board_id_get(), 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&st, sizeof(st));
}

static void handle_can_command(uint32_t id, const uint8_t *data, uint8_t len,
                               uint32_t local_us)
{
    rt_can_id_t f = rt_can_id_unpack(id);

    if (f.msg == RT_MSG_DISCOVERY_REQ) {
        send_announce();
        return;
    }
    if (f.msg == RT_MSG_TIME_SYNC) {
        if (len >= sizeof(rt_time_sync_t)) {
            rt_time_sync_t ts;
            memcpy(&ts, data, sizeof(ts));
            rt_time_apply_sync(ts.t_us, local_us);
        }
        return;
    }

    if (f.kind == RT_BOARD_EPB && f.board_id != board_id_get()) return;

    switch (f.msg) {
    case RT_MSG_PWM_SET:
        if (len >= sizeof(rt_pwm_set_t)) {
            rt_pwm_set_t p; memcpy(&p, data, sizeof(p));
            actuator_pwm_set(f.channel, p.duty_q15, p.period_us);
            send_actuator_state(f.channel);
        }
        break;
    case RT_MSG_LOAD_SW_SET:
        if (len >= sizeof(rt_load_sw_set_t)) {
            rt_load_sw_set_t s; memcpy(&s, data, sizeof(s));
            actuator_load_sw_set(f.channel, s.enable);
            send_actuator_state(f.channel);
        }
        break;
    case RT_MSG_ACTUATOR_QUERY:
        send_actuator_config(f.channel);
        send_actuator_state(f.channel);
        break;
    case RT_MSG_ACTUATOR_FAILSAFE:
        actuator_failsafe();
        send_actuator_state(0);
        send_actuator_state(1);
        break;
    case RT_MSG_IGN_ARM: {
        uint16_t pulse_ms = IMC_PULSE_MS_DEFAULT;
        if (len >= sizeof(rt_imc_cmd_t)) {
            rt_imc_cmd_t cmd; memcpy(&cmd, data, sizeof(cmd));
            pulse_ms = cmd.pulse_ms;
        }
        imc_arm(pulse_ms);
        send_imc_status();
        break;
    }
    case RT_MSG_IGN_DISARM: {
        uint16_t pulse_ms = IMC_PULSE_MS_DEFAULT;
        if (len >= sizeof(rt_imc_cmd_t)) {
            rt_imc_cmd_t cmd; memcpy(&cmd, data, sizeof(cmd));
            pulse_ms = cmd.pulse_ms;
        }
        imc_disarm(pulse_ms);
        send_imc_status();
        break;
    }
    default:
        break;
    }
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    rt_time_init();          /* free-running 1 MHz global clock (TIM2) */

    board_id_init();
    actuator_init();
    imc_init();
    ads131_init();
    epb_adc_init();          /* internal ADC: bus current + rail voltage monitors */
    can_link_init();

    /* Visible boot pulse */
    actuator_load_sw_set(0, 1);
    HAL_Delay(50);
    actuator_load_sw_set(0, 0);

    send_announce();

    uint32_t t_state = 0, t_status = 0, t_hb = 0, t_imc = 0, t_pwr = 0;
    uint8_t  state_channel = 0;

    /* IMC on-change tracking */
    static uint8_t last_armed = 0xFF, last_arm_line = 0xFF, last_disarm_line = 0xFF;

    for (;;) {
        /* Drain the CAN RX side */
        uint32_t rid; uint8_t rdata[8]; uint8_t rlen;
        while (can_link_recv(&rid, rdata, &rlen)) {
            uint32_t local_us = rt_time_local_us();
            handle_can_command(rid, rdata, rlen, local_us);
        }

        /* Stream the ADC: one fresh, timestamped sample per DRDY pulse (1 kHz at OSR 4096) */
        if (ads131_data_ready()) {
            uint32_t t_us = rt_time_global_us();
            send_adc_sample(t_us);
        }

        uint32_t now = HAL_GetTick();

        imc_tick(now);

        {
            uint8_t armed, arm_line, disarm_line;
            imc_get_state(&armed, &arm_line, &disarm_line);
            if (armed != last_armed || arm_line != last_arm_line ||
                disarm_line != last_disarm_line) {
                send_imc_status();
                last_armed      = armed;
                last_arm_line   = arm_line;
                last_disarm_line = disarm_line;
                t_imc = now;   /* reset the periodic timer so we don't double-send */
            }
        }

        if ((uint32_t)(now - t_state) >= STATE_PERIOD_MS) {
            t_state = now;
            send_actuator_state(state_channel);
            state_channel = (state_channel + 1) & 1u;
        }

        if ((uint32_t)(now - t_status) >= STATUS_PERIOD_MS) {
            t_status = now;
            send_sensor_status();
        }

        if ((uint32_t)(now - t_hb) >= HEARTBEAT_PERIOD_MS) {
            t_hb = now;
            send_heartbeat(now);
        }

        if ((uint32_t)(now - t_pwr) >= PWRMON_PERIOD_MS) {
            t_pwr = now;
            send_board_status();
        }

        if ((uint32_t)(now - t_imc) >= IMC_PERIOD_MS) {
            t_imc = now;
            send_imc_status();
            imc_get_state(&last_armed, &last_arm_line, &last_disarm_line);
        }
    }
}

void Error_Handler(void)
{
    __disable_irq();
    HAL_GPIO_WritePin(EN1_PORT, EN1_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(EN2_PORT, EN2_PIN, GPIO_PIN_RESET);
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pin  = DEBUG_LED_PIN;
    HAL_GPIO_Init(DEBUG_LED_PORT, &g);
    while (1) {
        HAL_GPIO_TogglePin(DEBUG_LED_PORT, DEBUG_LED_PIN);
        for (volatile uint32_t i = 0; i < 200000; ++i) { __NOP(); }
    }
}
