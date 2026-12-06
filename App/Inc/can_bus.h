/**
 * @file    can_bus.h
 * @brief   FDCAN1 driver for classic CAN with 29-bit IDs (NMEA 2000).
 *
 * The RX interrupt timestamps each frame with TIM2 (1 MHz, free-running) and
 * pushes it into a FreeRTOS queue. Tasks read frames with can_bus_receive().
 * The peripheral itself (pins, bit timing, Message RAM, mode) is configured by
 * CubeMX in Core/Src/fdcan.c; this module only starts and uses it, and in
 * the CAN_TRANSCEIVER build switches it from internal loopback to normal
 * mode (see can_bus.c).
 */
#ifndef CAN_BUS_H
#define CAN_BUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** One received classic CAN frame with an extended (29-bit) ID. */
typedef struct
{
  uint32_t t_us;      /**< TIM2 count when the RX interrupt ran, in microseconds */
  uint32_t id;        /**< 29-bit identifier */
  uint8_t  len;       /**< data bytes, 0..8 */
  uint8_t  data[8];
} can_frame_t;

/** Counters. All of them only ever increase, except tec/rec. */
typedef struct
{
  uint32_t rx_frames;      /**< frames taken from the Rx FIFO and queued */
  uint32_t rx_queue_full;  /**< frames dropped: the software queue was full */
  uint32_t rx_fifo_lost;   /**< "message lost" events: the hardware Rx FIFO was full */
  uint32_t rx_ignored;     /**< standard-ID or remote frames (should be 0: filtered out) */
  uint32_t tx_frames;      /**< frames accepted into the Tx FIFO */
  uint32_t tx_fifo_full;   /**< can_bus_send() calls refused: Tx FIFO full */
  uint32_t err_warning;    /**< error warning status changes (entering or leaving) */
  uint32_t err_passive;    /**< error passive status changes (entering or leaving) */
  uint32_t bus_off;        /**< entries into bus-off (each followed by a restart) */
  uint8_t  tec;            /**< transmit error counter, read from the hardware */
  uint8_t  rec;            /**< receive error counter, read from the hardware */
} can_stats_t;

/** Bit timing as the hardware is actually set (read back from the registers). */
typedef struct
{
  uint32_t kernel_hz;      /**< FDCAN kernel clock */
  uint32_t prescaler;
  uint32_t seg1;           /**< NominalTimeSeg1 (prop + phase 1), in tq */
  uint32_t seg2;           /**< NominalTimeSeg2, in tq */
  uint32_t sjw;
  uint32_t bitrate;        /**< bit/s */
  uint32_t sample_permille;/**< sample point, 0.1 % units */
  const char *mode;        /**< "normal", "internal loopback", ... */
} can_timing_t;

/** Start TIM2 and FDCAN1. Call once, before or after the scheduler starts. 0 = ok.
 *  Also sets the transceiver's EN/NSTB pins: low in the loopback build, high
 *  (Normal mode) in the CAN_TRANSCEIVER build. */
int can_bus_start(void);

/** 1 when EN and NSTB are both high (transceiver in Normal mode), else 0. */
int can_bus_transceiver_on(void);

/** Queue one frame for transmission. len 0..8. 0 = ok, -1 = Tx FIFO full or error. */
int can_bus_send(uint32_t id, const uint8_t *data, uint8_t len);

/** Wait up to timeout_ms for a received frame. 0 = got one, -1 = timeout. */
int can_bus_receive(can_frame_t *frame, uint32_t timeout_ms);

/** Snapshot of the counters. */
void can_bus_get_stats(can_stats_t *stats);

/** Bit timing read back from the hardware. */
void can_bus_get_timing(can_timing_t *timing);

/** Current TIM2 count, 1 us per tick, wraps after about 71.6 minutes. */
uint32_t can_bus_time_us(void);

#ifdef __cplusplus
}
#endif

#endif /* CAN_BUS_H */
