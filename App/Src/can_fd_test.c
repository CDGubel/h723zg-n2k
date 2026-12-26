/**
 * @file    can_fd_test.c
 * @brief   CAN FD test, built only with the CMake option CAN_FD_TEST=ON.
 *          Runs instead of the NMEA 2000 node.
 *
 * FDCAN1 runs CAN FD with bit rate switching (500 kbit/s arbitration,
 * 2 Mbit/s data, see can_bus.c). All frames have extended IDs and 64 bytes:
 *
 *   0x00FD0016  the board, once a second
 *   0x00FD0032  the PC (n2k-pc-tools)
 *   0x00FD0116  the board's echo of a frame from the PC: same data, same flags
 *
 * Data of every test frame: bytes 0..3 a counter (little-endian), byte i
 * (4..63) = counter + i, modulo 256. The receiver can check every byte.
 *
 * Console (COM10):
 *
 *   fd T hh:mm:ss.mmm 00FD0016 [64] FD BRS #<counter>             sent
 *   fd R hh:mm:ss.mmm 00FD0032 [64] FD BRS #<counter> data ok     received
 *   fd | tx ... | rx own ..., pc ... | ... | echoed ...         every 10 s
 *   fd | TEC ... REC ... | last error ... | TX-to-RX delay ... (... ns), TDCV ... | ...
 *
 * In loopback (CAN_TRANSCEIVER=OFF) the board receives its own frames, and
 * the first status line says whether they all came back intact.
 */
#include "can_fd_test.h"

#if CAN_FD_TEST

#include <string.h>

#include "cmsis_os2.h"
#include "stm32h7xx_hal.h"
#include "can_bus.h"
#include "console.h"

#define FD_ID_BOARD       0x00FD0016u
#define FD_ID_PC          0x00FD0032u
#define FD_ID_ECHO        0x00FD0116u
#define FD_LEN            64u
#define SEND_PERIOD_MS    1000u
#define STATUS_PERIOD_MS  10000u

static const osThreadAttr_t fd_attr = {
  .name       = "canFdTest",
  .stack_size = 1024 * 4,
  .priority   = (osPriority_t)osPriorityNormal,
};

static struct
{
  uint32_t sent, send_failed;
  uint32_t rx_own, rx_pc, rx_other;
  uint32_t not_fd, no_brs, bad_data;
  uint32_t echoed, echo_failed;
} n;

static void fill(uint8_t *d, uint32_t counter)
{
  uint32_t i;

  d[0] = (uint8_t)counter;
  d[1] = (uint8_t)(counter >> 8);
  d[2] = (uint8_t)(counter >> 16);
  d[3] = (uint8_t)(counter >> 24);
  for (i = 4u; i < FD_LEN; i++)
  {
    d[i] = (uint8_t)(counter + i);
  }
}

static uint32_t counter_of(const uint8_t *d)
{
  return (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 24);
}

static int data_ok(const can_frame_t *f)
{
  uint32_t c = counter_of(f->data);
  uint32_t i;

  if (f->len != FD_LEN)
  {
    return 0;
  }
  for (i = 4u; i < FD_LEN; i++)
  {
    if (f->data[i] != (uint8_t)(c + i))
    {
      return 0;
    }
  }
  return 1;
}

static void print_timing(void)
{
  can_timing_t t;

  can_bus_get_timing(&t);
  rt_printf("fd | FDCAN1 %s | kernel %lu Hz | CAN FD %s, bit rate switching %s\r\n",
            t.mode, (unsigned long)t.kernel_hz, t.fd ? "on" : "OFF", t.brs ? "on" : "OFF");
  rt_printf("fd | arbitration: prescaler %lu | 1 + %lu + %lu = %lu tq | %lu bit/s | sample point %lu.%lu %% | SJW %lu\r\n",
            (unsigned long)t.prescaler, (unsigned long)t.seg1, (unsigned long)t.seg2,
            (unsigned long)(1u + t.seg1 + t.seg2), (unsigned long)t.bitrate,
            (unsigned long)(t.sample_permille / 10u), (unsigned long)(t.sample_permille % 10u),
            (unsigned long)t.sjw);
  rt_printf("fd | data:        prescaler %lu | 1 + %lu + %lu = %lu tq | %lu bit/s | sample point %lu.%lu %% | SJW %lu\r\n",
            (unsigned long)t.data_prescaler, (unsigned long)t.data_seg1, (unsigned long)t.data_seg2,
            (unsigned long)(1u + t.data_seg1 + t.data_seg2), (unsigned long)t.data_bitrate,
            (unsigned long)(t.data_sample_permille / 10u), (unsigned long)(t.data_sample_permille % 10u),
            (unsigned long)t.data_sjw);
  rt_printf("fd | transmitter delay compensation %s | offset %lu | filter %lu (kernel clock periods)\r\n",
            t.tdc ? "on" : "OFF", (unsigned long)t.tdc_offset, (unsigned long)t.tdc_filter);
}

static void print_status(void)
{
  can_stats_t s;
  can_protocol_t p;
  uint32_t kernel_hz = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_FDCAN);

  can_bus_get_stats(&s);
  can_bus_get_protocol(&p);
  rt_printf("fd | tx %lu (failed %lu) | rx own %lu, pc %lu, other %lu | not FD %lu, no BRS %lu, bad data %lu | "
            "echoed %lu (failed %lu)\r\n",
            (unsigned long)n.sent, (unsigned long)n.send_failed,
            (unsigned long)n.rx_own, (unsigned long)n.rx_pc, (unsigned long)n.rx_other,
            (unsigned long)n.not_fd, (unsigned long)n.no_brs, (unsigned long)n.bad_data,
            (unsigned long)n.echoed, (unsigned long)n.echo_failed);
  rt_printf("fd | TEC %u REC %u bus-off %lu | last error arbitration %s, data %s | "
            "TX-to-RX delay %u (%lu ns), TDCV %u | tx full %lu, fifo lost %lu, queue full %lu\r\n",
            (unsigned)s.tec, (unsigned)s.rec, (unsigned long)s.bus_off,
            can_bus_error_name(p.lec), can_bus_error_name(p.dlec),
            (unsigned)p.delay, (unsigned long)(((uint64_t)p.delay * 1000000000u) / kernel_hz),
            (unsigned)p.tdcv,
            (unsigned long)s.tx_fifo_full, (unsigned long)s.rx_fifo_lost, (unsigned long)s.rx_queue_full);
}

/* One line per frame, in a single rt_printf() call so other tasks' lines
 * cannot land in the middle of it. Time since boot as hh:mm:ss.mmm, like the n2k lines. */
static void print_frame(char dir, const can_frame_t *f, const char *note)
{
  uint32_t ms = HAL_GetTick();

  rt_printf("fd %c %02lu:%02lu:%02lu.%03lu %08lX [%u]%s%s%s #%lu%s\r\n",
            dir,
            (unsigned long)(ms / 3600000u), (unsigned long)((ms / 60000u) % 60u),
            (unsigned long)((ms / 1000u) % 60u), (unsigned long)(ms % 1000u),
            (unsigned long)f->id, (unsigned)f->len,
            (f->flags & CAN_FLAG_FD) ? " FD" : " classic",
            (f->flags & CAN_FLAG_BRS) ? " BRS" : "",
            (f->flags & CAN_FLAG_ESI) ? " ESI" : "",
            (unsigned long)((f->len >= 4u) ? counter_of(f->data) : 0u), note);
}

static void handle_rx(const can_frame_t *f)
{
  int ok = data_ok(f);

  if ((f->flags & CAN_FLAG_FD) == 0u)
  {
    n.not_fd++;
  }
  else if ((f->flags & CAN_FLAG_BRS) == 0u)
  {
    n.no_brs++;
  }
  if (!ok)
  {
    n.bad_data++;
  }

  if (f->id == FD_ID_BOARD)
  {
    n.rx_own++;
  }
  else if (f->id == FD_ID_PC)
  {
    n.rx_pc++;
  }
  else
  {
    n.rx_other++;
  }
  print_frame('R', f, ok ? " data ok" : " data BAD");

  /* Send a PC frame back unchanged, under the echo ID. */
  if ((f->id == FD_ID_PC) && ((f->flags & CAN_FLAG_FD) != 0u))
  {
    can_frame_t e = *f;

    e.id = FD_ID_ECHO;
    e.flags &= (uint8_t)(CAN_FLAG_FD | CAN_FLAG_BRS);
    if (can_bus_send_fd(e.id, e.data, e.len, e.flags) == 0)
    {
      n.echoed++;
      print_frame('T', &e, " (echo)");
    }
    else
    {
      n.echo_failed++;
    }
  }
}

static void fd_task(void *argument)
{
  uint32_t t_send, t_status;
  uint32_t counter = 1u;
  int loopback_checked = 0;
  can_timing_t t;

  (void)argument;

  print_timing();
  can_bus_get_timing(&t);

  t_send   = HAL_GetTick() + SEND_PERIOD_MS;
  t_status = HAL_GetTick() + STATUS_PERIOD_MS;

  for (;;)
  {
    can_frame_t f;
    uint32_t now = HAL_GetTick();

    if ((int32_t)(now - t_send) >= 0)
    {
      t_send += SEND_PERIOD_MS;
      f.id    = FD_ID_BOARD;
      f.len   = FD_LEN;
      f.flags = CAN_FLAG_FD | CAN_FLAG_BRS;
      fill(f.data, counter);
      if (can_bus_send_fd(f.id, f.data, f.len, f.flags) == 0)
      {
        n.sent++;
        print_frame('T', &f, "");
      }
      else
      {
        n.send_failed++;
        rt_printf("fd T #%lu: Tx FIFO full, not sent\r\n", (unsigned long)counter);
      }
      counter++;
    }

    if ((int32_t)(now - t_status) >= 0)
    {
      t_status += STATUS_PERIOD_MS;
      print_status();

      /* Internal loopback: every own frame should have come back intact,
       * as FD with BRS. The last one may still be in flight. */
      if (!loopback_checked && (strcmp(t.mode, "internal loopback") == 0))
      {
        int pass = (n.sent > 0u) && (n.rx_own + 1u >= n.sent) && (n.rx_own <= n.sent) &&
                   (n.bad_data == 0u) && (n.not_fd == 0u) && (n.no_brs == 0u);

        loopback_checked = 1;
        rt_printf("fd test | loopback: %lu sent, %lu received back, %lu bad, %lu not FD, %lu without BRS %s\r\n",
                  (unsigned long)n.sent, (unsigned long)n.rx_own, (unsigned long)n.bad_data,
                  (unsigned long)n.not_fd, (unsigned long)n.no_brs, pass ? "PASS" : "FAIL");
      }
    }

    if (can_bus_receive(&f, 10u) == 0)
    {
      handle_rx(&f);
    }
  }
}

void can_fd_test_start(void)
{
  if (osThreadNew(fd_task, NULL, &fd_attr) == NULL)
  {
    rt_printf("fd | could not create the task (heap full?)\r\n");
  }
}

#else /* !CAN_FD_TEST */

void can_fd_test_start(void)
{
}

#endif /* CAN_FD_TEST */
