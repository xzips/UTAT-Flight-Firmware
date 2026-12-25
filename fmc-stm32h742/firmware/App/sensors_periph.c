#include "sensors_periph.h"
#include "main.h"
#include "stm32h7xx_hal.h"

void Error_Handler(void);

SPI_HandleTypeDef hspi4;
TIM_HandleTypeDef htim4;

static void cs_gpio_init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;

    HAL_GPIO_WritePin(ACCEL_CS_GPIO_Port, ACCEL_CS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(BAROM_CS_GPIO_Port, BAROM_CS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(MAG_CS_GPIO_Port,   MAG_CS_Pin,   GPIO_PIN_SET);
    HAL_GPIO_WritePin(IMU_CS_GPIO_Port,   IMU_CS_Pin,   GPIO_PIN_SET);

    g.Pin = ACCEL_CS_Pin; HAL_GPIO_Init(ACCEL_CS_GPIO_Port, &g);
    g.Pin = BAROM_CS_Pin; HAL_GPIO_Init(BAROM_CS_GPIO_Port, &g);
    g.Pin = MAG_CS_Pin;   HAL_GPIO_Init(MAG_CS_GPIO_Port,   &g);
    g.Pin = IMU_CS_Pin;   HAL_GPIO_Init(IMU_CS_GPIO_Port,   &g);
}

/* SPI4 sensor bus: master, mode 3, 8-bit, MSB-first, ~4 MHz */
static void spi4_init(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_SPI4_CLK_ENABLE();

    /* PE12 = SPI4_SCK, PE13 = SPI4_MISO, PE14 = SPI4_MOSI, all AF5 */
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF5_SPI4;
    g.Pin = SENSORS_SCLK_Pin; HAL_GPIO_Init(SENSORS_SCLK_GPIO_Port, &g);
    g.Pin = SENSORS_MOSI_Pin; HAL_GPIO_Init(SENSORS_MOSI_GPIO_Port, &g);
    g.Pull = GPIO_PULLUP;
    g.Pin = SENSORS_MISO_Pin; HAL_GPIO_Init(SENSORS_MISO_GPIO_Port, &g);

    /* SPI4 kernel clock defaults to APB2 (rcc_pclk2) = 64 MHz on this build */
    hspi4.Instance               = SPI4;
    hspi4.Init.Mode              = SPI_MODE_MASTER;
    hspi4.Init.Direction         = SPI_DIRECTION_2LINES;
    hspi4.Init.DataSize          = SPI_DATASIZE_8BIT;
    hspi4.Init.CLKPolarity       = SPI_POLARITY_HIGH;     /* CPOL = 1 */
    hspi4.Init.CLKPhase          = SPI_PHASE_2EDGE;       /* CPHA = 1 to mode 3 */
    hspi4.Init.NSS               = SPI_NSS_SOFT;          /* CS driven in software */
    hspi4.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
    hspi4.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    hspi4.Init.TIMode            = SPI_TIMODE_DISABLE;
    hspi4.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    hspi4.Init.CRCPolynomial     = 0x0;
    hspi4.Init.NSSPMode          = SPI_NSS_PULSE_DISABLE;
    hspi4.Init.NSSPolarity       = SPI_NSS_POLARITY_LOW;
    hspi4.Init.FifoThreshold     = SPI_FIFO_THRESHOLD_01DATA;
    hspi4.Init.TxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
    hspi4.Init.RxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
    hspi4.Init.MasterSSIdleness        = SPI_MASTER_SS_IDLENESS_00CYCLE;
    hspi4.Init.MasterInterDataIdleness = SPI_MASTER_INTERDATA_IDLENESS_00CYCLE;
    hspi4.Init.MasterReceiverAutoSusp  = SPI_MASTER_RX_AUTOSUSP_DISABLE;
    hspi4.Init.MasterKeepIOState       = SPI_MASTER_KEEP_IO_STATE_DISABLE;
    hspi4.Init.IOSwap                  = SPI_IO_SWAP_DISABLE;
    if (HAL_SPI_Init(&hspi4) != HAL_OK) { Error_Handler(); }
}

/* TIM4 CH4 PWM on PB9 (buzzer) */
static void buzzer_tim_init(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_TIM4_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Alternate = GPIO_AF2_TIM4;
    g.Pin       = BUZZER_PWM_Pin;
    HAL_GPIO_Init(BUZZER_PWM_GPIO_Port, &g);

    htim4.Instance           = TIM4;
    htim4.Init.Prescaler     = 0;
    htim4.Init.CounterMode   = TIM_COUNTERMODE_UP;
    htim4.Init.Period        = 1000;          /* placeholder; set per note */
    htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_PWM_Init(&htim4) != HAL_OK) { Error_Handler(); }

    TIM_OC_InitTypeDef oc = {0};
    oc.OCMode     = TIM_OCMODE_PWM1;
    oc.Pulse      = 0;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_PWM_ConfigChannel(&htim4, &oc, TIM_CHANNEL_4) != HAL_OK) { Error_Handler(); }
}

/* Switch the shared SPI4 clock mode */
void sensors_spi_set_mode(uint32_t cpol, uint32_t cpha)
{
    if (hspi4.Init.CLKPolarity == cpol && hspi4.Init.CLKPhase == cpha) return;
    hspi4.Init.CLKPolarity = cpol;
    hspi4.Init.CLKPhase    = cpha;
    HAL_SPI_Init(&hspi4);
}

void sensors_periph_init(void)
{
    cs_gpio_init();
    spi4_init();
    buzzer_tim_init();
}
