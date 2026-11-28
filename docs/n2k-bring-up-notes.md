# h723zg-n2k bring-up notes

Real bench output only. The template's own history is in
`bring-up-notes.md` and `peripheral-roadmap.md` (copied from h723zg-blinky).

---

## Phase 0: template copy, unchanged (2026-11-27)

Goal: the copied template builds and runs exactly as the blinky did, before
any FDCAN work.

### Build

STM32CubeCLT 1.22.0 (gcc 14.3.1), CMake presets, Ninja. No source changes
were needed.

| Preset | Errors | Warnings | FLASH | DTCMRAM | RAM_D2 |
|---|---|---|---|---|---|
| Debug (clean rebuild) | 0 | 0 | 143,204 B (13.7 %) | 59,416 B (45.3 %) | 19,075 B (58.2 %) |
| Release | 0 | 0 | 82,724 B (7.9 %) | 59,368 B (45.3 %) | 19,075 B (58.2 %) |

### Console (ST-LINK VCP, COM10, 115200 8-N-1)

```
tick 128 | link up | ip 192.168.68.65 | stack 3388 B | heap 18240 B
tick 129 | link up | ip 192.168.68.65 | stack 3388 B | heap 18240 B
tick 130 | link up | ip 192.168.68.65 | stack 3388 B | heap 18240 B
    blink | 220 toggles | stack 3608 B
```

Nothing appeared on COM10 at first. The board printed only once it was
started with F5 in the debugger, so it had not been running before that.

### Ethernet

```
$ ping -n 4 192.168.68.65
Reply from 192.168.68.65: bytes=32 time<1ms TTL=255   (x4)
Packets: Sent = 4, Received = 4, Lost = 0 (0% loss)

$ arp -a 192.168.68.65
192.168.68.65         00-80-e1-00-00-00     dynamic
```

The DHCP lease and the ping show that both transmit and receive work.

### USB CDC (board's own USB port, COM3)

```
blink 880 from the H723 over USB CDC
---- Sent utf8 encoded message: "ROUND-TRIP-TEST-123 " ----
ROUND-TRIP-TEST-123 blink 890 from the H723 over USB CDC
```

Both directions work. The echo shares a line with the next blink message
because the monitor sent no line ending.

### Result

Phase 0 is done: the build is clean, and the console, Ethernet and USB CDC in
both directions behave as on the blinky.

---

## Phase 1: FDCAN1 internal loopback (2026-11-28)

Goal: FDCAN1 sends classic CAN frames with 29-bit IDs to itself, at the
NMEA 2000 bit rate, and every frame comes back unchanged.

### What was added

- CubeMX: FDCAN1 on PD0 (RX) / PD1 (TX), internal loopback mode, kernel clock
  from PLL1Q (137.5 MHz), 1 extended filter, Rx FIFO 0 with 32 elements,
  Tx FIFO with 16 elements, `FDCAN1_IT0` at priority 5. TIM2 free-running at
  1 MHz (275 MHz / 275) for receive timestamps.
- `App/Src/can_bus.c`: start, send, receive through a 64-frame FreeRTOS
  queue, counters, and bit timing read back from the registers.
- `App/Src/can_loopback.c`: test task, one frame a second, cycling through
  IDs `19F51323`, `1FFFFFFF`, `00000000`, `0CF00400`.
- `rt_printf()` in `freertos.c` is no longer `static`, so `App/` modules can
  use it (`App/Inc/console.h`). The CAN code is started from
  `StartDefaultTask`, after the scheduler is running.
- `App/` sources and includes are in the top-level `CMakeLists.txt`.

### Build

| Preset | Errors | Warnings | FLASH | DTCMRAM | RAM_D2 |
|---|---|---|---|---|---|
| Debug | 0 | 0 | 156,924 B (14.97 %) | 59,712 B (45.56 %) | 19,075 B (58.21 %) |

### Console (ST-LINK VCP, COM10)

Startup, bit timing as read back from the FDCAN registers:

```
FDCAN1 | mode internal loopback | kernel 137500000 Hz / prescaler 11 = 12500000 Hz tq clock
FDCAN1 | 1 + 43 + 6 = 50 tq per bit | 250000 bit/s | sample point 88.0 % | SJW 4
can #0 tx 19F51323 [8] 00 01 02 03 04 05 06 07 -> rx 19F51323 [8] 00 01 02 03 04 05 06 07 562 us OK
can #1 tx 1FFFFFFF [8] 01 02 03 04 05 06 07 08 -> rx 1FFFFFFF [8] 01 02 03 04 05 06 07 08 581 us OK
can #2 tx 00000000 [8] 02 03 04 05 06 07 08 09 -> rx 00000000 [8] 02 03 04 05 06 07 08 09 573 us OK
can #3 tx 0CF00400 [8] 03 04 05 06 07 08 09 0A -> rx 0CF00400 [8] 03 04 05 06 07 08 09 0A 553 us OK
```

Counters after 20 frames:

```
can stats | ok 20 bad 0 no-reply 0 | tx 20 rx 20 | fifo lost 0 queue full 0 ignored 0 tx full 0 | TEC 0 REC 0 | warn 0 passive 0 bus-off 0 | stack 3240 B
```

### Timing check

An 8-byte data frame with a 29-bit ID is 128 bits before bit stuffing. At
250 kbit/s (4 us a bit) that is 512 us, plus 4 us for each stuff bit. The
measured send-to-interrupt times were 537 to 581 us over frames #0 to #24,
which fits 250 kbit/s; 500 kbit/s would give about 270 us. ID `00000000`,
which needs the most stuff bits, was consistently among the slowest.

### Memory

Free heap went from 18,240 B to 12,584 B (5,656 B): the CAN task's 4 KB
stack, the 64-frame receive queue (64 x 24 B) and the Tx mutex. The CAN task
had 3,240 B of its 4,096 B stack free after 20 frames.

### USB CDC (COM3)

The first attempt failed ("Failed to open the serial port COM3"): the port
was opened while the board was still starting. Opened again later, it works:

```
blink 40 from the H723 over USB CDC
blink 50 from the H723 over USB CDC
blink 60 from the H723 over USB CDC
```

Only board-to-PC was checked here. The PC-to-board echo was last checked in
Phase 0.

### Result

Phase 1 passes: frames #0 to #24 came back with the right ID, length and
data, with no errors, and the bit timing read back from the hardware is
250 kbit/s with an 88.0 % sample point.
