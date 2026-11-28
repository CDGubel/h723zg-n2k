/**
 * @file    can_loopback.c
 * @brief   Phase 1 test: FDCAN1 in internal loopback sends one frame a second
 *          and checks that the same ID and data come back through the Rx FIFO.
 *
 * Console output, one line per frame:
 *
 *   can #12 tx 19F51323 [8] 0C 0D 0E 0F 10 11 12 13 -> rx 19F51323 [8] ... 540 us OK
 *
 * The time is from just before the frame enters the Tx FIFO to the RX
 * interrupt. In loopback the frame is still clocked out at the nominal bit
 * rate, so this time is mostly the frame's length on the wire: a check on the
 * bit timing, not just on the logic.
 */
#include "can_loopback.h"

#include <string.h>

#include "cmsis_os2.h"
#include "can_bus.h"
#include "console.h"

#define TEST_PERIOD_MS     1000u
#define RX_TIMEOUT_MS      100u
#define STATS_EVERY        10u   /* print the counters every N frames */

/* Cycle through IDs that exercise all 29 bits, both extremes included. */
static const uint32_t test_ids[] = {
  0x19F51323u,   /* the example ID from the kickoff brief */
  0x1FFFFFFFu,   /* all ones */
  0x00000000u,   /* all zeros */
  0x0CF00400u,   /* a typical J1939-style ID */
};

static const osThreadAttr_t loopback_attr = {
  .name       = "canLoopback",
  .stack_size = 1024 * 4,
  .priority   = (osPriority_t)osPriorityNormal,
};

/* "01 02 03" into hex (at least 3 * 8 bytes). */
static void to_hex(char *hex, uint8_t len, const uint8_t *data)
{
  static const char digits[] = "0123456789ABCDEF";
  uint32_t i;

  for (i = 0; i < len; i++)
  {
    hex[3 * i]     = digits[data[i] >> 4];
    hex[3 * i + 1] = digits[data[i] & 0x0Fu];
    hex[3 * i + 2] = ' ';
  }
  hex[(len > 0u) ? (3u * len - 1u) : 0u] = '\0';
}

static void print_timing(void)
{
  can_timing_t t;

  can_bus_get_timing(&t);
  rt_printf("FDCAN1 | mode %s | kernel %lu Hz / prescaler %lu = %lu Hz tq clock\r\n",
            t.mode, (unsigned long)t.kernel_hz, (unsigned long)t.prescaler,
            (unsigned long)(t.kernel_hz / t.prescaler));
  rt_printf("FDCAN1 | 1 + %lu + %lu = %lu tq per bit | %lu bit/s | sample point %lu.%lu %% | SJW %lu\r\n",
            (unsigned long)t.seg1, (unsigned long)t.seg2,
            (unsigned long)(1u + t.seg1 + t.seg2), (unsigned long)t.bitrate,
            (unsigned long)(t.sample_permille / 10u), (unsigned long)(t.sample_permille % 10u),
            (unsigned long)t.sjw);
}

static void print_stats(uint32_t ok, uint32_t bad, uint32_t lost)
{
  can_stats_t s;

  can_bus_get_stats(&s);
  rt_printf("can stats | ok %lu bad %lu no-reply %lu | tx %lu rx %lu | fifo lost %lu queue full %lu "
            "ignored %lu tx full %lu | TEC %u REC %u | warn %lu passive %lu bus-off %lu | stack %lu B\r\n",
            (unsigned long)ok, (unsigned long)bad, (unsigned long)lost,
            (unsigned long)s.tx_frames, (unsigned long)s.rx_frames,
            (unsigned long)s.rx_fifo_lost, (unsigned long)s.rx_queue_full,
            (unsigned long)s.rx_ignored, (unsigned long)s.tx_fifo_full,
            (unsigned)s.tec, (unsigned)s.rec,
            (unsigned long)s.err_warning, (unsigned long)s.err_passive,
            (unsigned long)s.bus_off,
            (unsigned long)osThreadGetStackSpace(osThreadGetId()));
}

static void loopback_task(void *argument)
{
  uint32_t seq = 0;
  uint32_t ok = 0, bad = 0, no_reply = 0;

  (void)argument;

  print_timing();

  for (;;)
  {
    uint32_t id = test_ids[seq % (sizeof(test_ids) / sizeof(test_ids[0]))];
    uint8_t len = 8;
    uint8_t data[8];
    can_frame_t rx;
    uint32_t t_tx;
    uint32_t i;

    for (i = 0; i < len; i++)
    {
      data[i] = (uint8_t)(seq + i);
    }

    /* Anything left over (a late reply) would be taken for this frame's. */
    while (can_bus_receive(&rx, 0) == 0) { }

    t_tx = can_bus_time_us();
    if (can_bus_send(id, data, len) != 0)
    {
      rt_printf("can #%lu tx %08lX: send failed\r\n", (unsigned long)seq, (unsigned long)id);
      bad++;
    }
    else if (can_bus_receive(&rx, RX_TIMEOUT_MS) != 0)
    {
      rt_printf("can #%lu tx %08lX: no frame back within %u ms\r\n",
                (unsigned long)seq, (unsigned long)id, (unsigned)RX_TIMEOUT_MS);
      no_reply++;
    }
    else
    {
      int match = (rx.id == id) && (rx.len == len) && (memcmp(rx.data, data, len) == 0);
      char tx_hex[3 * 8], rx_hex[3 * 8];

      if (match) { ok++; } else { bad++; }

      to_hex(tx_hex, len, data);
      to_hex(rx_hex, rx.len, rx.data);
      rt_printf("can #%lu tx %08lX [%u] %s -> rx %08lX [%u] %s %lu us %s\r\n",
                (unsigned long)seq,
                (unsigned long)id, (unsigned)len, tx_hex,
                (unsigned long)rx.id, (unsigned)rx.len, rx_hex,
                (unsigned long)(rx.t_us - t_tx), match ? "OK" : "MISMATCH");
    }

    seq++;
    if ((seq % STATS_EVERY) == 0u)
    {
      print_stats(ok, bad, no_reply);
    }

    osDelay(TEST_PERIOD_MS);
  }
}

void can_loopback_start(void)
{
  (void)osThreadNew(loopback_task, NULL, &loopback_attr);
}
