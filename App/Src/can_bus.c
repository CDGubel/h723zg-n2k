/**
 * @file    can_bus.c
 * @brief   FDCAN1 driver: classic CAN with 29-bit IDs, CAN FD in the
 *          CAN_FD_TEST build. See can_bus.h.
 *
 * Two builds (CMake option CAN_TRANSCEIVER, see CMakeLists.txt):
 *
 *   OFF (default)  FDCAN1 stays in internal loopback, as CubeMX sets it in
 *                  fdcan.c. Nothing goes out on PD1. The transceiver's EN
 *                  and NSTB are held low: Stand-by, off the bus.
 *   ON             FDCAN1 is switched to normal mode here and the
 *                  transceiver is put in Normal mode (EN = NSTB = 1). The
 *                  board then sends on the real bus.
 *
 * A second option, CAN_FD_TEST, switches FDCAN1 to CAN FD with bit rate
 * switching: 500 kbit/s in the arbitration phase, 2 Mbit/s in the data
 * phase, 64-byte Message RAM elements and transmitter delay compensation.
 * It works with either CAN_TRANSCEIVER setting.
 *
 * Transceiver: MikroE CAN FD Click (TLE9252V) on the Nucleo's CN9:
 *   PD1 FDCAN1_TX -> TxD   PD0 FDCAN1_RX <- RxD
 *   PG0 -> EN (Click CS)    PG1 -> NSTB (Click RST)
 */
#include "can_bus.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os2.h"

#include "fdcan.h"   /* hfdcan1, configured by CubeMX */
#include "tim.h"     /* htim2: 1 MHz free-running */

#ifndef CAN_TRANSCEIVER
#define CAN_TRANSCEIVER 0
#endif

/* Frames buffered between the interrupt and the reader. An FD frame is 76
 * bytes in the queue instead of 20, so the FD build keeps fewer. */
#if CAN_FD_TEST
#define RX_QUEUE_LEN  16u
#else
#define RX_QUEUE_LEN  64u
#endif

#if CAN_FD_TEST
/* CAN FD timing from the 80 MHz kernel clock (PLL2Q). The same prescaler in
 * both phases (40 MHz, 25 ns per tq), as CiA 601-3 recommends.
 *   Arbitration: 1 + 69 + 10 = 80 tq -> 500 kbit/s, sample point 87.5 %
 *   Data:        1 + 14 +  5 = 20 tq -> 2 Mbit/s,  sample point 75 %
 * SJW = phase segment 2 in both phases. */
#define FD_NOM_PRESCALER   2u
#define FD_NOM_SEG1       69u
#define FD_NOM_SEG2       10u
#define FD_NOM_SJW        10u
#define FD_DATA_PRESCALER  2u
#define FD_DATA_SEG1      14u
#define FD_DATA_SEG2       5u
#define FD_DATA_SJW        5u
/* Transmitter delay compensation: the controller checks its own data-phase
 * bits at (measured loop delay + offset). Offset = DataPrescaler x
 * DataTimeSeg1 kernel clock periods, close to the data-phase sample point
 * (the value ST's FDCAN examples use). */
#define FD_TDC_OFFSET     (FD_DATA_PRESCALER * FD_DATA_SEG1)
#define FD_TDC_FILTER      0u
#endif

/* Data bytes for each DLC code 0..15. */
static const uint8_t dlc_bytes[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64 };

/* TLE9252V mode pins. Both have pull-downs in the transceiver, so it is in
 * Stand-by until these are driven high. */
#define XCVR_PORT      GPIOG
#define XCVR_EN_PIN    GPIO_PIN_0   /* CN9 pin 29, Click CS  */
#define XCVR_NSTB_PIN  GPIO_PIN_1   /* CN9 pin 30, Click RST */

static osMessageQueueId_t rx_queue = NULL;
static osMutexId_t        tx_mutex = NULL;
static volatile can_stats_t stats;

/* ------------------------------------------------------------------------- */

/* EN and NSTB as push-pull outputs, both low: transceiver in Stand-by. */
static void xcvr_pins_init(void)
{
  GPIO_InitTypeDef pin = {0};

  __HAL_RCC_GPIOG_CLK_ENABLE();
  HAL_GPIO_WritePin(XCVR_PORT, XCVR_EN_PIN | XCVR_NSTB_PIN, GPIO_PIN_RESET);
  pin.Pin   = XCVR_EN_PIN | XCVR_NSTB_PIN;
  pin.Mode  = GPIO_MODE_OUTPUT_PP;
  pin.Pull  = GPIO_NOPULL;
  pin.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(XCVR_PORT, &pin);
}

int can_bus_transceiver_on(void)
{
  return (HAL_GPIO_ReadPin(XCVR_PORT, XCVR_EN_PIN) == GPIO_PIN_SET) &&
         (HAL_GPIO_ReadPin(XCVR_PORT, XCVR_NSTB_PIN) == GPIO_PIN_SET);
}

int can_bus_start(void)
{
  FDCAN_FilterTypeDef filter = {0};

  xcvr_pins_init();

#if CAN_TRANSCEIVER || CAN_FD_TEST
  /* fdcan.c (CubeMX) sets classic CAN in internal loopback. HAL_FDCAN_Init()
   * run again applies the changes below: it clears the TEST/MON/LBCK bits,
   * sets the frame format and timing, and lays out the Message RAM again.
   * The peripheral is still in INIT, so nothing has been sent yet. */
#if CAN_TRANSCEIVER
  hfdcan1.Init.Mode = FDCAN_MODE_NORMAL;
#endif
#if CAN_FD_TEST
  hfdcan1.Init.FrameFormat          = FDCAN_FRAME_FD_BRS;
  hfdcan1.Init.NominalPrescaler     = FD_NOM_PRESCALER;
  hfdcan1.Init.NominalTimeSeg1      = FD_NOM_SEG1;
  hfdcan1.Init.NominalTimeSeg2      = FD_NOM_SEG2;
  hfdcan1.Init.NominalSyncJumpWidth = FD_NOM_SJW;
  hfdcan1.Init.DataPrescaler        = FD_DATA_PRESCALER;
  hfdcan1.Init.DataTimeSeg1         = FD_DATA_SEG1;
  hfdcan1.Init.DataTimeSeg2         = FD_DATA_SEG2;
  hfdcan1.Init.DataSyncJumpWidth    = FD_DATA_SJW;
  /* 64-byte elements: 18 words each. 32 Rx + 16 Tx + 1 filter = 866 of the
   * 2560 Message RAM words. */
  hfdcan1.Init.RxFifo0ElmtSize      = FDCAN_DATA_BYTES_64;
  hfdcan1.Init.TxElmtSize           = FDCAN_DATA_BYTES_64;
#endif
  if (HAL_FDCAN_Init(&hfdcan1) != HAL_OK)
  {
    return -1;
  }
#endif

#if CAN_FD_TEST
  if ((HAL_FDCAN_ConfigTxDelayCompensation(&hfdcan1, FD_TDC_OFFSET, FD_TDC_FILTER) != HAL_OK) ||
      (HAL_FDCAN_EnableTxDelayCompensation(&hfdcan1) != HAL_OK))
  {
    return -1;
  }
#endif

  rx_queue = osMessageQueueNew(RX_QUEUE_LEN, sizeof(can_frame_t), NULL);
  tx_mutex = osMutexNew(NULL);
  if ((rx_queue == NULL) || (tx_mutex == NULL))
  {
    return -1;
  }

  /* Timestamps first, so the very first frame gets a valid one. */
  if (HAL_TIM_Base_Start(&htim2) != HAL_OK)
  {
    return -1;
  }

  /* Filter element 0: every extended ID into Rx FIFO 0. */
  filter.IdType       = FDCAN_EXTENDED_ID;
  filter.FilterIndex  = 0;
  filter.FilterType   = FDCAN_FILTER_RANGE_NO_EIDM;
  filter.FilterConfig = FDCAN_FILTER_TO_RXFIFO0;
  filter.FilterID1    = 0x00000000u;
  filter.FilterID2    = 0x1FFFFFFFu;
  if (HAL_FDCAN_ConfigFilter(&hfdcan1, &filter) != HAL_OK)
  {
    return -1;
  }

  /* Everything the filter did not take is rejected: standard IDs (not used
   * by NMEA 2000) and remote frames. */
  if (HAL_FDCAN_ConfigGlobalFilter(&hfdcan1, FDCAN_REJECT, FDCAN_REJECT,
                                   FDCAN_REJECT_REMOTE, FDCAN_REJECT_REMOTE) != HAL_OK)
  {
    return -1;
  }

  if (HAL_FDCAN_ActivateNotification(&hfdcan1,
                                     FDCAN_IT_RX_FIFO0_NEW_MESSAGE |
                                     FDCAN_IT_RX_FIFO0_MESSAGE_LOST |
                                     FDCAN_IT_ERROR_WARNING |
                                     FDCAN_IT_ERROR_PASSIVE |
                                     FDCAN_IT_BUS_OFF,
                                     0) != HAL_OK)
  {
    return -1;
  }

#if CAN_TRANSCEIVER
  /* Transceiver to Normal mode before the controller joins the bus. While
   * FDCAN1 is in INIT its TX pin is recessive, so nothing is sent yet. The
   * TLE9252V needs well under 1 ms to change mode. */
  HAL_GPIO_WritePin(XCVR_PORT, XCVR_EN_PIN | XCVR_NSTB_PIN, GPIO_PIN_SET);
  HAL_Delay(1);
#endif

  if (HAL_FDCAN_Start(&hfdcan1) != HAL_OK)
  {
    return -1;
  }
  return 0;
}

/* ------------------------------------------------------------------------- */

int can_bus_send(uint32_t id, const uint8_t *data, uint8_t len)
{
  return can_bus_send_fd(id, data, len, 0u);
}

int can_bus_send_fd(uint32_t id, const uint8_t *data, uint8_t len, uint8_t flags)
{
  FDCAN_TxHeaderTypeDef hdr = {0};
  uint8_t buf[CAN_MAX_DATA] = {0};
  uint32_t dlc;
  int result = -1;

  if (((flags & CAN_FLAG_FD) == 0u) && ((flags & CAN_FLAG_BRS) != 0u))
  {
    return -1;                                  /* BRS exists only in FD frames */
  }
  if (((flags & CAN_FLAG_FD) != 0u) && (CAN_FD_TEST == 0))
  {
    return -1;                                  /* FD is off in this build */
  }
  for (dlc = 0u; dlc < 16u; dlc++)
  {
    if (dlc_bytes[dlc] == len)
    {
      break;
    }
  }
  if ((dlc == 16u) || (len > CAN_MAX_DATA) || (((flags & CAN_FLAG_FD) == 0u) && (len > 8u)))
  {
    return -1;
  }
  if (len > 0u)
  {
    memcpy(buf, data, len);
  }

  hdr.Identifier          = id & 0x1FFFFFFFu;
  hdr.IdType              = FDCAN_EXTENDED_ID;
  hdr.TxFrameType         = FDCAN_DATA_FRAME;
  hdr.DataLength          = dlc;              /* FDCAN_DLC_BYTES_x is the DLC code 0..15 */
  hdr.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
  hdr.BitRateSwitch       = ((flags & CAN_FLAG_BRS) != 0u) ? FDCAN_BRS_ON : FDCAN_BRS_OFF;
  hdr.FDFormat            = ((flags & CAN_FLAG_FD) != 0u) ? FDCAN_FD_CAN : FDCAN_CLASSIC_CAN;
  hdr.TxEventFifoControl  = FDCAN_NO_TX_EVENTS;
  hdr.MessageMarker       = 0;

  (void)osMutexAcquire(tx_mutex, osWaitForever);
  if (HAL_FDCAN_GetTxFifoFreeLevel(&hfdcan1) == 0u)
  {
    stats.tx_fifo_full++;
  }
  else if (HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan1, &hdr, buf) == HAL_OK)
  {
    stats.tx_frames++;
    result = 0;
  }
  (void)osMutexRelease(tx_mutex);
  return result;
}

int can_bus_receive(can_frame_t *frame, uint32_t timeout_ms)
{
  return (osMessageQueueGet(rx_queue, frame, NULL, timeout_ms) == osOK) ? 0 : -1;
}

/* ------------------------------------------------------------------------- */

void can_bus_get_stats(can_stats_t *out)
{
  FDCAN_ErrorCountersTypeDef ec = {0};

  taskENTER_CRITICAL();
  memcpy(out, (const void *)&stats, sizeof(*out));
  taskEXIT_CRITICAL();

  (void)HAL_FDCAN_GetErrorCounters(&hfdcan1, &ec);
  out->tec = (uint8_t)ec.TxErrorCnt;
  out->rec = (uint8_t)ec.RxErrorCnt;
}

void can_bus_get_timing(can_timing_t *t)
{
  uint32_t nbtp = hfdcan1.Instance->NBTP;
  uint32_t cccr = hfdcan1.Instance->CCCR;
  uint32_t test = hfdcan1.Instance->TEST;
  uint32_t tq_per_bit;

  t->kernel_hz = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_FDCAN);
  /* Every NBTP field holds (value - 1). */
  t->prescaler = ((nbtp & FDCAN_NBTP_NBRP_Msk)   >> FDCAN_NBTP_NBRP_Pos)   + 1u;
  t->seg1      = ((nbtp & FDCAN_NBTP_NTSEG1_Msk) >> FDCAN_NBTP_NTSEG1_Pos) + 1u;
  t->seg2      = ((nbtp & FDCAN_NBTP_NTSEG2_Msk) >> FDCAN_NBTP_NTSEG2_Pos) + 1u;
  t->sjw       = ((nbtp & FDCAN_NBTP_NSJW_Msk)   >> FDCAN_NBTP_NSJW_Pos)   + 1u;

  tq_per_bit = 1u + t->seg1 + t->seg2;                  /* sync segment is 1 tq */
  t->bitrate = t->kernel_hz / (t->prescaler * tq_per_bit);
  t->sample_permille = ((1u + t->seg1) * 1000u) / tq_per_bit;

  if (((cccr & FDCAN_CCCR_TEST) != 0u) && ((test & FDCAN_TEST_LBCK) != 0u))
  {
    t->mode = ((cccr & FDCAN_CCCR_MON) != 0u) ? "internal loopback" : "external loopback";
  }
  else if ((cccr & FDCAN_CCCR_MON) != 0u)
  {
    t->mode = "bus monitoring";
  }
  else if ((cccr & FDCAN_CCCR_ASM) != 0u)
  {
    t->mode = "restricted operation";
  }
  else
  {
    t->mode = "normal";
  }

  t->fd  = ((cccr & FDCAN_CCCR_FDOE) != 0u) ? 1u : 0u;
  t->brs = ((cccr & FDCAN_CCCR_BRSE) != 0u) ? 1u : 0u;
  if (t->fd != 0u)
  {
    uint32_t dbtp = hfdcan1.Instance->DBTP;
    uint32_t tdcr = hfdcan1.Instance->TDCR;

    /* DBTP fields hold (value - 1) too. TDCR fields are plain values. */
    t->data_prescaler = ((dbtp & FDCAN_DBTP_DBRP_Msk)   >> FDCAN_DBTP_DBRP_Pos)   + 1u;
    t->data_seg1      = ((dbtp & FDCAN_DBTP_DTSEG1_Msk) >> FDCAN_DBTP_DTSEG1_Pos) + 1u;
    t->data_seg2      = ((dbtp & FDCAN_DBTP_DTSEG2_Msk) >> FDCAN_DBTP_DTSEG2_Pos) + 1u;
    t->data_sjw       = ((dbtp & FDCAN_DBTP_DSJW_Msk)   >> FDCAN_DBTP_DSJW_Pos)   + 1u;
    t->tdc            = ((dbtp & FDCAN_DBTP_TDC) != 0u) ? 1u : 0u;
    t->tdc_offset     = (tdcr & FDCAN_TDCR_TDCO_Msk) >> FDCAN_TDCR_TDCO_Pos;
    t->tdc_filter     = (tdcr & FDCAN_TDCR_TDCF_Msk) >> FDCAN_TDCR_TDCF_Pos;

    tq_per_bit = 1u + t->data_seg1 + t->data_seg2;
    t->data_bitrate = t->kernel_hz / (t->data_prescaler * tq_per_bit);
    t->data_sample_permille = ((1u + t->data_seg1) * 1000u) / tq_per_bit;
  }
  else
  {
    t->tdc = 0u;
    t->data_prescaler = t->data_seg1 = t->data_seg2 = t->data_sjw = 0u;
    t->data_bitrate = t->data_sample_permille = 0u;
    t->tdc_offset = t->tdc_filter = 0u;
  }
}

void can_bus_get_protocol(can_protocol_t *p)
{
  uint32_t psr = hfdcan1.Instance->PSR;   /* reading resets LEC and DLEC to 7 */

  p->lec  = (uint8_t)((psr & FDCAN_PSR_LEC_Msk)  >> FDCAN_PSR_LEC_Pos);
  p->dlec = (uint8_t)((psr & FDCAN_PSR_DLEC_Msk) >> FDCAN_PSR_DLEC_Pos);
  p->tdcv = (uint8_t)((psr & FDCAN_PSR_TDCV_Msk) >> FDCAN_PSR_TDCV_Pos);
  {
    /* RM0468: TDCV is the position of the secondary sample point, i.e. the
     * measured TX-to-RX delay plus the offset TDCR.TDCO. */
    uint8_t tdco = (uint8_t)((hfdcan1.Instance->TDCR & FDCAN_TDCR_TDCO_Msk) >> FDCAN_TDCR_TDCO_Pos);
    p->delay = (p->tdcv >= tdco) ? (uint8_t)(p->tdcv - tdco) : 0u;
  }
}

const char *can_bus_error_name(uint8_t code)
{
  static const char *const names[8] = { "none", "stuff", "form", "ack", "bit1", "bit0", "crc", "-" };
  return names[code & 7u];
}

uint32_t can_bus_time_us(void)
{
  return TIM2->CNT;
}

/* --------------------------- interrupt context --------------------------- */

void HAL_FDCAN_RxFifo0Callback(FDCAN_HandleTypeDef *hfdcan, uint32_t RxFifo0ITs)
{
  /* One timestamp per interrupt: read first, before draining the FIFO. */
  uint32_t now = TIM2->CNT;
  FDCAN_RxHeaderTypeDef hdr;
  /* The HAL copies DLCtoBytes[DLC] bytes -- up to 64 for DLC 9..15, which is
   * legal on classic CAN and means 8 bytes. Receive into a 64-byte buffer. */
  uint8_t raw[64];
  can_frame_t frame;

  if (hfdcan->Instance != FDCAN1)
  {
    return;
  }

  if ((RxFifo0ITs & FDCAN_IT_RX_FIFO0_MESSAGE_LOST) != 0u)
  {
    stats.rx_fifo_lost++;
  }

  if ((RxFifo0ITs & FDCAN_IT_RX_FIFO0_NEW_MESSAGE) != 0u)
  {
    while (HAL_FDCAN_GetRxFifoFillLevel(hfdcan, FDCAN_RX_FIFO0) > 0u)
    {
      if (HAL_FDCAN_GetRxMessage(hfdcan, FDCAN_RX_FIFO0, &hdr, raw) != HAL_OK)
      {
        break;
      }
      if ((hdr.IdType != FDCAN_EXTENDED_ID) || (hdr.RxFrameType != FDCAN_DATA_FRAME))
      {
        stats.rx_ignored++;
        continue;
      }

      frame.t_us  = now;
      frame.id    = hdr.Identifier;
      frame.flags = 0u;
      if (hdr.FDFormat == FDCAN_FD_CAN)
      {
        frame.flags |= CAN_FLAG_FD;
        frame.len    = dlc_bytes[hdr.DataLength & 0x0Fu];
      }
      else
      {
        frame.len = (hdr.DataLength > 8u) ? 8u : (uint8_t)hdr.DataLength;
      }
      if (hdr.BitRateSwitch == FDCAN_BRS_ON)
      {
        frame.flags |= CAN_FLAG_BRS;
      }
      if (hdr.ErrorStateIndicator == FDCAN_ESI_PASSIVE)
      {
        frame.flags |= CAN_FLAG_ESI;
      }
      if (frame.len > CAN_MAX_DATA)
      {
        frame.len = CAN_MAX_DATA;   /* FD frame in the classic build: cannot happen, FDOE is off */
      }
      memcpy(frame.data, raw, sizeof(frame.data));

      if (osMessageQueuePut(rx_queue, &frame, 0, 0) == osOK)
      {
        stats.rx_frames++;
      }
      else
      {
        stats.rx_queue_full++;
      }
    }
  }
}

void HAL_FDCAN_ErrorStatusCallback(FDCAN_HandleTypeDef *hfdcan, uint32_t ErrorStatusITs)
{
  if (hfdcan->Instance != FDCAN1)
  {
    return;
  }

  if ((ErrorStatusITs & FDCAN_IT_ERROR_WARNING) != 0u)
  {
    stats.err_warning++;
  }
  if ((ErrorStatusITs & FDCAN_IT_ERROR_PASSIVE) != 0u)
  {
    stats.err_passive++;
  }
  if ((ErrorStatusITs & FDCAN_IT_BUS_OFF) != 0u)
  {
    stats.bus_off++;
    /* Bus-off sets CCCR.INIT. Clearing it restarts the controller, which then
     * waits for 129 x 11 recessive bits before joining the bus again (the
     * recovery sequence the CAN standard requires). */
    CLEAR_BIT(hfdcan->Instance->CCCR, FDCAN_CCCR_INIT);
  }
}
