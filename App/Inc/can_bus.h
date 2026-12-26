/**
 * @file    can_bus.h
 * @brief   FDCAN1 driver for classic CAN with 29-bit IDs (NMEA 2000), and
 *          CAN FD in the CAN_FD_TEST build.
 *
 * The RX interrupt timestamps each frame with TIM2 (1 MHz, free-running) and
 * pushes it into a FreeRTOS queue. Tasks read frames with can_bus_receive().
 * The peripheral itself (pins, bit timing, Message RAM, mode) is configured by
 * CubeMX in Core/Src/fdcan.c; this module only starts and uses it. In the
 * CAN_TRANSCEIVER build it switches FDCAN1 from internal loopback to normal
 * mode, and in the CAN_FD_TEST build to CAN FD with bit rate switching
 * (see can_bus.c).
 */
#ifndef CAN_BUS_H
#define CAN_BUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CAN_FD_TEST
#define CAN_FD_TEST 0
#endif

/** Largest data field a frame can hold: 64 in the CAN FD test build, else 8.
 *  The classic build keeps 8 so the RX queue stays small. */
#if CAN_FD_TEST
#define CAN_MAX_DATA 64u
#else
#define CAN_MAX_DATA 8u
#endif

/** can_frame_t.flags and the flags argument of can_bus_send_fd(). */
#define CAN_FLAG_FD   0x01u  /**< CAN FD frame (FDF bit) */
#define CAN_FLAG_BRS  0x02u  /**< data phase at the data bit rate (BRS bit) */
#define CAN_FLAG_ESI  0x04u  /**< received only: the sender was error passive */

/** One received frame with an extended (29-bit) ID. */
typedef struct
{
  uint32_t t_us;      /**< TIM2 count when the RX interrupt ran, in microseconds */
  uint32_t id;        /**< 29-bit identifier */
  uint8_t  len;       /**< data bytes: 0..8, or 12/16/20/24/32/48/64 for CAN FD */
  uint8_t  flags;     /**< CAN_FLAG_..., 0 for a classic frame */
  uint8_t  data[CAN_MAX_DATA];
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
  /* CAN FD (all 0 when FD is off) */
  uint8_t  fd;             /**< CCCR.FDOE: CAN FD frames allowed */
  uint8_t  brs;            /**< CCCR.BRSE: bit rate switching allowed */
  uint8_t  tdc;            /**< DBTP.TDC: transmitter delay compensation on */
  uint32_t data_prescaler;
  uint32_t data_seg1;      /**< DataTimeSeg1, in tq */
  uint32_t data_seg2;      /**< DataTimeSeg2, in tq */
  uint32_t data_sjw;
  uint32_t data_bitrate;   /**< bit/s in the data phase */
  uint32_t data_sample_permille;
  uint32_t tdc_offset;     /**< TDCR.TDCO, in kernel clock periods */
  uint32_t tdc_filter;     /**< TDCR.TDCF, in kernel clock periods */
} can_timing_t;

/** Protocol status (FDCAN PSR). Reading it resets the two error codes. */
typedef struct
{
  uint8_t lec;    /**< last error code, arbitration phase and classic frames (7 = none since last read) */
  uint8_t dlec;   /**< last error code in the data phase of a BRS frame (7 = none since last read) */
  uint8_t tdcv;   /**< PSR.TDCV: secondary sample point = measured delay + TDCR.TDCO, in kernel clock periods */
  uint8_t delay;  /**< measured transmitter delay (TDCV - TDCO), in kernel clock periods */
} can_protocol_t;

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

/** Queue one frame with flags (CAN_FLAG_FD, CAN_FLAG_BRS). len must be a
 *  valid length: 0..8, or 12/16/20/24/32/48/64 with CAN_FLAG_FD. FD frames
 *  work only in the CAN_FD_TEST build. 0 = ok, -1 = refused or Tx FIFO full. */
int can_bus_send_fd(uint32_t id, const uint8_t *data, uint8_t len, uint8_t flags);

/** Protocol status, read from the hardware. */
void can_bus_get_protocol(can_protocol_t *p);

/** Text for an LEC/DLEC value: "none", "stuff", "form", "ack", "bit1",
 *  "bit0", "crc", "-" (7, no change). */
const char *can_bus_error_name(uint8_t code);

/** Current TIM2 count, 1 us per tick, wraps after about 71.6 minutes. */
uint32_t can_bus_time_us(void);

#ifdef __cplusplus
}
#endif

#endif /* CAN_BUS_H */
