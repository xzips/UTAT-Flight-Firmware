/* BUILD-ONLY PLACEHOLDER (untested, never flashed): - Blinks DEBUG_LED at 1 Hz to prove boot */
#include "main.h"
#include "board.h"
#include "can_link.h"
#include "rt_proto.h"

void SystemClock_Config(void);

static volatile bool s_armed;
static volatile bool s_firing;

static void gpio_init(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    IGN_OUT_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    g.Pin   = DEBUG_LED_PIN; HAL_GPIO_Init(DEBUG_LED_PORT, &g);
    g.Pin   = IGN_OUT_PIN;   HAL_GPIO_Init(IGN_OUT_PORT,   &g);
    HAL_GPIO_WritePin(IGN_OUT_PORT, IGN_OUT_PIN, GPIO_PIN_RESET);
}

static void handle_can(uint32_t id, const uint8_t *data, uint8_t len)
{
    (void)data; (void)len;
    rt_can_id_t f = rt_can_id_unpack(id);
    if (f.kind != RT_BOARD_IMC) return;
    switch (f.msg) {
    case RT_MSG_IGN_ARM:     s_armed = true;  break;
    case RT_MSG_IGN_DISARM:  s_armed = false; s_firing = false; break;
    case RT_MSG_IGN_FIRE:    if (s_armed) s_firing = true; break;
    default: break;
    }
    HAL_GPIO_WritePin(IGN_OUT_PORT, IGN_OUT_PIN, (s_armed && s_firing) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    gpio_init();
    can_link_init();

    uint32_t last_hb = 0;
    uint8_t  seq = 0;
    for (;;) {
        uint32_t id; uint8_t data[8]; uint8_t len;
        while (can_link_recv(&id, data, &len)) handle_can(id, data, len);

        uint32_t now = HAL_GetTick();
        if ((now - last_hb) >= 1000) {
            last_hb = now;
            HAL_GPIO_TogglePin(DEBUG_LED_PORT, DEBUG_LED_PIN);
            rt_heartbeat_t hb = {
                .uptime_ms = now,
                .fw_version = (RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR,
                .board_id = 0,
                .flags = (uint8_t)((s_armed << 0) | (s_firing << 1)),
            };
            uint32_t hid = rt_can_id_pack(RT_MSG_HEARTBEAT, RT_BOARD_IMC, 0, 0, 0, seq++);
            can_link_send(hid, (uint8_t*)&hb, sizeof(hb));
        }
    }
}

void Error_Handler(void) { __disable_irq(); while (1) { __NOP(); } }
