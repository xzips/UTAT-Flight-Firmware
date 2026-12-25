#include "fmc_temp.h"
#include "stm32h7xx_hal.h"
#include <math.h>

void Error_Handler(void);

/* NCU18XH103 Steinhart-Hart 1/T(K) = A + B*ln(R) + C*ln(R)^3, fit from the Murata B-constants (same coefficients the PMB uses) */
#define THERM_DIV_OHM   5000.0f
#define ADC_FS          4095.0f       /* 12-bit */
#define SH_A            8.6883097316e-04f
#define SH_B            2.5472030822e-04f
#define SH_C            1.7806447065e-07f

/* PC4 = ADC1_INP4 (TEMP_H7), PB1 = ADC1_INP5 (TEMP_PWR). */
#define CH_TEMP_H7      ADC_CHANNEL_4
#define CH_TEMP_PWR     ADC_CHANNEL_5

static ADC_HandleTypeDef s_adc;

static void gpio_init(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    g.Pin  = GPIO_PIN_4;  HAL_GPIO_Init(GPIOC, &g);    /* PC4  TEMP_H7  */
    g.Pin  = GPIO_PIN_1;  HAL_GPIO_Init(GPIOB, &g);    /* PB1  TEMP_PWR */
}

void fmc_temp_init(void)
{
    gpio_init();

    /* ADC1 clocked synchronously from the AHB bus (ADC_CLOCK_SYNC_PCLK_*), so no PLL2/PLL3 kernel clock is required */
    __HAL_RCC_ADC12_CLK_ENABLE();
    s_adc.Instance                      = ADC1;
    s_adc.Init.ClockPrescaler           = ADC_CLOCK_SYNC_PCLK_DIV4;
    s_adc.Init.Resolution               = ADC_RESOLUTION_12B;
    s_adc.Init.ScanConvMode             = ADC_SCAN_DISABLE;   /* one channel per read */
    s_adc.Init.EOCSelection             = ADC_EOC_SINGLE_CONV;
    s_adc.Init.LowPowerAutoWait         = DISABLE;
    s_adc.Init.ContinuousConvMode       = DISABLE;
    s_adc.Init.NbrOfConversion          = 1;
    s_adc.Init.DiscontinuousConvMode    = DISABLE;
    s_adc.Init.ExternalTrigConv         = ADC_SOFTWARE_START;
    s_adc.Init.ExternalTrigConvEdge     = ADC_EXTERNALTRIGCONVEDGE_NONE;
    s_adc.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
    s_adc.Init.Overrun                  = ADC_OVR_DATA_OVERWRITTEN;
    s_adc.Init.LeftBitShift             = ADC_LEFTBITSHIFT_NONE;
    s_adc.Init.OversamplingMode         = DISABLE;
    if (HAL_ADC_Init(&s_adc) != HAL_OK) Error_Handler();

    if (HAL_ADCEx_Calibration_Start(&s_adc, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK)
        Error_Handler();
}

static uint16_t read_channel(uint32_t channel)
{
    ADC_ChannelConfTypeDef c = {0};
    c.Channel      = channel;
    c.Rank         = ADC_REGULAR_RANK_1;
    c.SamplingTime = ADC_SAMPLETIME_810CYCLES_5;   /* high source-Z divider */
    c.SingleDiff   = ADC_SINGLE_ENDED;
    c.OffsetNumber = ADC_OFFSET_NONE;
    c.Offset       = 0;
    if (HAL_ADC_ConfigChannel(&s_adc, &c) != HAL_OK) return 0xFFFF;

    if (HAL_ADC_Start(&s_adc) != HAL_OK) return 0xFFFF;
    uint16_t raw = 0xFFFF;
    if (HAL_ADC_PollForConversion(&s_adc, 10) == HAL_OK)
        raw = (uint16_t)HAL_ADC_GetValue(&s_adc);
    HAL_ADC_Stop(&s_adc);
    return raw;
}

static int16_t raw_to_cc(uint16_t raw)
{
    if (raw == 0xFFFF) return FMC_TEMP_INVALID_CC;
    if (raw < 8 || raw > (uint16_t)(ADC_FS - 8)) return FMC_TEMP_INVALID_CC;

    float rntc = THERM_DIV_OHM * (ADC_FS - (float)raw) / (float)raw;
    if (rntc < 1.0f) return FMC_TEMP_INVALID_CC;

    float lnr  = logf(rntc);
    float inv_t = SH_A + SH_B * lnr + SH_C * lnr * lnr * lnr;
    if (inv_t <= 0.0f) return FMC_TEMP_INVALID_CC;

    float t_c = (1.0f / inv_t) - 273.15f;
    if (t_c < -45.0f || t_c > 160.0f) return FMC_TEMP_INVALID_CC;
    return (int16_t)lrintf(t_c * 100.0f);
}

void fmc_temp_read(int16_t *t_h7_cc, int16_t *t_pwr_cc)
{
    *t_h7_cc  = raw_to_cc(read_channel(CH_TEMP_H7));
    *t_pwr_cc = raw_to_cc(read_channel(CH_TEMP_PWR));
}
