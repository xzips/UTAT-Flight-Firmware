#include "gnss_uart.h"
#include "main.h"
#include "stm32h7xx_hal.h"

void Error_Handler(void);

UART_HandleTypeDef huart3;
static DMA_HandleTypeDef hdma_usart3_rx;

/* The pin is left driven HIGH (released); it is never left low */
static void gnss_reset_pulse(void)
{
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = RST_GNSS_N_Pin;
    HAL_GPIO_WritePin(RST_GNSS_N_GPIO_Port, RST_GNSS_N_Pin, GPIO_PIN_RESET);
    HAL_GPIO_Init(RST_GNSS_N_GPIO_Port, &g);
    HAL_Delay(5);                                   /* hold in reset > 1 ms */
    HAL_GPIO_WritePin(RST_GNSS_N_GPIO_Port, RST_GNSS_N_Pin, GPIO_PIN_SET);
    HAL_Delay(50);                                  /* let the module boot */
}

void gnss_uart_init(void)
{
    gnss_reset_pulse();

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_USART3_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();

    /* PB10 = USART3_TX, PB11 = USART3_RX, both AF7. */
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = GPIO_AF7_USART3;
    g.Pin = GNSS_RX_H7_TX_Pin; HAL_GPIO_Init(GNSS_RX_H7_TX_GPIO_Port, &g);  /* PB10 TX */
    g.Pin = GNSS_TX_H7_RX_Pin; HAL_GPIO_Init(GNSS_TX_H7_RX_GPIO_Port, &g);  /* PB11 RX */

    /* RX DMA: DMA1 Stream0, request USART3_RX, circular peripheral->memory. */
    hdma_usart3_rx.Instance                 = DMA1_Stream0;
    hdma_usart3_rx.Init.Request             = DMA_REQUEST_USART3_RX;
    hdma_usart3_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_usart3_rx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_usart3_rx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_usart3_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart3_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_BYTE;
    hdma_usart3_rx.Init.Mode                = DMA_CIRCULAR;
    hdma_usart3_rx.Init.Priority            = DMA_PRIORITY_LOW;
    hdma_usart3_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_usart3_rx) != HAL_OK) { Error_Handler(); }
    __HAL_LINKDMA(&huart3, hdmarx, hdma_usart3_rx);

    /* USART3: 38400 8N1, the NEO-M9N factory default. APB1 = 64 MHz. */
    huart3.Instance                    = USART3;
    huart3.Init.BaudRate               = 38400;
    huart3.Init.WordLength             = UART_WORDLENGTH_8B;
    huart3.Init.StopBits               = UART_STOPBITS_1;
    huart3.Init.Parity                 = UART_PARITY_NONE;
    huart3.Init.Mode                   = UART_MODE_TX_RX;
    huart3.Init.HwFlowCtl              = UART_HWCONTROL_NONE;
    huart3.Init.OverSampling           = UART_OVERSAMPLING_16;
    huart3.Init.OneBitSampling         = UART_ONE_BIT_SAMPLE_DISABLE;
    huart3.Init.ClockPrescaler         = UART_PRESCALER_DIV1;
    huart3.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&huart3) != HAL_OK) { Error_Handler(); }

    HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
    HAL_NVIC_SetPriority(USART3_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(USART3_IRQn);
}

void DMA1_Stream0_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_usart3_rx);
}

void USART3_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart3);
}
