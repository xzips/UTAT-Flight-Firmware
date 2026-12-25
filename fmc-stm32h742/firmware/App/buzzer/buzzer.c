/* buzzer.c Generic PWM buzzer driver */
#include "buzzer.h"

extern TIM_HandleTypeDef BUZZER_TIM_HANDLE;

void Buzzer_StartTone(uint32_t frequency)
{
    if (frequency == 0)
    {
        HAL_TIM_PWM_Stop(&BUZZER_TIM_HANDLE, BUZZER_TIM_CHANNEL);
        return;
    }

    /* Choose a prescaler that keeps ARR in a useful range (~1000 counts) */
    uint32_t psc = BUZZER_SYSCLK_HZ / (frequency * 1000UL);
    if (psc == 0) psc = 1;
    uint32_t arr = (BUZZER_SYSCLK_HZ / (psc * frequency)) - 1;

    HAL_TIM_PWM_Stop(&BUZZER_TIM_HANDLE, BUZZER_TIM_CHANNEL);

    BUZZER_TIM_HANDLE.Instance->PSC = psc - 1;
    BUZZER_TIM_HANDLE.Instance->ARR = arr;
    BUZZER_TIM_HANDLE.Instance->EGR = TIM_EGR_UG;   /* force register update */

    /* 50 % duty cycle */
    __HAL_TIM_SET_COMPARE(&BUZZER_TIM_HANDLE, BUZZER_TIM_CHANNEL, arr / 2);

    HAL_TIM_PWM_Start(&BUZZER_TIM_HANDLE, BUZZER_TIM_CHANNEL);
}

void Buzzer_StopTone(void)
{
    HAL_TIM_PWM_Stop(&BUZZER_TIM_HANDLE, BUZZER_TIM_CHANNEL);
}

void Buzzer_Tone(uint32_t frequency, uint32_t duration)
{
    Buzzer_StartTone(frequency);
    HAL_Delay(duration);
    Buzzer_StopTone();
}

static BuzzerNote s_mel[BUZZER_MELODY_MAX];
static uint16_t   s_mel_count;
static uint16_t   s_mel_idx;
static uint8_t    s_mel_playing;
static uint32_t   s_mel_note_start;

void Buzzer_MelodyReset(void)
{
    s_mel_count = 0;
    s_mel_idx = 0;
    s_mel_playing = 0;
    Buzzer_StopTone();
}

int Buzzer_MelodyAddNote(uint16_t freq_hz, uint16_t dur_ms)
{
    if (s_mel_count >= BUZZER_MELODY_MAX) return -1;
    s_mel[s_mel_count].freq = freq_hz;
    s_mel[s_mel_count].dur  = dur_ms;
    s_mel_count++;
    return 0;
}

void Buzzer_MelodyPlay(void)
{
    if (s_mel_count == 0) return;
    s_mel_idx = 0;
    s_mel_playing = 1;
    s_mel_note_start = HAL_GetTick();
    Buzzer_StartTone(s_mel[0].freq);
}

void Buzzer_MelodyStop(void)
{
    s_mel_playing = 0;
    Buzzer_StopTone();
}

void Buzzer_MelodyTick(uint32_t now_ms)
{
    if (!s_mel_playing) return;
    if ((now_ms - s_mel_note_start) < s_mel[s_mel_idx].dur) return;
    s_mel_idx++;
    if (s_mel_idx >= s_mel_count) { Buzzer_MelodyStop(); return; }
    s_mel_note_start = now_ms;
    Buzzer_StartTone(s_mel[s_mel_idx].freq);
}

void Buzzer_PlayTune(const BuzzerTune *tune)
{
    for (uint32_t i = 0; i < tune->length; i++)
    {
        uint32_t note_dur = tune->notes[i].dur;
        uint32_t play_dur = (note_dur > BUZZER_NOTE_GAP_MS)
                            ? note_dur - BUZZER_NOTE_GAP_MS
                            : note_dur;

        Buzzer_Tone(tune->notes[i].freq, play_dur);
        HAL_Delay(BUZZER_NOTE_GAP_MS);
    }
}

void Buzzer_Buzz()
{
	Buzzer_Tone(NOTE_A4, 500);
	HAL_Delay(500);
}
