/* IMC (igniter / motor-controller) interface driver for the EPB */
#include "imc.h"
#include "board.h"

static uint8_t  s_arm_level;      /* current driven level on PA2, 0 or 1 */
static uint8_t  s_disarm_level;   /* current driven level on PA3, 0 or 1 */

static uint8_t  s_arm_pulse_active;    /* 1 = deadline in effect for arm line   */
static uint8_t  s_disarm_pulse_active; /* 1 = deadline in effect for disarm line */

static uint32_t s_arm_deadline;    /* HAL tick at which arm pulse should end   */
static uint32_t s_disarm_deadline; /* HAL tick at which disarm pulse should end */

/* Drive the arm line to the requested level (0 = de-asserted, 1 = asserted). */
static inline void set_arm_line(uint8_t level)
{
    GPIO_PinState p = (level ? GPIO_PIN_SET : GPIO_PIN_RESET);
#if IMC_ACTIVE_HIGH
    HAL_GPIO_WritePin(IMC_ARM_PORT, IMC_ARM_PIN, p);
#else
    HAL_GPIO_WritePin(IMC_ARM_PORT, IMC_ARM_PIN,
                      (p == GPIO_PIN_SET) ? GPIO_PIN_RESET : GPIO_PIN_SET);
#endif
    s_arm_level = level ? 1u : 0u;
}

static inline void set_disarm_line(uint8_t level)
{
    GPIO_PinState p = (level ? GPIO_PIN_SET : GPIO_PIN_RESET);
#if IMC_ACTIVE_HIGH
    HAL_GPIO_WritePin(IMC_DISARM_PORT, IMC_DISARM_PIN, p);
#else
    HAL_GPIO_WritePin(IMC_DISARM_PORT, IMC_DISARM_PIN,
                      (p == GPIO_PIN_SET) ? GPIO_PIN_RESET : GPIO_PIN_SET);
#endif
    s_disarm_level = level ? 1u : 0u;
}

void imc_init(void)
{
    IMC_GPIO_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};

    /* PA2 and PA3: outputs, push-pull, no pull, low speed */
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;

    g.Pin = IMC_ARM_PIN;    HAL_GPIO_Init(IMC_ARM_PORT,    &g);
    g.Pin = IMC_DISARM_PIN; HAL_GPIO_Init(IMC_DISARM_PORT, &g);

    /* PA4: input, internal pull-down (reads 0 when disconnected = "not armed"). */
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_PULLDOWN;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = IMC_STATUS_PIN;
    HAL_GPIO_Init(IMC_STATUS_PORT, &g);

    set_arm_line(0);
    set_disarm_line(0);

    s_arm_pulse_active    = 0;
    s_disarm_pulse_active = 0;
    s_arm_deadline        = 0;
    s_disarm_deadline     = 0;
}

void imc_arm(uint16_t pulse_ms)
{
    set_arm_line(1);

    if (pulse_ms != 0u) {
        s_arm_deadline     = HAL_GetTick() + (uint32_t)pulse_ms;
        s_arm_pulse_active = 1;
    } else {
        /* Latch: no deadline. */
        s_arm_pulse_active = 0;
    }
    /* Do not touch the disarm line. */
}

void imc_disarm(uint16_t pulse_ms)
{
    set_disarm_line(1);

    if (pulse_ms != 0u) {
        s_disarm_deadline     = HAL_GetTick() + (uint32_t)pulse_ms;
        s_disarm_pulse_active = 1;
    } else {
        s_disarm_pulse_active = 0;
    }
    /* Do not touch the arm line. */
}

void imc_tick(uint32_t now_ms)
{
    /* Signed/modular comparison so the check is correct across the HAL tick wrap at 2^32 ms (~49 days) */
    if (s_arm_pulse_active) {
        if ((int32_t)(now_ms - s_arm_deadline) >= 0) {
            set_arm_line(0);
            s_arm_pulse_active = 0;
        }
    }

    if (s_disarm_pulse_active) {
        if ((int32_t)(now_ms - s_disarm_deadline) >= 0) {
            set_disarm_line(0);
            s_disarm_pulse_active = 0;
        }
    }
}

void imc_get_state(uint8_t *armed, uint8_t *arm_line, uint8_t *disarm_line)
{
    /* Read the STATUS input. With IMC_ACTIVE_HIGH = 1, the pin high means armed. */
    GPIO_PinState status = HAL_GPIO_ReadPin(IMC_STATUS_PORT, IMC_STATUS_PIN);
#if IMC_ACTIVE_HIGH
    if (armed) *armed = (status == GPIO_PIN_SET) ? 1u : 0u;
#else
    if (armed) *armed = (status == GPIO_PIN_RESET) ? 1u : 0u;
#endif

    /* Return the cached driven levels (0 or 1). */
    if (arm_line)    *arm_line    = s_arm_level;
    if (disarm_line) *disarm_line = s_disarm_level;
}
