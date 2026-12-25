/* Two-channel servo / load-switch actuator block on the EPB */
#include "actuator.h"
#include "board.h"

void Error_Handler(void);

#define TIM_TICK_HZ      1000000u   /* 1 MHz counter tick so 1 us resolution */

static TIM_HandleTypeDef htim;
static uint16_t s_period_us;
static uint16_t s_pulse_us[2];
static uint8_t  s_enable[2];

static void pwm_gpio_init(void)
{
    PWM_GPIO_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = PWM_AF;
    g.Pin       = PWM1_PIN; HAL_GPIO_Init(PWM1_PORT, &g);
    g.Pin       = PWM2_PIN; HAL_GPIO_Init(PWM2_PORT, &g);
}

static void enable_gpio_init(void)
{
    EN_GPIO_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = EN1_PIN; HAL_GPIO_Init(EN1_PORT, &g);
    g.Pin   = EN2_PIN; HAL_GPIO_Init(EN2_PORT, &g);
    HAL_GPIO_WritePin(EN1_PORT, EN1_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(EN2_PORT, EN2_PIN, GPIO_PIN_RESET);
}

static void tim_configure(uint32_t period_us, uint32_t pulse_us_ch0, uint32_t pulse_us_ch1)
{
    htim.Instance               = ACT_TIM;
    htim.Init.Prescaler         = (SystemCoreClock / TIM_TICK_HZ) - 1u;
    htim.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim.Init.Period            = period_us - 1u;
    htim.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim.Init.RepetitionCounter = 0;
    htim.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    if (HAL_TIM_PWM_Init(&htim) != HAL_OK) Error_Handler();

    TIM_OC_InitTypeDef oc = {0};
    oc.OCMode       = TIM_OCMODE_PWM1;
    oc.OCPolarity   = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode   = TIM_OCFAST_DISABLE;
    oc.OCIdleState  = TIM_OCIDLESTATE_RESET;
    oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;

    oc.Pulse = pulse_us_ch0;
    if (HAL_TIM_PWM_ConfigChannel(&htim, &oc, PWM1_TIM_CHANNEL) != HAL_OK) Error_Handler();
    oc.Pulse = pulse_us_ch1;
    if (HAL_TIM_PWM_ConfigChannel(&htim, &oc, PWM2_TIM_CHANNEL) != HAL_OK) Error_Handler();

    HAL_TIM_PWM_Start(&htim, PWM1_TIM_CHANNEL);
    HAL_TIM_PWM_Start(&htim, PWM2_TIM_CHANNEL);

    /* The main output enable must be set or the channel pins stay tristated */
    __HAL_TIM_MOE_ENABLE(&htim);
}

void actuator_init(void)
{
    ACT_TIM_CLK_ENABLE();
    pwm_gpio_init();
    enable_gpio_init();

    s_period_us = PWM_PERIOD_US_DEFAULT;
    s_pulse_us[0] = PWM_PULSE_US_SAFE;
    s_pulse_us[1] = PWM_PULSE_US_SAFE;
    s_enable[0] = 0;
    s_enable[1] = 0;

    tim_configure(s_period_us, s_pulse_us[0], s_pulse_us[1]);
}

static uint32_t q15_to_us(uint16_t duty_q15, uint16_t period_us)
{
    return ((uint32_t)duty_q15 * (uint32_t)period_us + 16384u) >> 15;
}

void actuator_pwm_set(uint8_t channel, uint16_t duty_q15, uint16_t period_us)
{
    if (channel > 1) return;

    if (period_us != 0 && period_us != s_period_us) {
        s_period_us = period_us;
        __HAL_TIM_SET_AUTORELOAD(&htim, period_us - 1u);
    }

    uint32_t pulse = q15_to_us(duty_q15, s_period_us);
    if (pulse > s_period_us) pulse = s_period_us;
    s_pulse_us[channel] = (uint16_t)pulse;

    uint32_t ch = (channel == 0) ? PWM1_TIM_CHANNEL : PWM2_TIM_CHANNEL;
    __HAL_TIM_SET_COMPARE(&htim, ch, pulse);
}

void actuator_pwm_set_pulse_us(uint8_t channel, uint16_t pulse_us)
{
    if (channel > 1) return;
    if (pulse_us > s_period_us) pulse_us = s_period_us;
    s_pulse_us[channel] = pulse_us;
    uint32_t ch = (channel == 0) ? PWM1_TIM_CHANNEL : PWM2_TIM_CHANNEL;
    __HAL_TIM_SET_COMPARE(&htim, ch, pulse_us);
}

void actuator_load_sw_set(uint8_t channel, uint8_t on)
{
    if (channel > 1) return;
    s_enable[channel] = on ? 1u : 0u;
    GPIO_PinState p = on ? GPIO_PIN_SET : GPIO_PIN_RESET;
    if (channel == 0) HAL_GPIO_WritePin(EN1_PORT, EN1_PIN, p);
    else              HAL_GPIO_WritePin(EN2_PORT, EN2_PIN, p);
}

void actuator_failsafe(void)
{
    HAL_GPIO_WritePin(EN1_PORT, EN1_PIN, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(EN2_PORT, EN2_PIN, GPIO_PIN_RESET);
    s_enable[0] = 0;
    s_enable[1] = 0;
    actuator_pwm_set_pulse_us(0, PWM_PULSE_US_SAFE);
    actuator_pwm_set_pulse_us(1, PWM_PULSE_US_SAFE);
}

void actuator_get_state(uint8_t channel,
                        uint16_t *pulse_us_out,
                        uint16_t *period_us_out,
                        uint8_t  *enable_out)
{
    if (channel > 1) {
        if (pulse_us_out)  *pulse_us_out  = 0;
        if (period_us_out) *period_us_out = 0;
        if (enable_out)    *enable_out    = 0;
        return;
    }
    if (pulse_us_out)  *pulse_us_out  = s_pulse_us[channel];
    if (period_us_out) *period_us_out = s_period_us;
    if (enable_out)    *enable_out    = s_enable[channel];
}
