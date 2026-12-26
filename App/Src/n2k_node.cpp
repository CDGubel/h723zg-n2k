/**
 * @file    n2k_node.cpp
 * @brief   Phase 4: the board as an NMEA 2000 node. See n2k_node.h.
 *
 * Console output (ST-LINK VCP):
 *
 *   n2k | ...                 start-up, address changes, status every 10 s
 *   n2k T 09F11216 FF ...     every frame sent    (YD RAW, time since boot)
 *   n2k R 09F11232 01 ...     every frame received and passed to the library
 *   n2k rx | PGN ...          every complete message the library hands us
 *   n2k test | ...            the loopback self-test (loopback mode only)
 *
 * Bench rules (docs/NMEA2000_NODE_KICKOFF.md): the self-test sends frames
 * that pretend to come from another node. It runs ONLY when FDCAN1 is in a
 * loopback mode, never on a real bus.
 */
#include "n2k_node.h"

#include <string.h>

#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "task.h"
#include "stm32h7xx_hal.h"

#include "N2kMessages.h"
#include "NMEA2000_stm32h7.h"
#include "can_bus.h"
#include "console.h"

/* ------------------------------ settings --------------------------------- */

/* Print every CAN frame sent and received (YD RAW). 0 to turn off. */
#define N2K_TRACE_FRAMES      1

/* Address the node asks for first. The PC test node in n2k-pc-tools uses 100. */
#define N2K_PREFERRED_ADDRESS 22u

/* ISO NAME. Manufacturer code 2046: not assigned to any manufacturer (see
 * docs/n2k-ecosystem.md). Never use a real manufacturer's code. The unique
 * number must differ from every other node on the bench: the PC node uses 1. */
#define N2K_UNIQUE_NUMBER     2ul
#define N2K_MANUFACTURER_CODE 2046u
#define N2K_DEVICE_FUNCTION   130u   /* with class 25: "PC Gateway", as in the library's examples */
#define N2K_DEVICE_CLASS      25u    /* Inter/Intranetwork Device */

#define HEADING_PERIOD_MS     1000u
#define STATUS_PERIOD_MS      10000u

/* -------------------------------------------------------------------------- */

static tNMEA2000_stm32h7 NMEA2000;

static const unsigned long TransmitMessages[] = { 127250L, 0 };
static const unsigned long ReceiveMessages[]  = { 127250L, 0 };

static const osThreadAttr_t n2k_attr = {
  .name       = "n2k",
  .stack_size = 1024 * 6,
  .priority   = (osPriority_t)osPriorityNormal,
};

/* 29-bit ID <-> fields, with the PDU1/PDU2 rule. */
static uint32_t make_id(uint8_t priority, uint32_t pgn, uint8_t source, uint8_t dest)
{
  uint32_t dp_pf_ps = pgn & 0x3FFFFu;

  if (((pgn >> 8) & 0xFFu) < 240u)          /* PDU1: PS is the destination */
  {
    dp_pf_ps = (pgn & 0x3FF00u) | dest;
  }
  return ((uint32_t)(priority & 7u) << 26) | (dp_pf_ps << 8) | source;
}

static void split_id(uint32_t id, uint32_t &pgn, uint8_t &source, uint8_t &dest)
{
  uint32_t dp_pf_ps = (id >> 8) & 0x3FFFFu;

  source = (uint8_t)(id & 0xFFu);
  if (((dp_pf_ps >> 8) & 0xFFu) < 240u)
  {
    pgn  = dp_pf_ps & 0x3FF00u;
    dest = (uint8_t)(dp_pf_ps & 0xFFu);
  }
  else
  {
    pgn  = dp_pf_ps;
    dest = 0xFFu;
  }
}

/* ------------------------------ self-test -------------------------------- */

/* Frames the library sent, counted by the frame hook. */
struct tTxCount
{
  uint32_t claims;        /* 60928 Address Claim, from our current address */
  uint8_t  claim_source;  /* source address of the last claim */
  uint32_t product_info;  /* 126996 frames (Fast Packet: 20 for one message) */
  uint32_t nak_to_peer;   /* 59392 ISO Acknowledgement addressed to the peer */
};

static volatile tTxCount tx_count;

static bool   peer_heading_seen = false;
static double peer_heading_deg  = 0.0;

#define PEER_ADDRESS 50u   /* the simulated second node */

/* A NAME for the simulated peer. Arbitrary-address-capable bit 0, so it is
 * lower than ours (the library sets that bit), so the peer wins a conflict. */
static uint64_t peer_name(void)
{
  return (uint64_t)3u                                   /* unique number */
       | ((uint64_t)N2K_MANUFACTURER_CODE << 21)
       | ((uint64_t)N2K_DEVICE_FUNCTION << 40)
       | ((uint64_t)N2K_DEVICE_CLASS << 49)
       | ((uint64_t)4u << 60);                          /* industry group: marine */
}

static void peer_send(uint8_t priority, uint32_t pgn, uint8_t dest,
                      const uint8_t *data, uint8_t len)
{
  (void)can_bus_send(make_id(priority, pgn, PEER_ADDRESS, dest), data, len);
}

static void peer_iso_request(uint32_t requested_pgn, uint8_t dest)
{
  uint8_t d[3] = { (uint8_t)requested_pgn, (uint8_t)(requested_pgn >> 8),
                   (uint8_t)(requested_pgn >> 16) };
  peer_send(6, 59904u, dest, d, sizeof(d));
}

static void reset_tx_count(void)
{
  taskENTER_CRITICAL();
  tx_count.claims = 0;
  tx_count.claim_source = 0xFFu;
  tx_count.product_info = 0;
  tx_count.nak_to_peer = 0;
  taskEXIT_CRITICAL();
}

static const char *pf(bool ok) { return ok ? "PASS" : "FAIL"; }

/* One step per call, a second apart, so the console shows each step's
 * frames before the next one starts. Returns false when finished. */
static bool self_test_step(uint32_t step)
{
  static uint32_t passed = 0, failed = 0;
  static uint8_t addr_before = 0;
  uint8_t addr = NMEA2000.GetN2kSource();
  bool ok;

  switch (step)
  {
  case 0:
    ok = (addr == N2K_PREFERRED_ADDRESS);
    rt_printf("n2k test | 1 address claim at start: address %u (wanted %u) %s\r\n",
              (unsigned)addr, (unsigned)N2K_PREFERRED_ADDRESS, pf(ok));
    ok ? passed++ : failed++;
    reset_tx_count();
    rt_printf("n2k test | peer %u: ISO Request for 60928 (Address Claim), to all\r\n",
              (unsigned)PEER_ADDRESS);
    peer_iso_request(60928u, 0xFFu);
    return true;

  case 1:
    ok = (tx_count.claims == 1u) && (tx_count.claim_source == addr);
    rt_printf("n2k test | 2 answer to request for 60928: %lu claim(s) from %u %s\r\n",
              (unsigned long)tx_count.claims, (unsigned)tx_count.claim_source, pf(ok));
    ok ? passed++ : failed++;
    reset_tx_count();
    rt_printf("n2k test | peer %u: ISO Request for 126996 (Product Information), to %u\r\n",
              (unsigned)PEER_ADDRESS, (unsigned)addr);
    peer_iso_request(126996u, addr);
    return true;

  case 2:
    ok = (tx_count.product_info == 20u);
    rt_printf("n2k test | 3 answer to request for 126996: %lu Fast Packet frames (want 20) %s\r\n",
              (unsigned long)tx_count.product_info, pf(ok));
    ok ? passed++ : failed++;
    reset_tx_count();
    rt_printf("n2k test | peer %u: ISO Request for 130312 (not sent by this node), to %u\r\n",
              (unsigned)PEER_ADDRESS, (unsigned)addr);
    peer_iso_request(130312u, addr);
    return true;

  case 3:
    ok = (tx_count.nak_to_peer == 1u);
    rt_printf("n2k test | 4 answer to request for 130312: %lu NAK(s) (59392) to %u %s\r\n",
              (unsigned long)tx_count.nak_to_peer, (unsigned)PEER_ADDRESS, pf(ok));
    ok ? passed++ : failed++;
    {
      /* Heading 1.5708 rad (90 deg), deviation and variation n/a, true. */
      static const uint8_t heading[8] = { 0x01, 0x5C, 0x3D, 0xFF, 0x7F, 0xFF, 0x7F, 0xFC };
      rt_printf("n2k test | peer %u: Vessel Heading 90 deg\r\n", (unsigned)PEER_ADDRESS);
      peer_send(2, 127250u, 0xFFu, heading, sizeof(heading));
    }
    return true;

  case 4:
    ok = peer_heading_seen && (peer_heading_deg > 89.9) && (peer_heading_deg < 90.1);
    rt_printf("n2k test | 5 heading from %u received and decoded: %s %s\r\n",
              (unsigned)PEER_ADDRESS, peer_heading_seen ? "yes" : "no", pf(ok));
    ok ? passed++ : failed++;
    reset_tx_count();
    addr_before = addr;
    {
      uint64_t name = peer_name();
      uint8_t d[8];
      for (int i = 0; i < 8; i++) { d[i] = (uint8_t)(name >> (8 * i)); }
      rt_printf("n2k test | peer: Address Claim for OUR address %u, with a lower NAME (peer wins)\r\n",
                (unsigned)addr);
      (void)can_bus_send(make_id(6, 60928u, addr, 0xFFu), d, sizeof(d));
    }
    return true;

  case 5:
    ok = (addr != addr_before) && (tx_count.claims >= 1u) && (tx_count.claim_source == addr);
    rt_printf("n2k test | 6 address conflict: moved from %u to %u, claimed %u %s\r\n",
              (unsigned)addr_before, (unsigned)addr, (unsigned)tx_count.claim_source, pf(ok));
    ok ? passed++ : failed++;
    rt_printf("n2k test | RESULT %s: %lu passed, %lu failed\r\n",
              (failed == 0u) ? "PASS" : "FAIL", (unsigned long)passed, (unsigned long)failed);
    return false;

  default:
    return false;
  }
}

/* --------------------------- library callbacks --------------------------- */

static void frame_hook(char dir, unsigned long id, unsigned char len, const unsigned char *buf)
{
  uint32_t pgn;
  uint8_t source, dest;

  split_id((uint32_t)id, pgn, source, dest);
  if (dir == 'T')
  {
    if (pgn == 60928u)
    {
      tx_count.claims++;
      tx_count.claim_source = source;
    }
    else if (pgn == 126996u)
    {
      tx_count.product_info++;
    }
    else if ((pgn == 59392u) && (dest == PEER_ADDRESS))
    {
      tx_count.nak_to_peer++;
    }
  }

#if N2K_TRACE_FRAMES
  {
    static const char digits[] = "0123456789ABCDEF";
    char hex[3 * 8 + 1];
    uint32_t ms = HAL_GetTick();
    unsigned i;

    for (i = 0; i < len && i < 8u; i++)
    {
      hex[3 * i]     = ' ';
      hex[3 * i + 1] = digits[buf[i] >> 4];
      hex[3 * i + 2] = digits[buf[i] & 0x0Fu];
    }
    hex[3 * i] = '\0';
    rt_printf("n2k %c %02lu:%02lu:%02lu.%03lu %08lX%s\r\n", dir,
              (unsigned long)(ms / 3600000u), (unsigned long)((ms / 60000u) % 60u),
              (unsigned long)((ms / 1000u) % 60u), (unsigned long)(ms % 1000u),
              (unsigned long)id, hex);
  }
#else
  (void)len; (void)buf;
#endif
}

static void msg_handler(const tN2kMsg &msg)
{
  if (msg.PGN == 127250L)
  {
    unsigned char sid;
    double heading, deviation, variation;
    tN2kHeadingReference ref;

    if (ParseN2kHeading(msg, sid, heading, deviation, variation, ref))
    {
      double deg = RadToDeg(heading);
      rt_printf("n2k rx | PGN 127250 Vessel Heading from %u: %ld.%01ld deg\r\n",
                (unsigned)msg.Source, (long)deg, (long)((deg - (long)deg) * 10.0));
      if (msg.Source == PEER_ADDRESS)
      {
        peer_heading_seen = true;
        peer_heading_deg  = deg;
      }
      return;
    }
  }
  rt_printf("n2k rx | PGN %lu from %u to %u, %d bytes\r\n",
            (unsigned long)msg.PGN, (unsigned)msg.Source, (unsigned)msg.Destination,
            msg.DataLen);
}

/* --------------------------------- task ---------------------------------- */

static void print_status(void)
{
  can_stats_t s;

  can_bus_get_stats(&s);
  rt_printf("n2k | address %u | can tx %lu rx %lu, tx full %lu, fifo lost %lu, queue full %lu | "
            "TEC %u REC %u bus-off %lu | echoes dropped %lu | stack %lu B | heap %lu B\r\n",
            (unsigned)NMEA2000.GetN2kSource(),
            (unsigned long)s.tx_frames, (unsigned long)s.rx_frames,
            (unsigned long)s.tx_fifo_full, (unsigned long)s.rx_fifo_lost,
            (unsigned long)s.rx_queue_full, (unsigned)s.tec, (unsigned)s.rec,
            (unsigned long)s.bus_off, (unsigned long)NMEA2000.GetDroppedEchoes(),
            (unsigned long)osThreadGetStackSpace(osThreadGetId()),
            (unsigned long)xPortGetFreeHeapSize());
}

static void n2k_task(void *argument)
{
  (void)argument;

  uint32_t heap_before = (uint32_t)xPortGetFreeHeapSize();

  NMEA2000.SetProductInformation("H723-0001",          /* model serial code */
                                 1,                    /* product code */
                                 "h723zg-n2k test node",
                                 "0.1.0 " __DATE__,    /* software version */
                                 "Nucleo-H723ZG",      /* model version */
                                 1);                   /* load equivalency, x 50 mA */
  NMEA2000.SetDeviceInformation(N2K_UNIQUE_NUMBER, N2K_DEVICE_FUNCTION,
                                N2K_DEVICE_CLASS, N2K_MANUFACTURER_CODE);
  NMEA2000.SetMode(tNMEA2000::N2km_ListenAndNode, N2K_PREFERRED_ADDRESS);
  NMEA2000.EnableForward(false);
  NMEA2000.ExtendTransmitMessages(TransmitMessages);
  NMEA2000.ExtendReceiveMessages(ReceiveMessages);
  NMEA2000.SetMsgHandler(msg_handler);
  NMEA2000.SetFrameHook(frame_hook);
  reset_tx_count();

  bool opened = false;
  while (!opened)
  {
    opened = NMEA2000.Open();      /* waits 200 ms after CANOpen() before sending */
    osDelay(1);
  }
  rt_printf("n2k | library open, %s mode | NAME 0x%08lX%08lX | preferred address %u | "
            "library took %lu B of heap\r\n",
            NMEA2000.IsLoopback() ? "loopback (self-test will run)"
              : (can_bus_transceiver_on() ? "normal, transceiver on" : "normal, transceiver OFF"),
            (unsigned long)(NMEA2000.GetDeviceInformation().GetName() >> 32),
            (unsigned long)(NMEA2000.GetDeviceInformation().GetName() & 0xFFFFFFFFu),
            (unsigned)N2K_PREFERRED_ADDRESS,
            (unsigned long)(heap_before - (uint32_t)xPortGetFreeHeapSize()));
  {
    /* Read back from the FDCAN registers and the RCC, not from fdcan.c. */
    can_timing_t t;
    can_bus_get_timing(&t);
    rt_printf("n2k | FDCAN1 %s | kernel %lu Hz / prescaler %lu | 1 + %lu + %lu = %lu tq | "
              "%lu bit/s | sample point %lu.%lu %% | SJW %lu\r\n",
              t.mode, (unsigned long)t.kernel_hz, (unsigned long)t.prescaler,
              (unsigned long)t.seg1, (unsigned long)t.seg2,
              (unsigned long)(1u + t.seg1 + t.seg2), (unsigned long)t.bitrate,
              (unsigned long)(t.sample_permille / 10u), (unsigned long)(t.sample_permille % 10u),
              (unsigned long)t.sjw);
  }

  uint32_t t_heading = HAL_GetTick();
  uint32_t t_status  = t_heading;
  uint32_t t_test    = t_heading + 3000u;   /* let the address claim finish */
  uint32_t test_step = 0;
  bool     testing   = NMEA2000.IsLoopback();
  unsigned char sid  = 0;
  uint32_t heading_cdeg = 0;               /* turns 1 deg a second: easy to follow */

  for (;;)
  {
    NMEA2000.ParseMessages();

    if (NMEA2000.ReadResetAddressChanged())
    {
      rt_printf("n2k | address changed to %u\r\n", (unsigned)NMEA2000.GetN2kSource());
    }

    uint32_t now = HAL_GetTick();

    if ((now - t_heading) >= HEADING_PERIOD_MS)
    {
      tN2kMsg msg;
      t_heading += HEADING_PERIOD_MS;
      SetN2kTrueHeading(msg, sid, DegToRad(heading_cdeg / 100.0));
      /* Valid SIDs are 0..252: 253 and 254 are reserved and 255 means "no
       * SID". After 252, start again at 0. */
      sid = (sid < 252u) ? (unsigned char)(sid + 1u) : 0u;
      heading_cdeg = (heading_cdeg + 100u) % 36000u;
      (void)NMEA2000.SendMsg(msg);
    }

    if (testing && ((int32_t)(now - t_test) >= 0))
    {
      t_test += 1000u;
      testing = self_test_step(test_step++);
    }

    if ((now - t_status) >= STATUS_PERIOD_MS)
    {
      t_status += STATUS_PERIOD_MS;
      print_status();
    }

    osDelay(1);
  }
}

void n2k_node_start(void)
{
  if (osThreadNew(n2k_task, NULL, &n2k_attr) == NULL)
  {
    rt_printf("n2k | could not create the task (heap full?)\r\n");
  }
}
