/* PMB (Power Management Board) */
#include "main.h"
#include "board.h"
#include "rt_proto.h"
#include "can_link.h"
#include "pmb_adc.h"
#include "thermistor.h"
#include "leds.h"
#include "sysact.h"
#include "charger.h"
#include "stm32g0xx_hal.h"
#include <string.h>

void SystemClock_Config(void);

/* SWD-observable liveness/state markers (volatile so they survive -O2). */
volatile uint32_t g_loop_count = 0;
volatile uint32_t g_tlm_count  = 0;
volatile uint32_t g_adc_scans  = 0;
volatile uint8_t  g_buck_on    = 0;
volatile uint8_t  g_boost_on   = 0;
volatile uint8_t  g_charger    = 0;
volatile uint16_t g_v_8v4_mv   = 0;
volatile uint16_t g_v_24v0_mv  = 0;
volatile uint16_t g_i_8v4_ma   = 0;
volatile uint16_t g_i_24v0_ma  = 0;
volatile int16_t  g_t_amb_cc   = 0;
volatile uint16_t g_raw[ADC_N_CH];   /* DIAG: averaged raw per channel (incl VREFINT) */
volatile uint32_t g_vdda_mv    = 0;  /* DIAG: VDDA recovered from VREFINT */

#define SETTLE_OFF_MS   50u
#define STAGGER_MS      10u
#define TLM_PERIOD_MS  100u    /* 10 Hz telemetry from 100 ms averages */

static uint8_t s_seq;
static uint8_t next_seq(void) { return ++s_seq; }

static void en_pins_init_off(void)
{
    EN_GPIO_CLK_ENABLE();
    HAL_GPIO_WritePin(EN_GPIO_PORT, EN_BUCK_PIN | EN_BOOST_PIN, EN_INACTIVE_LEVEL);
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin  = EN_BUCK_PIN | EN_BOOST_PIN;
    HAL_GPIO_Init(EN_GPIO_PORT, &g);
}

static void pg_inputs_init(void)
{
    PG_GPIO_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_NOPULL;
    g.Pin  = PG_3V3_PIN | PG_8V4_PIN | PG_24V0_PIN;
    HAL_GPIO_Init(PG_GPIO_PORT, &g);
}

static void can_stby_active(void)
{
    /* Drive the MCP2562FD STBY low = transceiver active (normal mode). */
    CAN_STBY_CLK_ENABLE();
    HAL_GPIO_WritePin(CAN_STBY_PORT, CAN_STBY_PIN, GPIO_PIN_RESET);
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin  = CAN_STBY_PIN;
    HAL_GPIO_Init(CAN_STBY_PORT, &g);
}

static uint16_t rail_mv(uint16_t raw, uint32_t vdda_mv)
{
    uint32_t v = (uint32_t)raw * vdda_mv / ADC_FULLSCALE;   /* ADC node mV */
    return (uint16_t)(v * VMON_DIV_MUL);                    /* * 11 */
}
static uint16_t shunt_ma(uint16_t raw, uint32_t vdda_mv)
{
    uint32_t vsns_mv = (uint32_t)raw * vdda_mv / ADC_FULLSCALE;
    /* I(mA) = Vsns(mV) * 1000 / (Rshunt_mOhm * Gain) = Vsns_mV * 10 here. */
    return (uint16_t)(vsns_mv * 1000u / (ISNS_SHUNT_MILLIOHM * ISNS_INA_GAIN));
}

static void send_announce(void)
{
    rt_announce_t a = {
        .board_kind = RT_BOARD_PMB, .board_id = 0,
        .num_channels = 0, .num_sensors = 10,
        .fw_version = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
        .caps_mask = 0, .reserved = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_DISCOVERY_ANNOUNCE, RT_BOARD_PMB, 0, 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&a, sizeof(a));
}

static void send_heartbeat(void)
{
    rt_heartbeat_t hb = {
        .uptime_ms = HAL_GetTick(),
        .fw_version = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
        .board_id = 0, .flags = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_HEARTBEAT, RT_BOARD_PMB, 0, 0, 0, next_seq());
    can_link_send(id, (uint8_t *)&hb, sizeof(hb));
}

/* LTC4162 charge telemetry (RT_MSG_PMB_CHARGER) */
static void send_charger(void)
{
    pmb_charger_poll();          /* re-detect (VGSE may arrive after boot) + diag */
    pmb_charger_tlm_t t;
    pmb_charger_read(&t);
    g_charger = t.present ? 1u : 0u;

    uint8_t flags = 0;
    if (t.present)          flags |= RT_CHG_FLAG_PRESENT;
    if (t.charging_allowed) flags |= RT_CHG_FLAG_ENABLED;
    if (t.vin_good)         flags |= RT_CHG_FLAG_VIN_GOOD;
    if (t.charging)         flags |= RT_CHG_FLAG_CHARGING;

    rt_pmb_charger_t c = {
        .i_chg_ma = t.i_chg_ma, .v_bat_mv = t.v_bat_mv,
        .flags = flags, .state = t.state_code, .status = t.status_code, .cells = t.cells,
    };
    can_link_send(rt_can_id_pack(RT_MSG_PMB_CHARGER, RT_BOARD_PMB, 0, 0, 0, next_seq()),
                  (uint8_t *)&c, sizeof(c));
}

static void handle_can_rx(void)
{
    uint32_t id; uint8_t data[8]; uint8_t len;
    while (can_link_recv(&id, data, &len)) {
        rt_can_id_t f = rt_can_id_unpack(id);
        if (f.msg == RT_MSG_DISCOVERY_REQ) send_announce();
        /* GS to PMB: optionally set charge current/voltage, then allow/suspend charging (default is suspended) */
        else if (f.msg == RT_MSG_PMB_CHG_EN && f.kind == RT_BOARD_PMB && len >= 1) {
            if (len >= 3) pmb_charger_set_levels(data[1], data[2]);
            pmb_charger_set_charging(data[0] != 0);
        }
    }
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();

    /* Converters: hold off, settle, then stage 8V4 buck to 24V0 boost. */
    en_pins_init_off();
    HAL_Delay(SETTLE_OFF_MS);
    HAL_GPIO_WritePin(EN_GPIO_PORT, EN_BUCK_PIN, EN_ACTIVE_LEVEL);  g_buck_on = 1;
    HAL_Delay(STAGGER_MS);
    HAL_GPIO_WritePin(EN_GPIO_PORT, EN_BOOST_PIN, EN_ACTIVE_LEVEL); g_boost_on = 1;

    pg_inputs_init();
    pmb_leds_init();
    sysact_init();
    can_stby_active();
    can_link_init();
    pmb_adc_init();
    pmb_charger_init();
    g_charger = pmb_charger_present() ? 1u : 0u;

    send_announce();

    uint32_t t_tlm = 0, t_hb = 0, t_chg = 0;

    for (;;) {
        handle_can_rx();

        uint32_t now = HAL_GetTick();
        sysact_update(now);   /* breathing activity LED (self-throttled) */

        if ((now - t_tlm) >= TLM_PERIOD_MS) {
            t_tlm = now;
            uint16_t a[ADC_N_CH];
            uint32_t scans = pmb_adc_get_avg(a);
            g_adc_scans = scans;
            for (int i = 0; i < ADC_N_CH; i++) g_raw[i] = a[i];   /* DIAG */
            if (scans > 0) {
                uint32_t vdda_mv = __HAL_ADC_CALC_VREFANALOG_VOLTAGE(a[ADC_IX_VREFINT], ADC_RESOLUTION_12B);
                if (vdda_mv < 2500u || vdda_mv > 3800u) vdda_mv = 3300u;  /* sanity fallback */
                g_vdda_mv = vdda_mv;   /* DIAG */

                uint16_t v_8v4  = rail_mv(a[ADC_IX_8V4],   vdda_mv);
                uint16_t v_24v0 = rail_mv(a[ADC_IX_24V0],  vdda_mv);
                uint16_t v_main = rail_mv(a[ADC_IX_V_MAIN], vdda_mv);
                uint16_t v_batt = rail_mv(a[ADC_IX_V_BATT], vdda_mv);
                uint16_t v_gse  = rail_mv(a[ADC_IX_V_GSE],  vdda_mv);
                uint16_t i_8v4  = shunt_ma(a[ADC_IX_I_8V4],  vdda_mv);
                uint16_t i_24v0 = shunt_ma(a[ADC_IX_I_24V0], vdda_mv);
                int16_t  t_amb  = thermistor_raw_to_cc(a[ADC_IX_T_AMB]);
                int16_t  t_buck = thermistor_raw_to_cc(a[ADC_IX_T_BUCK]);
                int16_t  t_boost= thermistor_raw_to_cc(a[ADC_IX_T_BOOST]);

                g_v_8v4_mv=v_8v4; g_v_24v0_mv=v_24v0; g_i_8v4_ma=i_8v4; g_i_24v0_ma=i_24v0; g_t_amb_cc=t_amb;

                uint8_t flags = 0;
                if (g_buck_on)  flags |= RT_PMB_FLAG_BUCK_ON;
                if (g_boost_on) flags |= RT_PMB_FLAG_BOOST_ON;
                if (HAL_GPIO_ReadPin(PG_GPIO_PORT, PG_3V3_PIN))  flags |= RT_PMB_FLAG_PG_3V3;
                if (HAL_GPIO_ReadPin(PG_GPIO_PORT, PG_8V4_PIN))  flags |= RT_PMB_FLAG_PG_8V4;
                if (HAL_GPIO_ReadPin(PG_GPIO_PORT, PG_24V0_PIN)) flags |= RT_PMB_FLAG_PG_24V0;
                if (g_charger) flags |= RT_PMB_FLAG_CHARGER;
                if (v_gse < 4000u && v_batt > 5000u && v_main > 5000u)
                    flags |= RT_PMB_FLAG_BATT_SRC;

                rt_pmb_pwr_t pwr = { v_8v4, i_8v4, v_24v0, i_24v0 };
                can_link_send(rt_can_id_pack(RT_MSG_PMB_PWR, RT_BOARD_PMB, 0, 0, 0, next_seq()),
                              (uint8_t *)&pwr, sizeof(pwr));

                rt_pmb_vmon_t vmon = { v_main, v_batt, v_gse, flags, 0 };
                can_link_send(rt_can_id_pack(RT_MSG_PMB_VMON, RT_BOARD_PMB, 0, 0, 0, next_seq()),
                              (uint8_t *)&vmon, sizeof(vmon));

                rt_pmb_temp_t tmp = { t_amb, t_buck, t_boost, 0 };
                can_link_send(rt_can_id_pack(RT_MSG_PMB_TEMP, RT_BOARD_PMB, 0, 0, 0, next_seq()),
                              (uint8_t *)&tmp, sizeof(tmp));
                g_tlm_count++;

                uint32_t power_mw = (uint32_t)v_8v4 * i_8v4 / 1000u
                                  + (uint32_t)v_24v0 * i_24v0 / 1000u;
                int16_t tmax = THERM_INVALID_CC;
                if (t_amb   != THERM_INVALID_CC && (tmax == THERM_INVALID_CC || t_amb   > tmax)) tmax = t_amb;
                if (t_buck  != THERM_INVALID_CC && (tmax == THERM_INVALID_CC || t_buck  > tmax)) tmax = t_buck;
                if (t_boost != THERM_INVALID_CC && (tmax == THERM_INVALID_CC || t_boost > tmax)) tmax = t_boost;
                pmb_leds_update(power_mw, tmax, v_batt);
            }
        }

        if ((now - t_chg) >= 500u) { t_chg = now; send_charger(); }   /* 2 Hz charger telemetry */

        if ((now - t_hb) >= 1000u) { t_hb = now; send_heartbeat(); }

        g_loop_count++;
    }
}

void Error_Handler(void)
{
    /* Park, but DO NOT cut the converters: on a power board, dropping the avionics rails on a firmware fault is worse than holding the last state */
    __disable_irq();
    for (;;) {
        for (volatile uint32_t i = 0; i < 200000u; ++i) { __NOP(); }
    }
}
