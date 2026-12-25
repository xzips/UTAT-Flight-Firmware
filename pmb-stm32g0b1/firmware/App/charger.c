/* charger.c: see charger.h. LTC4162-L driver (16-bit little-endian SMBus). */
#include "charger.h"
#include "board.h"
#include "stm32g0xx_hal.h"

/* LTC4162 register map (16-bit little-endian words over SMBus). */
#define REG_CONFIG_BITS        0x14   /* bit5 suspend_charger, bit2 force_telemetry_on */
#define REG_IIN_LIMIT_TARGET   0x15
#define REG_CHARGE_CURRENT     0x1A   /* ICHARGE target DAC (0..31) */
#define REG_VCHARGE_SETTING    0x1B   /* VCHARGE target DAC (0..31) */
#define REG_CHARGER_STATE      0x34   /* one-hot state */
#define REG_CHARGE_STATUS      0x35   /* one-hot status */
#define REG_SYSTEM_STATUS      0x39   /* bit2 = input sufficient (charger powered) */
#define REG_VBAT               0x3A   /* per-cell average, 192.4 uV/LSB */
#define REG_VIN                0x3B   /* 1.649 mV/LSB */
#define REG_VOUT               0x3C   /* 1.653 mV/LSB */
#define REG_IBAT               0x3D   /* signed, 1.466 uV/LSB / Rsnsb */
#define REG_IIN                0x3E   /* signed, 1.466 uV/LSB / Rsnsi */
#define REG_DIE_TEMP           0x3F   /* signed, degC = reg*0.0215 - 264.4 */
#define REG_CHEM_CELLS         0x43   /* bits[3:0] cell count, [11:8] chemistry */
#define REG_ICHARGE_DAC        0x44   /* actual servo charge-current DAC */
#define REG_VCHARGE_DAC        0x45   /* actual servo charge-voltage DAC */
#define REG_IIN_LIMIT_DAC      0x46   /* actual servo input-current-limit DAC */

#define CFG_SUSPEND_CHARGER    (1u << 5)   /* CONFIG_BITS_REG bit 5 (verified live) */
#define CFG_FORCE_TELEMETRY    (1u << 2)   /* bit 2 (Linux ltc4162-l driver) */

#define SYS_STATUS_INTVCC_GOOD (1u << 2)   /* input/charger supply sufficient */

/* Charge defaults applied at init (only take effect once the GUI clears suspend), re-asserted every poll because the LTC4162 otherwise snaps these settings back to their maxima */
#define CHG_ICHARGE_DEFAULT    2u     /* (2+1)/32 * 3.56A ~= 334 mA at RSNSB=10mOhm */
#define CHG_VCHARGE_DEFAULT    31u    /* 4.2 V/cell (full Li-ion) */
#define CHG_IIN_LIMIT_DEFAULT  63u    /* max input-current limit so it never throttles the charge */

#define I2C_TMO_MS             20u

static I2C_HandleTypeDef s_i2c;
static bool    s_present;
static bool    s_allow;          /* mirror of the suspend bit (true = charging allowed) */
static uint8_t s_cells = 4;      /* read from CHEM_CELLS at init */
static uint8_t s_i_setting = CHG_ICHARGE_DEFAULT;  /* desired CHARGE_CURRENT_SETTING */
static uint8_t s_v_setting = CHG_VCHARGE_DEFAULT;  /* desired VCHARGE_SETTING */

/* SWD-observable diagnostics (volatile so they survive -O2). */
volatile uint32_t g_chg_init_rc   = 0xFFu;   /* HAL_I2C_Init result (0 = HAL_OK) */
volatile uint32_t g_chg_probe_rc  = 0xFFu;   /* last IsDeviceReady result at 0x68 */
volatile uint8_t  g_chg_present   = 0;
volatile uint8_t  g_chg_scan_done = 0;
volatile uint8_t  g_chg_scan[16]  = {0};     /* bitmap of 7-bit addrs that ACKed (0x08..0x77) */
volatile uint16_t g_chg_chemcells = 0xFFFFu;
volatile uint16_t g_chg_state_reg = 0xFFFFu;
volatile uint16_t g_chg_config_reg= 0xFFFFu;
volatile uint16_t g_chg_icharge_set = 0xFFFFu;  /* CHARGE_CURRENT_SETTING (0x1A) */
volatile uint16_t g_chg_vcharge_set = 0xFFFFu;  /* VCHARGE_SETTING (0x1B) */
volatile uint16_t g_chg_iin_limit   = 0xFFFFu;  /* IIN_LIMIT_TARGET (0x15) */
volatile uint16_t g_chg_icharge_dac = 0xFFFFu;  /* actual ICHARGE servo (0x44) */
volatile uint16_t g_chg_vcharge_dac = 0xFFFFu;  /* actual VCHARGE servo (0x45) */
volatile uint16_t g_chg_iin_dac     = 0xFFFFu;  /* actual IIN-limit servo (0x46) */

/* 16-bit LE register access (SMBus word). */
static bool chg_read(uint8_t reg, uint16_t *val)
{
    uint8_t b[2];
    if (HAL_I2C_Mem_Read(&s_i2c, (uint16_t)(LTC4162_I2C_ADDR7 << 1), reg,
                         I2C_MEMADD_SIZE_8BIT, b, 2, I2C_TMO_MS) != HAL_OK)
        return false;
    *val = (uint16_t)(b[0] | (b[1] << 8));     /* LTC4162 sends LSB first */
    return true;
}

static bool chg_write(uint8_t reg, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)(val & 0xFF), (uint8_t)(val >> 8) };
    return HAL_I2C_Mem_Write(&s_i2c, (uint16_t)(LTC4162_I2C_ADDR7 << 1), reg,
                             I2C_MEMADD_SIZE_8BIT, b, 2, I2C_TMO_MS) == HAL_OK;
}

static uint8_t compact_state(uint16_t s)
{
    if (s & (1u << 11)) return 1;   /* battery_detection */
    if (s & (1u << 8))  return 2;   /* charger_suspended */
    if (s & (1u << 7))  return 3;   /* precharge */
    if (s & (1u << 6))  return 4;   /* cc_cv_charge */
    if (s & (1u << 5))  return 5;   /* ntc_pause */
    if (s & (1u << 4))  return 6;   /* timer_term */
    if (s & (1u << 3))  return 7;   /* c_over_x_term (full) */
    if (s & (1u << 2))  return 8;   /* max_charge_time_fault */
    if (s & (1u << 1))  return 9;   /* bat_missing_fault */
    if (s & (1u << 0))  return 10;  /* bat_short_fault */
    return 0;
}

static uint8_t compact_status(uint16_t s)
{
    if (s & (1u << 5)) return 1;    /* ilim_reg_active */
    if (s & (1u << 4)) return 2;    /* thermal_reg_active */
    if (s & (1u << 3)) return 3;    /* vin_uvcl_active */
    if (s & (1u << 2)) return 4;    /* iin_limit_active */
    if (s & (1u << 1)) return 5;    /* constant_current */
    if (s & (1u << 0)) return 6;    /* constant_voltage */
    return 0;                       /* charger off */
}

static void batt_path_connect(void)
{
    /* Drive BATT_PROT_SHDN (PD1) low to ENABLE the LTC4367 protection IC, i.e */
    BATT_PROT_SHDN_CLK_EN();
    HAL_GPIO_WritePin(BATT_PROT_SHDN_PORT, BATT_PROT_SHDN_PIN, BATT_PROT_CONNECT_LEVEL);
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin = BATT_PROT_SHDN_PIN;
    HAL_GPIO_Init(BATT_PROT_SHDN_PORT, &g);
}

volatile uint8_t  g_chg_scl_before = 0xFF, g_chg_sda_before = 0xFF;  /* idle levels */
volatile uint8_t  g_chg_scl_after  = 0xFF, g_chg_sda_after  = 0xFF;  /* after pull-up+recovery */

/* I2C bus recovery */
static void i2c_bus_recover(void)
{
    CHG_I2C_GPIO_CLK_EN();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_PULLUP;            /* MCU internal weak pull-ups as a backstop */
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = CHG_I2C_SCL_PIN | CHG_I2C_SDA_PIN;
    HAL_GPIO_Init(CHG_I2C_GPIO_PORT, &g);
    HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN | CHG_I2C_SDA_PIN, GPIO_PIN_SET);
    HAL_Delay(2);

    g_chg_scl_before = HAL_GPIO_ReadPin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN);
    g_chg_sda_before = HAL_GPIO_ReadPin(CHG_I2C_GPIO_PORT, CHG_I2C_SDA_PIN);

    for (int i = 0; i < 9; i++) {
        HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN, GPIO_PIN_RESET);
        for (volatile int d = 0; d < 200; d++) { __NOP(); }
        HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN, GPIO_PIN_SET);
        for (volatile int d = 0; d < 200; d++) { __NOP(); }
        if (HAL_GPIO_ReadPin(CHG_I2C_GPIO_PORT, CHG_I2C_SDA_PIN)) break;  /* released */
    }
    HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SDA_PIN, GPIO_PIN_RESET);
    for (volatile int d = 0; d < 200; d++) { __NOP(); }
    HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN, GPIO_PIN_SET);
    for (volatile int d = 0; d < 200; d++) { __NOP(); }
    HAL_GPIO_WritePin(CHG_I2C_GPIO_PORT, CHG_I2C_SDA_PIN, GPIO_PIN_SET);
    HAL_Delay(2);

    g_chg_scl_after = HAL_GPIO_ReadPin(CHG_I2C_GPIO_PORT, CHG_I2C_SCL_PIN);
    g_chg_sda_after = HAL_GPIO_ReadPin(CHG_I2C_GPIO_PORT, CHG_I2C_SDA_PIN);
}

void pmb_charger_init(void)
{
    s_present = false;
    s_allow = false;

    batt_path_connect();

    i2c_bus_recover();

    /* PA9/PA10 = I2C1 SCL/SDA, AF6, open-drain */
    CHG_I2C_GPIO_CLK_EN();
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_OD;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = CHG_I2C_AF;
    g.Pin       = CHG_I2C_SCL_PIN | CHG_I2C_SDA_PIN;
    HAL_GPIO_Init(CHG_I2C_GPIO_PORT, &g);

    CHG_I2C_CLK_ENABLE();
    s_i2c.Instance              = CHG_I2C;
    s_i2c.Init.Timing           = 0x30420F13;   /* 100 kHz @ 16 MHz I2CCLK */
    s_i2c.Init.OwnAddress1      = 0;
    s_i2c.Init.AddressingMode   = I2C_ADDRESSINGMODE_7BIT;
    s_i2c.Init.DualAddressMode  = I2C_DUALADDRESS_DISABLE;
    s_i2c.Init.OwnAddress2      = 0;
    s_i2c.Init.GeneralCallMode  = I2C_GENERALCALL_DISABLE;
    s_i2c.Init.NoStretchMode    = I2C_NOSTRETCH_DISABLE;
    g_chg_init_rc = HAL_I2C_Init(&s_i2c);
    if (g_chg_init_rc != HAL_OK) return;

    /* First detection happens in pmb_charger_poll() so the LTC4162 is found even if VGSE (its supply) is connected AFTER boot */
    pmb_charger_poll();
}

bool pmb_charger_present(void) { return s_present; }

static void apply_default_config(void)
{
    uint16_t cc;
    if (chg_read(REG_CHEM_CELLS, &cc)) {
        g_chg_chemcells = cc;
        uint8_t n = (uint8_t)(cc & 0x0F);
        if (n >= 1 && n <= 8) s_cells = n;
    }
    chg_write(REG_IIN_LIMIT_TARGET, CHG_IIN_LIMIT_DEFAULT);
    chg_write(REG_CHARGE_CURRENT,  s_i_setting);
    chg_write(REG_VCHARGE_SETTING, s_v_setting);
    chg_write(REG_CONFIG_BITS, CFG_SUSPEND_CHARGER | CFG_FORCE_TELEMETRY);
    s_allow = false;
}

bool pmb_charger_set_levels(uint8_t i_setting, uint8_t v_setting)
{
    if (i_setting != 0xFF) s_i_setting = (uint8_t)(i_setting & 0x1F);
    if (v_setting != 0xFF) s_v_setting = (uint8_t)(v_setting & 0x1F);
    if (!s_present) return false;
    bool ok = true;
    ok &= chg_write(REG_CHARGE_CURRENT,  s_i_setting);
    ok &= chg_write(REG_VCHARGE_SETTING, s_v_setting);
    return ok;
}

void pmb_charger_poll(void)
{
    /* One-shot bus scan for diagnostics: a NACK returns fast, so this is quick unless the bus is wedged */
    if (!g_chg_scan_done) {
        for (uint8_t a = 0x08; a <= 0x77; a++) {
            if (HAL_I2C_IsDeviceReady(&s_i2c, (uint16_t)(a << 1), 1, 3) == HAL_OK)
                g_chg_scan[a >> 3] |= (uint8_t)(1u << (a & 7));
        }
        g_chg_scan_done = 1;
    }

    HAL_StatusTypeDef rc = HAL_I2C_IsDeviceReady(&s_i2c,
                              (uint16_t)(LTC4162_I2C_ADDR7 << 1), 1, 5);
    g_chg_probe_rc = (uint32_t)rc;

    if (rc == HAL_OK) {
        if (!s_present) { s_present = true; apply_default_config(); }
        /* Re-assert charge current/voltage every cycle: the LTC4162 otherwise snaps charge_current_setting / vcharge_setting back to their maxima, so a one-shot write doesn't stick */
        chg_write(REG_CHARGE_CURRENT,  s_i_setting);
        chg_write(REG_VCHARGE_SETTING, s_v_setting);
        chg_read(REG_CHARGER_STATE,   (uint16_t *)&g_chg_state_reg);
        chg_read(REG_CONFIG_BITS,     (uint16_t *)&g_chg_config_reg);
        chg_read(REG_CHARGE_CURRENT,  (uint16_t *)&g_chg_icharge_set);
        chg_read(REG_VCHARGE_SETTING, (uint16_t *)&g_chg_vcharge_set);
        chg_read(REG_IIN_LIMIT_TARGET,(uint16_t *)&g_chg_iin_limit);
        chg_read(REG_ICHARGE_DAC,     (uint16_t *)&g_chg_icharge_dac);
        chg_read(REG_VCHARGE_DAC,     (uint16_t *)&g_chg_vcharge_dac);
        chg_read(REG_IIN_LIMIT_DAC,   (uint16_t *)&g_chg_iin_dac);
    } else {
        s_present = false;
    }
    g_chg_present = s_present ? 1u : 0u;
}

bool pmb_charger_set_charging(bool allow)
{
    if (!s_present) return false;
    uint16_t cfg = CFG_FORCE_TELEMETRY | (allow ? 0u : CFG_SUSPEND_CHARGER);
    if (!chg_write(REG_CONFIG_BITS, cfg)) return false;
    s_allow = allow;
    return true;
}

bool pmb_charger_read(pmb_charger_tlm_t *out)
{
    out->present          = s_present;
    out->charging_allowed = s_allow;
    out->vin_good         = false;
    out->charging         = false;
    out->i_chg_ma         = 0;
    out->v_bat_mv         = 0;
    out->v_in_mv          = 0;
    out->die_temp_cc      = 0;
    out->cells            = s_cells;
    out->state_code       = 0;
    out->status_code      = 0;
    if (!s_present) return false;

    uint16_t v;
    if (chg_read(REG_VBAT, &v))
        out->v_bat_mv = (uint16_t)((uint32_t)v * 1924u * s_cells / 10000u);  /* 192.4uV/cell */
    if (chg_read(REG_VIN, &v))
        out->v_in_mv = (uint16_t)((uint32_t)v * 1649u / 1000u);              /* 1.649 mV */
    if (chg_read(REG_IBAT, &v)) {
        int32_t i = (int32_t)(int16_t)v;
        /* IBAT(mA) = reg * 1.466 / Rsnsb_mOhm */
        out->i_chg_ma = (int16_t)(i * 1466 / ((int32_t)LTC4162_RSNSB_MILLIOHM * 1000));
    }
    if (chg_read(REG_DIE_TEMP, &v))
        out->die_temp_cc = (int16_t)((int32_t)(int16_t)v * 215 / 100 - 26440);
    uint16_t st = 0, sysst = 0, status = 0;
    if (chg_read(REG_CHARGER_STATE, &st))  out->state_code  = compact_state(st);
    if (chg_read(REG_CHARGE_STATUS, &status)) out->status_code = compact_status(status);
    if (chg_read(REG_SYSTEM_STATUS, &sysst)) out->vin_good = (sysst & SYS_STATUS_INTVCC_GOOD) != 0;

    out->charging = (out->state_code == 3 || out->state_code == 4);
    return true;
}
