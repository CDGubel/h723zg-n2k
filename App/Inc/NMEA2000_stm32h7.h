/**
 * @file    NMEA2000_stm32h7.h
 * @brief   ttlappalainen/NMEA2000 driver class for FDCAN1 on the STM32H723.
 *
 * The library (lib/NMEA2000) does everything above the CAN frame: address
 * claim, Fast Packet, ISO requests, product information, heartbeat. A driver
 * class only has to open the bus, send one frame and fetch one frame. This one
 * does that through the existing can_bus module (App/Inc/can_bus.h), so the
 * interrupt, the RX queue and the counters stay in one place.
 *
 * Use it from ONE task only: the library is not thread-safe.
 *
 * Loopback: in FDCAN internal (or external) loopback the controller receives
 * every frame it sends. The library would then see its own address claim
 * coming back and think another device has its address. So in loopback mode
 * CANGetFrame() drops every frame whose source address is our own address,
 * except an Address Claim that carries a NAME other than ours (a real
 * conflict). Frames from other source addresses still get through, which
 * lets a test inject frames "from another node" with can_bus_send(). In normal mode the
 * controller never receives its own frames and nothing is dropped.
 */
#ifndef NMEA2000_STM32H7_H
#define NMEA2000_STM32H7_H

#include <stdint.h>

#include "NMEA2000.h"

class tNMEA2000_stm32h7 : public tNMEA2000
{
public:
  /** Called for every frame sent, and for every frame received and passed to
   *  the library (not for dropped loopback echoes). dir is 'T' or 'R'.
   *  Runs in the calling task. */
  typedef void (*tFrameHook)(char dir, unsigned long id, unsigned char len,
                             const unsigned char *buf);

  tNMEA2000_stm32h7();

  void SetFrameHook(tFrameHook hook) { FrameHook = hook; }

  /** true when FDCAN1 was found in a loopback mode at CANOpen(). */
  bool IsLoopback() const { return Loopback; }

  /** Loopback echoes of our own frames dropped so far. */
  uint32_t GetDroppedEchoes() const { return DroppedEchoes; }

protected:
  bool CANSendFrame(unsigned long id, unsigned char len, const unsigned char *buf,
                    bool wait_sent = true) override;
  bool CANOpen() override;
  bool CANGetFrame(unsigned long &id, unsigned char &len, unsigned char *buf) override;

private:
  tFrameHook FrameHook;
  bool       Loopback;
  uint32_t   DroppedEchoes;
};

#endif /* NMEA2000_STM32H7_H */
