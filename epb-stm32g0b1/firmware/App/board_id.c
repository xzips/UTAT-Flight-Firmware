/* The user has stated that the default behavior with no resistors fitted should be a low read, which matches "pull-down internally" */
#include "board_id.h"
#include "board.h"

static uint8_t s_board_id;

static GPIO_PinState read_pin_with_pulldown(GPIO_TypeDef *port, uint16_t pin)
{
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_PULLDOWN;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = pin;
    HAL_GPIO_Init(port, &g);
    for (volatile int i = 0; i < 200; ++i) { __NOP(); }
    return HAL_GPIO_ReadPin(port, pin);
}

void board_id_init(void)
{
    ID0_CLK_ENABLE();
    ID1_CLK_ENABLE();
    ID2_CLK_ENABLE();

    uint8_t b0 = (read_pin_with_pulldown(ID0_PORT, ID0_PIN) == GPIO_PIN_SET) ? 1u : 0u;
    uint8_t b1 = (read_pin_with_pulldown(ID1_PORT, ID1_PIN) == GPIO_PIN_SET) ? 1u : 0u;
    uint8_t b2 = (read_pin_with_pulldown(ID2_PORT, ID2_PIN) == GPIO_PIN_SET) ? 1u : 0u;

    s_board_id = (uint8_t)((b2 << 2) | (b1 << 1) | b0);
}

uint8_t board_id_get(void)
{
#ifdef EPB_BOARD_ID_FORCE
    /* Temporary bench override (see file header) */
    return (uint8_t)(EPB_BOARD_ID_FORCE);
#else
    return s_board_id;
#endif
}
