/**
 * @file    can_bus.c
 * @brief   FDCAN1 driver for classic CAN with 29-bit IDs. See can_bus.h.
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

#define RX_QUEUE_LEN  64u   /* frames buffered between the interrupt and the reader */

#ifndef CAN_TRANSCEIVER
#define CAN_TRANSCEIVER 0
#endif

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

#if CAN_TRANSCEIVER
  /* fdcan.c (CubeMX) sets internal loopback. HAL_FDCAN_Init() run again
   * clears the TEST/MON/LBCK bits and applies the new mode; the peripheral
   * is still in INIT, so nothing has been sent yet. */
  hfdcan1.Init.Mode = FDCAN_MODE_NORMAL;
  if (HAL_FDCAN_Init(&hfdcan1) != HAL_OK)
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
  FDCAN_TxHeaderTypeDef hdr = {0};
  uint8_t buf[8] = {0};
  int result = -1;

  if (len > 8u)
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
  hdr.DataLength          = len;              /* FDCAN_DLC_BYTES_n == n for n <= 8 */
  hdr.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
  hdr.BitRateSwitch       = FDCAN_BRS_OFF;
  hdr.FDFormat            = FDCAN_CLASSIC_CAN;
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

      frame.t_us = now;
      frame.id   = hdr.Identifier;
      frame.len  = (hdr.DataLength > 8u) ? 8u : (uint8_t)hdr.DataLength;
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
