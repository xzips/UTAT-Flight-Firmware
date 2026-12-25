/* RX is polled (no IRQ): the main loop drains the RX FIFO each iteration, bounded to 16 frames/pass so the EPBs' ~1 kSPS ADC streams can't starve the FMC's own emits */
#include "can_link.h"
#include "board.h"

static FDCAN_HandleTypeDef hfdcan;

void Error_Handler(void);

static void can_pins_init(void)
{
    GPIO_InitTypeDef g = {0};
    CAN_GPIO_CLK_EN();
    g.Pin       = CAN_TX_PIN | CAN_RX_PIN;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_HIGH;
    g.Alternate = CAN_AF;
    HAL_GPIO_Init(CAN_TX_PORT, &g);
}

void can_link_init(void)
{
    CAN_FDCAN_CLK_ENABLE();
    can_pins_init();

    hfdcan.Instance = CAN_FDCAN;
    hfdcan.Init.FrameFormat         = FDCAN_FRAME_CLASSIC;
#if defined(CAN_LOOPBACK_INTERNAL)
    hfdcan.Init.Mode                = FDCAN_MODE_INTERNAL_LOOPBACK;
#elif defined(CAN_LOOPBACK_EXTERNAL)
    /* External loopback */
    hfdcan.Init.Mode                = FDCAN_MODE_EXTERNAL_LOOPBACK;
#else
    hfdcan.Init.Mode                = FDCAN_MODE_NORMAL;
#endif
    hfdcan.Init.AutoRetransmission  = ENABLE;
    hfdcan.Init.TransmitPause       = DISABLE;
    hfdcan.Init.ProtocolException   = DISABLE;
    hfdcan.Init.NominalPrescaler    = 1;
    hfdcan.Init.NominalSyncJumpWidth= 1;
    hfdcan.Init.NominalTimeSeg1     = 13;
    hfdcan.Init.NominalTimeSeg2     = 2;
    hfdcan.Init.DataPrescaler       = 1;
    hfdcan.Init.DataSyncJumpWidth   = 1;
    hfdcan.Init.DataTimeSeg1        = 13;
    hfdcan.Init.DataTimeSeg2        = 2;
    hfdcan.Init.StdFiltersNbr       = 0;
    hfdcan.Init.ExtFiltersNbr       = 1;
    hfdcan.Init.TxFifoQueueMode     = FDCAN_TX_FIFO_OPERATION;

    /* STM32H7 FDCAN requires explicit message-RAM allocation */
    hfdcan.Init.MessageRAMOffset    = 0;
    hfdcan.Init.RxFifo0ElmtsNbr     = 8;
    hfdcan.Init.RxFifo0ElmtSize     = FDCAN_DATA_BYTES_8;
    hfdcan.Init.RxFifo1ElmtsNbr     = 0;
    hfdcan.Init.RxFifo1ElmtSize     = FDCAN_DATA_BYTES_8;
    hfdcan.Init.RxBuffersNbr        = 0;
    hfdcan.Init.RxBufferSize        = FDCAN_DATA_BYTES_8;
    hfdcan.Init.TxEventsNbr         = 0;
    hfdcan.Init.TxBuffersNbr        = 0;
    hfdcan.Init.TxFifoQueueElmtsNbr = 8;
    hfdcan.Init.TxElmtSize          = FDCAN_DATA_BYTES_8;

    if (HAL_FDCAN_Init(&hfdcan) != HAL_OK) { Error_Handler(); }

    /* Accept-all filter on extended IDs into RX FIFO 0. */
    FDCAN_FilterTypeDef f = {0};
    f.IdType       = FDCAN_EXTENDED_ID;
    f.FilterIndex  = 0;
    f.FilterType   = FDCAN_FILTER_MASK;
    f.FilterConfig = FDCAN_FILTER_TO_RXFIFO0;
    f.FilterID1    = 0x00000000;   /* match any */
    f.FilterID2    = 0x00000000;   /* mask = 0  */
    if (HAL_FDCAN_ConfigFilter(&hfdcan, &f) != HAL_OK) { Error_Handler(); }

    HAL_FDCAN_ConfigGlobalFilter(&hfdcan,
                                 FDCAN_REJECT, FDCAN_REJECT,
                                 FDCAN_FILTER_REMOTE, FDCAN_FILTER_REMOTE);

    if (HAL_FDCAN_Start(&hfdcan) != HAL_OK) { Error_Handler(); }
}

bool can_link_send(uint32_t extId, const uint8_t *data, uint8_t len)
{
    if (len > 8) return false;
    FDCAN_TxHeaderTypeDef tx = {0};
    tx.Identifier          = extId & 0x1FFFFFFFu;
    tx.IdType              = FDCAN_EXTENDED_ID;
    tx.TxFrameType         = FDCAN_DATA_FRAME;
    tx.DataLength          = (uint32_t)len << 16;        /* DLC bits[19:16] */
    tx.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    tx.BitRateSwitch       = FDCAN_BRS_OFF;
    tx.FDFormat            = FDCAN_CLASSIC_CAN;
    tx.TxEventFifoControl  = FDCAN_NO_TX_EVENTS;
    tx.MessageMarker       = 0;
    /* HAL_FDCAN AddMessageToTxFifoQ encodes data length from DataLength using FDCAN_DLC_BYTES_0..8 macros */
    static const uint32_t dlc[9] = {
        FDCAN_DLC_BYTES_0, FDCAN_DLC_BYTES_1, FDCAN_DLC_BYTES_2, FDCAN_DLC_BYTES_3,
        FDCAN_DLC_BYTES_4, FDCAN_DLC_BYTES_5, FDCAN_DLC_BYTES_6, FDCAN_DLC_BYTES_7,
        FDCAN_DLC_BYTES_8
    };
    tx.DataLength = dlc[len];

    return HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan, &tx, (uint8_t*)data) == HAL_OK;
}

/* Force bus-off recovery */
void can_link_recover(void)
{
    uint32_t psr = hfdcan.Instance->PSR;
    if (psr & FDCAN_PSR_BO) {
        hfdcan.Instance->CCCR &= ~FDCAN_CCCR_INIT;
    }
}

bool can_link_recv(uint32_t *extId, uint8_t *data, uint8_t *len)
{
    if (HAL_FDCAN_GetRxFifoFillLevel(&hfdcan, FDCAN_RX_FIFO0) == 0) {
        return false;
    }
    FDCAN_RxHeaderTypeDef rx;
    if (HAL_FDCAN_GetRxMessage(&hfdcan, FDCAN_RX_FIFO0, &rx, data) != HAL_OK) {
        return false;
    }
    *extId = rx.Identifier & 0x1FFFFFFFu;
    /* HAL_FDCAN_GetRxMessage already shifts the DLC nibble down to a raw byte count (0..8 for classic CAN), unlike the TX side where DataLength uses the FDCAN_DLC_BYTES_n macros */
    *len = (rx.DataLength <= 8u) ? (uint8_t)rx.DataLength : 8u;
    return true;
}
