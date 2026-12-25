#include "leds.h"
#include "board.h"
#include "thermistor.h"
#include "stm32g0xx_hal.h"

/* LED net to GPIO, from the operator-confirmed pin table (2026-06-06) */
typedef struct { GPIO_TypeDef *port; uint16_t pin; } led_t;

static const led_t BATT_75   = { GPIOA, GPIO_PIN_8  };
static const led_t BATT_50   = { GPIOB, GPIO_PIN_2  };
static const led_t BATT_25   = { GPIOB, GPIO_PIN_3  };
static const led_t BATT_10   = { GPIOB, GPIO_PIN_4  };
static const led_t PWR_10    = { GPIOB, GPIO_PIN_5  };
static const led_t PWR_50    = { GPIOB, GPIO_PIN_6  };
static const led_t PWR_100   = { GPIOB, GPIO_PIN_7  };
static const led_t PWR_100P  = { GPIOB, GPIO_PIN_8  };
static const led_t TEMP_60   = { GPIOB, GPIO_PIN_9  };
static const led_t TEMP_80   = { GPIOB, GPIO_PIN_10 };
static const led_t TEMP_100  = { GPIOB, GPIO_PIN_11 };
static const led_t TEMP_100P = { GPIOB, GPIO_PIN_12 };

static const led_t *const ALL[] = {
    &BATT_75,&BATT_50,&BATT_25,&BATT_10,
    &PWR_10,&PWR_50,&PWR_100,&PWR_100P,
    &TEMP_60,&TEMP_80,&TEMP_100,&TEMP_100P,
};

/* Battery state-of-charge mapping */
#define BATT_EMPTY_MV    12800u
#define BATT_FULL_MV     16800u
#define BATT_PRESENT_MV   5000u

static void set(const led_t *l, bool on)
{
    HAL_GPIO_WritePin(l->port, l->pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void pmb_leds_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    for (unsigned i = 0; i < sizeof(ALL)/sizeof(ALL[0]); i++) {
        HAL_GPIO_WritePin(ALL[i]->port, ALL[i]->pin, GPIO_PIN_RESET);
        g.Pin = ALL[i]->pin;
        HAL_GPIO_Init(ALL[i]->port, &g);
    }
}

void pmb_leds_update(uint32_t power_mw, int16_t tmax_cc, uint16_t v_batt_mv)
{

    set(&PWR_10,   power_mw <  10000u);
    set(&PWR_50,   power_mw >= 10000u && power_mw <  50000u);
    set(&PWR_100,  power_mw >= 50000u && power_mw < 100000u);
    set(&PWR_100P, power_mw >= 100000u);

    bool tvalid = (tmax_cc != THERM_INVALID_CC);
    set(&TEMP_60,   tvalid && tmax_cc <  6000);
    set(&TEMP_80,   tvalid && tmax_cc >= 6000  && tmax_cc <  8000);
    set(&TEMP_100,  tvalid && tmax_cc >= 8000  && tmax_cc < 10000);
    set(&TEMP_100P, tvalid && tmax_cc >= 10000);

    bool present = (v_batt_mv >= BATT_PRESENT_MV);
    int pct = 0;
    if (present) {
        if (v_batt_mv >= BATT_FULL_MV) pct = 100;
        else if (v_batt_mv <= BATT_EMPTY_MV) pct = 0;
        else pct = (int)(100u * (v_batt_mv - BATT_EMPTY_MV) / (BATT_FULL_MV - BATT_EMPTY_MV));
    }
    set(&BATT_75, present && pct >= 75);
    set(&BATT_50, present && pct >= 50 && pct < 75);
    set(&BATT_25, present && pct >= 25 && pct < 50);
    set(&BATT_10, present && pct <  25);
}
