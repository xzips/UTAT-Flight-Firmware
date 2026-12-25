/* buzzer.h Generic PWM buzzer driver for STM32 HAL */
#pragma once
#include "main.h"
#include "pitches.h"

#define BUZZER_TIM_HANDLE   htim4
#define BUZZER_TIM_CHANNEL  TIM_CHANNEL_4
/* TIM4 is on APB1 */
#define BUZZER_SYSCLK_HZ    64000000UL      /* TIM4 input clock */

/* A single note: frequency in Hz (0 = rest), duration in ms */
typedef struct
{
    uint32_t freq;
    uint32_t dur;
} BuzzerNote;

typedef struct
{
    const BuzzerNote *notes;
    uint32_t          length;
} BuzzerTune;

#define BUZZER_NOTE_GAP_MS  30

void Buzzer_PlayTune(const BuzzerTune *tune);

void Buzzer_Tone(uint32_t frequency, uint32_t duration);

void Buzzer_Buzz();

/* Non-blocking tone + streamed-melody engine Used for the GS-uploaded buzzer melody */
void Buzzer_StartTone(uint32_t frequency);   /* start PWM at freq, return now */
void Buzzer_StopTone(void);                  /* silence */

#define BUZZER_MELODY_MAX 512                /* max streamed notes */

void Buzzer_MelodyReset(void);                          /* clear buffer, stop */
int  Buzzer_MelodyAddNote(uint16_t freq_hz, uint16_t dur_ms);  /* 0 ok, -1 full */
void Buzzer_MelodyPlay(void);                           /* start from note 0 */
void Buzzer_MelodyStop(void);
void Buzzer_MelodyTick(uint32_t now_ms);                /* call every loop */
