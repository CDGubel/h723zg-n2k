/**
 * @file    NMEA2000_stm32h7.cpp
 * @brief   ttlappalainen/NMEA2000 driver class for FDCAN1. See NMEA2000_stm32h7.h.
 */
#include "NMEA2000_stm32h7.h"

#include <string.h>

#include "can_bus.h"
#include "stm32h7xx_hal.h"

/* The library's clock (N2kTimer.cpp): milliseconds since start. HAL_GetTick()
 * counts 1 ms per tick from the HAL time base (TIM6 here), in tasks and
 * before the scheduler starts. */
extern "C" uint32_t millis(void)
{
  return HAL_GetTick();
}

/* ------------------------------------------------------------------------- */

tNMEA2000_stm32h7::tNMEA2000_stm32h7()
  : tNMEA2000(), FrameHook(nullptr), Loopback(false), DroppedEchoes(0)
{
}

/* can_bus_start() has already been called (Core/Src/freertos.c), so the bus
 * is running. Only find out whether it runs in a loopback mode. */
bool tNMEA2000_stm32h7::CANOpen()
{
  can_timing_t t;

  can_bus_get_timing(&t);
  Loopback = (t.mode != nullptr) && (strstr(t.mode, "loopback") != nullptr);
  return true;
}

/* The library calls this for every frame, and again later for a frame that
 * was refused. Returning false keeps the frame in the library's own send
 * buffer (MaxCANSendFrames), so a full Tx FIFO only delays it.
 * The Tx FIFO is in FIFO mode (fdcan.c: FDCAN_TX_FIFO_OPERATION), so frames
 * leave in the order they were queued: the Fast Packet frames stay in order
 * whatever wait_sent says. */
bool tNMEA2000_stm32h7::CANSendFrame(unsigned long id, unsigned char len,
                                     const unsigned char *buf, bool wait_sent)
{
  (void)wait_sent;

  if (can_bus_send((uint32_t)id, buf, len) != 0)
  {
    return false;
  }
  if (FrameHook != nullptr)
  {
    FrameHook('T', id, len, buf);
  }
  return true;
}

/* Non-blocking: the library polls it from ParseMessages(). */
bool tNMEA2000_stm32h7::CANGetFrame(unsigned long &id, unsigned char &len,
                                    unsigned char *buf)
{
  can_frame_t f;

  for (;;)
  {
    if (can_bus_receive(&f, 0) != 0)
    {
      return false;
    }

    if (Loopback)
    {
      uint8_t source = (uint8_t)(f.id & 0xFFu);
      bool own = false;

      for (int i = 0; i < DeviceCount; i++)
      {
        if (source != GetN2kSource(i))
        {
          continue;
        }
        /* An Address Claim (PGN 60928, PF 0xEE) from our address is our own
         * echo only if it carries our own NAME. With another NAME it is a
         * real conflict, and the library must see it. */
        if ((((f.id >> 16) & 0xFFu) == 0xEEu) && (f.len == 8u))
        {
          uint64_t name = 0;
          for (int b = 7; b >= 0; b--)
          {
            name = (name << 8) | f.data[b];
          }
          own = (name == GetDeviceInformation(i).GetName());
        }
        else
        {
          own = true;
        }
        break;
      }
      if (own)
      {
        DroppedEchoes++;
        continue;
      }
    }

    id  = f.id;
    len = f.len;
    memcpy(buf, f.data, f.len);
    if (FrameHook != nullptr)
    {
      FrameHook('R', id, len, buf);
    }
    return true;
  }
}
