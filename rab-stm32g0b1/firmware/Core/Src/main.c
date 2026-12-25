/* RAB main, MVP scaffold */
#include "main.h"
#include "board.h"

void SystemClock_Config(void);

static UART_HandleTypeDef hlink;

static void link_init(void)
{
    LINK_UART_GPIO_CLK_EN();
    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = LINK_UART_AF;
    g.Pin       = LINK_UART_TX_PIN | LINK_UART_RX_PIN;
    HAL_GPIO_Init(LINK_UART_PORT, &g);

    LINK_UART_CLK_ENABLE();
    hlink.Instance        = LINK_UART;
    hlink.Init.BaudRate   = LINK_UART_BAUD;
    hlink.Init.WordLength = UART_WORDLENGTH_8B;
    hlink.Init.StopBits   = UART_STOPBITS_1;
    hlink.Init.Parity     = UART_PARITY_NONE;
    hlink.Init.Mode       = UART_MODE_TX_RX;
    hlink.Init.HwFlowCtl  = UART_HWCONTROL_NONE;
    hlink.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&hlink) != HAL_OK) Error_Handler();
}

static void gpio_init(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    DEPLOY_OUT_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = DEBUG_LED_PIN;  HAL_GPIO_Init(DEBUG_LED_PORT, &g);
    g.Pin   = DEPLOY_OUT_PIN; HAL_GPIO_Init(DEPLOY_OUT_PORT, &g);
    HAL_GPIO_WritePin(DEPLOY_OUT_PORT, DEPLOY_OUT_PIN, GPIO_PIN_RESET);
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    gpio_init();
    link_init();

    uint32_t last = 0;
    for (;;) {
        uint8_t b;
        while (HAL_UART_Receive(&hlink, &b, 1, 0) == HAL_OK) {
            HAL_UART_Transmit(&hlink, &b, 1, 10);   /* echo for bring-up */
        }
        uint32_t now = HAL_GetTick();
        if ((now - last) >= 1000) {
            last = now;
            HAL_GPIO_TogglePin(DEBUG_LED_PORT, DEBUG_LED_PIN);
        }
    }
}

void Error_Handler(void) { __disable_irq(); while (1) { __NOP(); } }
