/* Two-channel actuator block */
#ifndef ACTUATOR_H
#define ACTUATOR_H

#include <stdint.h>

void actuator_init(void);

/* PWM control. duty_q15 is a 15-bit fraction of period_us */
void actuator_pwm_set(uint8_t channel, uint16_t duty_q15, uint16_t period_us);
void actuator_pwm_set_pulse_us(uint8_t channel, uint16_t pulse_us);

/* Load switch enable (drives the TPS1HB16A gate). */
void actuator_load_sw_set(uint8_t channel, uint8_t on);

/* Drop both channels to safe pulse and disable both load switches. */
void actuator_failsafe(void);

void actuator_get_state(uint8_t channel,
                        uint16_t *pulse_us_out,
                        uint16_t *period_us_out,
                        uint8_t  *enable_out);

#endif
