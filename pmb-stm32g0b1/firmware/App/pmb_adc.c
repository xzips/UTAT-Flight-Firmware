#include "pmb_adc.h"
#include "stm32g0xx_hal.h"

void Error_Handler(void);

/* Half/Complete interrupts each hand a contiguous block of (NSCANS/2) whole scans to the accumulator, so the buffer length must be an even multiple of ADC_N_CH */
#define NSCANS 16
static uint16_t s_dma[ADC_N_CH * NSCANS];

static ADC_HandleTypeDef s_adc;
static DMA_HandleTypeDef s_dma_adc;

static volatile uint32_t s_acc[ADC_N_CH];
static volatile uint32_t s_acc_scans;

static void accumulate(const uint16_t *base, int nscans)
{
    for (int s = 0; s < nscans; s++) {
        const uint16_t *scan = base + (size_t)s * ADC_N_CH;
        for (int c = 0; c < ADC_N_CH; c++) s_acc[c] += scan[c];
    }
    s_acc_scans += (uint32_t)nscans;
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *h)
{
    if (h->Instance == ADC1) accumulate(s_dma, NSCANS / 2);
}
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *h)
{
    if (h->Instance == ADC1) accumulate(s_dma + (NSCANS / 2) * ADC_N_CH, NSCANS / 2);
}

void DMA1_Channel1_IRQHandler(void) { HAL_DMA_IRQHandler(&s_dma_adc); }

static void adc_gpio_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    g.Pin  = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4
           | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7;      /* PA0..PA7 (IN0..IN7) */
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin  = GPIO_PIN_0 | GPIO_PIN_1;                    /* PB0,PB1 (IN8,IN9) */
    HAL_GPIO_Init(GPIOB, &g);
}

static void adc_add_channel(uint32_t ch)
{
    ADC_ChannelConfTypeDef c = {0};
    c.Channel      = ch;
    c.Rank         = ADC_RANK_CHANNEL_NUMBER;            /* G0: enable in ascending-order sequence */
    c.SamplingTime = ADC_SAMPLINGTIME_COMMON_1;
    if (HAL_ADC_ConfigChannel(&s_adc, &c) != HAL_OK) Error_Handler();
}

void pmb_adc_init(void)
{
    adc_gpio_init();

    /* DMA1 Channel1 from ADC1, circular, 16-bit, mem-increment. */
    __HAL_RCC_DMA1_CLK_ENABLE();
    s_dma_adc.Instance                 = DMA1_Channel1;
    s_dma_adc.Init.Request             = DMA_REQUEST_ADC1;
    s_dma_adc.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    s_dma_adc.Init.PeriphInc           = DMA_PINC_DISABLE;
    s_dma_adc.Init.MemInc              = DMA_MINC_ENABLE;
    s_dma_adc.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    s_dma_adc.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    s_dma_adc.Init.Mode                = DMA_CIRCULAR;
    s_dma_adc.Init.Priority            = DMA_PRIORITY_HIGH;
    if (HAL_DMA_Init(&s_dma_adc) != HAL_OK) Error_Handler();
    __HAL_LINKDMA(&s_adc, DMA_Handle, s_dma_adc);
    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

    /* ADC1: 12-bit, multi-channel ascending scan, continuous, DMA circular, long common sample time for the 9 kOhm divider source impedance */
    __HAL_RCC_ADC_CLK_ENABLE();
    s_adc.Instance                   = ADC1;
    s_adc.Init.ClockPrescaler        = ADC_CLOCK_SYNC_PCLK_DIV2;   /* 16/2 = 8 MHz */
    s_adc.Init.Resolution            = ADC_RESOLUTION_12B;
    s_adc.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    /* "Not fully configurable" sequencer */
    s_adc.Init.ScanConvMode          = ADC_SCAN_SEQ_FIXED;
    s_adc.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    s_adc.Init.LowPowerAutoWait      = DISABLE;
    s_adc.Init.LowPowerAutoPowerOff  = DISABLE;
    s_adc.Init.ContinuousConvMode    = ENABLE;
    s_adc.Init.NbrOfConversion       = 1;                          /* ignored in fixed scan */
    s_adc.Init.DiscontinuousConvMode = DISABLE;
    s_adc.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    s_adc.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
    s_adc.Init.DMAContinuousRequests = ENABLE;
    s_adc.Init.Overrun               = ADC_OVR_DATA_OVERWRITTEN;
    s_adc.Init.SamplingTimeCommon1   = ADC_SAMPLETIME_160CYCLES_5;
    s_adc.Init.SamplingTimeCommon2   = ADC_SAMPLETIME_160CYCLES_5;
    s_adc.Init.OversamplingMode      = DISABLE;
    s_adc.Init.TriggerFrequencyMode  = ADC_TRIGGER_FREQ_HIGH;
    if (HAL_ADC_Init(&s_adc) != HAL_OK) Error_Handler();

    /* Channels in ascending order: IN0..IN9 then VREFINT (internal, last). */
    adc_add_channel(ADC_CHANNEL_0);
    adc_add_channel(ADC_CHANNEL_1);
    adc_add_channel(ADC_CHANNEL_2);
    adc_add_channel(ADC_CHANNEL_3);
    adc_add_channel(ADC_CHANNEL_4);
    adc_add_channel(ADC_CHANNEL_5);
    adc_add_channel(ADC_CHANNEL_6);
    adc_add_channel(ADC_CHANNEL_7);
    adc_add_channel(ADC_CHANNEL_8);
    adc_add_channel(ADC_CHANNEL_9);
    adc_add_channel(ADC_CHANNEL_VREFINT);

    if (HAL_ADCEx_Calibration_Start(&s_adc) != HAL_OK) Error_Handler();
    if (HAL_ADC_Start_DMA(&s_adc, (uint32_t *)s_dma, ADC_N_CH * NSCANS) != HAL_OK) Error_Handler();
}

uint32_t pmb_adc_get_avg(uint16_t avg[ADC_N_CH])
{
    uint32_t acc[ADC_N_CH];
    uint32_t scans;
    HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
    scans = s_acc_scans;
    for (int c = 0; c < ADC_N_CH; c++) { acc[c] = s_acc[c]; s_acc[c] = 0; }
    s_acc_scans = 0;
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

    if (scans == 0) { for (int c = 0; c < ADC_N_CH; c++) avg[c] = 0; return 0; }
    for (int c = 0; c < ADC_N_CH; c++) avg[c] = (uint16_t)(acc[c] / scans);
    return scans;
}
