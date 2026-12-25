/* Brings up I2C1 to the LTC4162-L, connects the battery through the LTC4367 protection IC (PD1 low), and configures the charger with conservative settings but CHARGING SUSPENDED BY DEFAULT */
#ifndef PMB_CHARGER_H
#define PMB_CHARGER_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    bool     present;            /* LTC4162 ACKed on I2C */
    bool     charging_allowed;   /* suspend bit clear (GUI enabled) */
    bool     vin_good;           /* input (VGSE) sufficient to charge */
    bool     charging;           /* actively in a charge state */
    int16_t  i_chg_ma;           /* IBAT charge current, mA (+ = into battery) */
    uint16_t v_bat_mv;           /* battery voltage (charger telemetry), mV */
    uint16_t v_in_mv;            /* input (VGSE) voltage, mV */
    int16_t  die_temp_cc;        /* LTC4162 die temperature, centi-degC */
    uint8_t  cells;              /* configured cell count */
    uint8_t  state_code;         /* compacted charger_state */
    uint8_t  status_code;        /* compacted charge_status */
} pmb_charger_tlm_t;

/* Safe to call at boot; never starts charging */
void pmb_charger_init(void);

/* Re-detect the LTC4162 (so it is found if VGSE is connected after boot) and refresh diagnostic registers */
void pmb_charger_poll(void);

bool pmb_charger_present(void);

/* Allow (true) or suspend (false) battery charging */
bool pmb_charger_set_charging(bool allow);

/* Set the charge-current / charge-voltage DAC codes (0..31) */
bool pmb_charger_set_levels(uint8_t i_setting, uint8_t v_setting);

bool pmb_charger_read(pmb_charger_tlm_t *out);

#endif /* PMB_CHARGER_H */
