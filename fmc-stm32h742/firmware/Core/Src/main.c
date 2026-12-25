/* FMC main Top-level dispatch */
#include "main.h"
#include "board.h"
#include "can_link.h"
#include "egse_uart.h"
#include "rt_proto.h"
#include "rt_time.h"
#include "fmc_sensors.h"
#include "buzzer.h"
#include "rfd_uart.h"
#include <string.h>

void SystemClock_Config(void);

/* Buzzer-melody command from the ground station (RT_MSG_FMC_BUZZER) */
static void handle_buzzer_cmd(const uint8_t *data, uint8_t len)
{
    if (len < sizeof(rt_fmc_buzzer_t)) return;
    rt_fmc_buzzer_t b;
    memcpy(&b, data, sizeof(b));
    switch (b.op) {
    case RT_BUZZER_OP_BEGIN: Buzzer_MelodyReset(); break;
    case RT_BUZZER_OP_NOTE:  Buzzer_MelodyAddNote(b.freq_hz, b.dur_ms); break;
    case RT_BUZZER_OP_PLAY:  Buzzer_MelodyPlay(); break;
    case RT_BUZZER_OP_STOP:  Buzzer_MelodyStop(); break;
    default: break;
    }
}

static void MPU_Config(void);
static void status_led_init(void);
static void heartbeat_tick(void);

#ifdef PA12_TOGGLE_TEST
/* Pure GPIO sanity check on PB13 (= CAN_TX_PIN = IC1 pin 52 = U1.1 TXD) */
static void pa12_toggle_test_run(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    g.Pin   = GPIO_PIN_13; HAL_GPIO_Init(GPIOB, &g);     /* PB13 = CAN_TX */
    g.Pin   = STATUS_LED_PIN; HAL_GPIO_Init(STATUS_LED_PORT, &g);
    for (;;) {
        GPIOB->BSRR = (1u << 13);                 /* PB13 high */
        HAL_GPIO_WritePin(STATUS_LED_PORT, STATUS_LED_PIN, GPIO_PIN_SET);
        HAL_Delay(1000);
        GPIOB->BSRR = (1u << (13 + 16));          /* PB13 low  */
        HAL_GPIO_WritePin(STATUS_LED_PORT, STATUS_LED_PIN, GPIO_PIN_RESET);
        HAL_Delay(1000);
    }
}
#endif

int main(void)
{
    MPU_Config();
    HAL_Init();
    SystemClock_Config();

#ifdef PA12_TOGGLE_TEST
    pa12_toggle_test_run();
#endif

    status_led_init();
    rt_time_init();          /* FMC is the global time master (1 MHz, TIM2) */
    can_link_init();
    egse_uart_init();

    /* Bring up the onboard sensors (SPI4 bus, GNSS UART/DMA, and each device) and start streaming RT_MSG_FMC_* telemetry to the ground station */
    fmc_sensors_init();

    Buzzer_Tone(2000, 60); HAL_Delay(40);
    Buzzer_Tone(2637, 60); HAL_Delay(40);
    Buzzer_Tone(3136, 90);
    HAL_GPIO_WritePin(STATUS_LED_PORT, STATUS_LED_PIN, GPIO_PIN_SET);
    HAL_Delay(100);
    HAL_GPIO_WritePin(STATUS_LED_PORT, STATUS_LED_PIN, GPIO_PIN_RESET);

    for (;;) {
        /* 1) Drain RS-422 RX, run framing FSM, forward complete frames to CAN. */
        uint8_t b;
        while (egse_uart_try_rx_byte(&b)) {
            egse_rx_feed(&b, 1);
        }
        uint32_t id;
        uint8_t  data[8];
        uint8_t  len;
        if (egse_frame_take(&id, data, &len)) {
            /* Discovery: announce ourselves over RS-422 and also forward the request to the CAN bus so the EPB / IMC / RAB get it */
            rt_can_id_t f = rt_can_id_unpack(id);
            if (f.msg == RT_MSG_FMC_BUZZER) {
                handle_buzzer_cmd(data, len);
            } else {
                if (f.msg == RT_MSG_DISCOVERY_REQ) {
                    rt_announce_t a = {
                        .board_kind   = RT_BOARD_FMC,
                        .board_id     = 0,
                        .num_channels = 0,
                        .num_sensors  = 0,
                        .fw_version   = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
                        .caps_mask    = 0,
                        .reserved     = 0,
                    };
                    uint32_t aid = rt_can_id_pack(RT_MSG_DISCOVERY_ANNOUNCE,
                                                  RT_BOARD_FMC, 0, 0, 0, (uint8_t)HAL_GetTick());
                    egse_frame_send(aid, (uint8_t *)&a, sizeof(a));
                }
                can_link_send(id, data, len);
            }
        }

        /* 2) Drain CAN RX, forward to RS-422 + RFD radio + SD log (telemetry) */
        for (int k = 0; k < 16 && can_link_recv(&id, data, &len); ++k) {
            fmc_downlink(id, data, len);
        }

        /* 3) Heartbeat / liveness. */
        heartbeat_tick();

        /* 4) Onboard sensors: drain GPS + emit due telemetry (self rate-limited). */
        fmc_sensors_task(HAL_GetTick());

        /* 5) Service the non-blocking TX FIFOs (ground-station link + radio) and advance any buzzer melody that is playing */
        egse_uart_tx_task();
        rfd_uart_task();
        Buzzer_MelodyTick(HAL_GetTick());
    }
}

/* Status LED + 1 Hz heartbeat */
static void status_led_init(void)
{
    STATUS_LED_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin   = STATUS_LED_PIN;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(STATUS_LED_PORT, &g);
}

static void heartbeat_tick(void)
{
    static uint32_t last_ms;
    static uint32_t last_led_ms;
    uint32_t now = HAL_GetTick();

#ifdef CAN_HAMMER
    /* HAMMER MODE: spam a frame as fast as the FIFO accepts one */
    if (now == last_ms) return;          /* one frame per ms tick */
    last_ms = now;
    if ((now - last_led_ms) >= 100) {    /* fast blink so we know we're hammering */
        last_led_ms = now;
        HAL_GPIO_TogglePin(STATUS_LED_PORT, STATUS_LED_PIN);
    }
    extern void can_link_recover(void);
    can_link_recover();
#else
    if ((now - last_ms) < 1000) return;
    last_ms = now;
    HAL_GPIO_TogglePin(STATUS_LED_PORT, STATUS_LED_PIN);
#endif

    rt_heartbeat_t hb = {
        .uptime_ms  = now,
        .fw_version = (uint16_t)((RT_PROTO_VERSION_MAJOR << 8) | RT_PROTO_VERSION_MINOR),
        .board_id   = 0,
        .flags      = 0,
    };
    uint32_t id = rt_can_id_pack(RT_MSG_HEARTBEAT, RT_BOARD_FMC, 0, 0, 0, (uint8_t)(now >> 0));
    can_link_send(id, (uint8_t*)&hb, sizeof(hb));
#ifndef CAN_HAMMER
    fmc_downlink(id, (uint8_t*)&hb, sizeof(hb));

    /* Global time sync */
    rt_time_sync_t ts = { .t_us = rt_time_global_us(), .reserved = 0 };
    uint32_t tsid = rt_can_id_pack(RT_MSG_TIME_SYNC, RT_BOARD_FMC, 0, 0, 0, (uint8_t)now);
    can_link_send(tsid, (uint8_t*)&ts, sizeof(ts));
    fmc_downlink(tsid, (uint8_t*)&ts, sizeof(ts));
#endif
}

/* MPU: M7 default, Strongly Ordered for first 512 MB block of address space to suppress speculative reads onto unmapped memory */
static void MPU_Config(void)
{
    MPU_Region_InitTypeDef r = {0};
    HAL_MPU_Disable();

    r.Enable           = MPU_REGION_ENABLE;
    r.Number           = MPU_REGION_NUMBER0;
    r.BaseAddress      = 0x00000000;
    r.Size             = MPU_REGION_SIZE_4GB;
    r.SubRegionDisable = 0x87;
    r.TypeExtField     = MPU_TEX_LEVEL0;
    r.AccessPermission = MPU_REGION_NO_ACCESS;
    r.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
    r.IsShareable      = MPU_ACCESS_SHAREABLE;
    r.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
    r.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&r);

    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

void Error_Handler(void)
{
    __disable_irq();
    STATUS_LED_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin = STATUS_LED_PIN; g.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(STATUS_LED_PORT, &g);
    while (1) {
        HAL_GPIO_TogglePin(STATUS_LED_PORT, STATUS_LED_PIN);
        for (volatile uint32_t i = 0; i < 500000; ++i) { __NOP(); }
    }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line) { (void)file; (void)line; }
#endif
