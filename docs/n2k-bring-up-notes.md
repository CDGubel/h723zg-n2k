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

---

## Phase 4, part 1: NMEA 2000 library port, internal loopback (2026-11-28)

Done ahead of Phases 2 and 3, while the transceivers are on their way: it
needs no hardware. FDCAN1 stays in internal loopback.

Goal: ttlappalainen/NMEA2000 runs on the board, claims an address, and
answers requests from a second node, simulated on the board itself.

### What was added

- `lib/NMEA2000`: ttlappalainen/NMEA2000 (MIT, version 4.25.1) as a git
  submodule, pinned to commit `eecaea5` (2026-11-27). The repository has no
  release tags. Built: `NMEA2000`, `N2kMsg`, `N2kMessages`, `N2kStream`,
  `N2kTimer`, `N2kGroupFunction`, `N2kGroupFunctionDefaultHandlers`.
- C++ enabled in `CMakeLists.txt` (C++17; the toolchain file already had
  `-fno-rtti -fno-exceptions -fno-threadsafe-statics`).
- `App/Src/NMEA2000_stm32h7.cpp`: driver class on top of `can_bus`; drops
  loopback echoes of our own frames.
- `App/Src/cpp_runtime.cpp`: `new`/`delete` on the FreeRTOS heap;
  `__malloc_lock`/`__malloc_unlock` so newlib `malloc` is thread-safe.
- `App/Src/n2k_node.cpp`: the `n2k` task (6 KB stack). Manufacturer code
  2046, unique number 2, preferred address 22, test PGN 127250 once a
  second. In loopback, a six-step self-test with a simulated node at
  address 50.
- `freertos.c`: `APP_RUN_N2K_NODE` (1) starts the node instead of the
  Phase 1 loopback test.

### Build

| Preset | Errors | Warnings | FLASH | DTCMRAM | RAM_D2 |
|---|---|---|---|---|---|
| Debug | 0 | 0 | 206,548 B (19.70 %) | 59,896 B (45.70 %) | 19,075 B (58.21 %) |

The library and the C++ runtime added 49,624 B of flash (Debug, `-O0`).

### Console (ST-LINK VCP, COM10)

Start-up (second capture, COM10 open from reset):

```
tick 0 | link down | ip 0.0.0.0 | stack 3432 B | heap 10536 B
n2k | library open, loopback (self-test will run) mode | NAME 0xC0328200FFC00002 | preferred address 22 | library took 2664 B of heap
n2k T 00:00:00.239 18EEFF16 02 00 C0 FF 00 82 32 C0
tick 1 | link down | ip 0.0.0.0 | stack 3412 B | heap 7872 B
n2k T 00:00:01.055 09F11216 00 00 00 FF 7F FF 7F FC
```

The first address claim goes out at 0.239 s: the library waits 200 ms after
opening the bus before it sends anything. The self-test lines that followed
were the same as in the first capture, frame for frame.

Self-test, step by step (excerpt; `T` = sent, `R` = received, time since
start-up):

```
n2k test | 1 address claim at start: address 22 (wanted 22) PASS
n2k test | peer 50: ISO Request for 60928 (Address Claim), to all
n2k R 00:00:03.072 18EAFF32 00 EE 00
n2k T 00:00:03.080 18EEFF16 02 00 C0 FF 00 82 32 C0
n2k test | 2 answer to request for 60928: 1 claim(s) from 22 PASS
n2k test | peer 50: ISO Request for 126996 (Product Information), to 22
n2k R 00:00:04.073 18EA1632 14 F0 01
n2k T 00:00:04.076 19F01416 00 86 35 08 01 00 68 37
  ... frames 01 to 12 ...
n2k T 00:00:04.165 19F01416 13 00 01 FF FF FF FF FF
n2k test | 3 answer to request for 126996: 20 Fast Packet frames (want 20) PASS
n2k test | peer 50: ISO Request for 130312 (not sent by this node), to 22
n2k R 00:00:05.074 18EA1632 08 FD 01
n2k T 00:00:05.077 18E83216 01 FF FF FF FF 08 FD 01
n2k test | 4 answer to request for 130312: 1 NAK(s) (59392) to 50 PASS
n2k test | peer 50: Vessel Heading 90 deg
n2k R 00:00:06.071 09F11232 01 5C 3D FF 7F FF 7F FC
n2k rx | PGN 127250 Vessel Heading from 50: 90.0 deg
n2k test | 5 heading from 50 received and decoded: yes PASS
n2k test | peer: Address Claim for OUR address 22, with a lower NAME (peer wins)
n2k R 00:00:07.073 18EEFF16 03 00 C0 FF 00 82 32 40
n2k T 00:00:07.077 18EEFF17 02 00 C0 FF 00 82 32 C0
n2k rx | PGN 60928 from 22 to 255, 8 bytes
n2k | address changed to 23
n2k test | 6 address conflict: moved from 22 to 23, claimed 23 PASS
n2k test | RESULT PASS: 6 passed, 0 failed
```

After the test: the heartbeat, and the heading once a second from the new
address:

```
n2k T 00:00:10.244 1DF01117 60 EA 00 FF FF FF FF FF
n2k T 00:00:11.055 09F11217 0A D1 06 FF 7F FF 7F FC
```

Status lines:

```
n2k | address 23 | can tx 39 rx 39, tx full 0, fifo lost 0, queue full 0 | TEC 0 REC 0 bus-off 0 | echoes dropped 33 | stack 4124 B | heap 7840 B
n2k | address 23 | can tx 50 rx 50, tx full 0, fifo lost 0, queue full 0 | TEC 0 REC 0 bus-off 0 | echoes dropped 44 | stack 4124 B | heap 7840 B
```

### Checks on the frames

- Address claim data `02 00 C0 FF 00 82 32 C0` is the NAME
  `0xC0328200FFC00002`: unique number 2, manufacturer code 2046, device
  function 130, device class 25, industry group 4, arbitrary address capable.
- Product information: the first frame gives 134 bytes (`86`) and N2K
  version 2101 (`35 08`), product code 1. The text in the frames reads
  "h723zg-n2k test node", "0.1.0 Nov 28 2026", "Nucleo-H723ZG", "H723-0001".
- NAK: `18E83216` is PGN 59392 from 22 to 50; control byte 1 (NAK), PGN
  130312 (`08 FD 01`).
- Heartbeat: PGN 126993, interval `60 EA` = 60,000 ms, first one about 10 s
  after start, as the library schedules it.
- Heading: sent at x.055 every second, the SID going up by one and the
  heading by 1 degree each time.
- Counters at 20 s: 50 frames sent, 6 of them by the simulated peer and 44 by
  the node; all 44 came back and were dropped as echoes; 50 received.

### Timing

Product information frames went out about 4.6 ms apart (04.076 to 04.165
for 20 frames). That is the frame trace: printing each frame at 115200 baud
takes that long. So the 16-frame Tx FIFO never filled (`tx full 0`).

### Memory

The library's own allocations (devices, send buffer, message buffers, group
function handlers) took 2,664 B of the FreeRTOS heap at start-up: 10,536 B
free before, 7,872 B after. Free heap dropped once more, by 32 B, at the first
Product Information request (7,840 B), then stayed at 7,840 B up to 2 min 34 s
(tick 305). In Phase 1, with the loopback test task instead of the `n2k`
task, it was 12,584 B. The `n2k` task had 4,124 B of
its 6,144 B stack free. `defaultTask` 3,412 B free, `blinkTask` 3,572 B.

### Result

Phase 4 part 1 passes in internal loopback: the library claims an address,
answers requests for Address Claim and Product Information, NAKs a request
for a PGN it does not send, decodes a message from another node, sends its
heartbeat, and moves to a new address after losing a conflict. Still to do
on a real bus (after Phase 2): the same checks with the PCAN sniffer and a
canboat decode, against the PC node.

---

## Phase 4 fix: SID range (2026-11-28)

The heading's SID went 0, 1, ... 255. Valid SIDs are 0 to 252 (253 and 254
are reserved, 255 means "no SID"). `n2k_node.cpp` now starts again at 0
after 252. Found by the PC node checker's SID check (n2k-pc-tools).

### Build

| Preset | Errors | Warnings | FLASH | DTCMRAM |
|---|---|---|---|---|
| Debug | 0 | 0 | 206,564 B (19.70 %) | 59,896 B (45.70 %) |

### Console (COM10)

The first heading goes out at 1.055 s with SID 0, so the wrap comes at
4:13 to 4:14:

```
n2k T 00:04:12.055 09F11217 FB 20 AB FF 7F FF 7F FC
n2k T 00:04:13.055 09F11217 FC CE AB FF 7F FF 7F FC
n2k T 00:04:14.055 09F11217 00 7D AC FF 7F FF 7F FC
n2k T 00:04:15.055 09F11217 01 2B AD FF 7F FF 7F FC
```

SID 252 (`FC`), then 0. The heading keeps turning across the wrap. Also in
the same capture: the fifth heartbeat at 4:10.244 (`60 EA 04`: 60,000 ms,
sequence counter 4), `tx full 0`, TEC 0 REC 0, free heap 7,840 B. Ethernet
was connected this time (`link up | ip 192.168.68.66`); `defaultTask` then
had 3,388 B of stack free (3,412 B without a link).

### Result

The SID now stays in 0 to 252.

---

## Phase 2: on a real bus with a CAN FD Click (2026-12-06)

The board on a real CAN bus for the first time. Transceiver: MikroE CAN FD
Click v1.00 (TLE9252V), wired with Dupont wires as in
`DEVELOPER_GUIDE.md` section 8. FDCAN1 is switched to normal mode by the new
build option `CAN_TRANSCEIVER=ON`; the default (`OFF`) keeps internal
loopback with the transceiver held in Stand-by.

### Build

| `CAN_TRANSCEIVER` | Errors | Warnings | FLASH | DTCMRAM |
|---|---|---|---|---|
| OFF | 0 | 0 | 206,784 B (19.72 %) | 59,896 B (45.70 %) |
| ON | 0 | 0 | 206,832 B (19.73 %) | 59,896 B (45.70 %) |

### Loopback build with the Click wired (`CAN_TRANSCEIVER=OFF`)

The self-test passed as before:

```
n2k | library open, loopback (self-test will run) mode | NAME 0xC0328200FFC00002 | preferred address 22 | library took 2664 B of heap
...
n2k test | 6 address conflict: moved from 22 to 23, claimed 23 PASS
n2k test | RESULT PASS: 6 passed, 0 failed
...
n2k | address 23 | can tx 39 rx 39, tx full 0, fifo lost 0, queue full 0 | TEC 0 REC 0 bus-off 0 | echoes dropped 33 | stack 4124 B | heap 7840 B
```

Voltages on the Click (+5V, +3.3V, CS = EN and RST = NSTB about 0 V):
reported as expected; the readings were not written down.

### Bus build (`CAN_TRANSCEIVER=ON`), alone

EN/NSTB high and the bus pins at their idle level: reported as expected;
the readings were not written down.

### On the bus with one PCAN-USB

Bus: the Click (its 120 Ω terminator) and a PCAN-USB, 250 kbit/s. The
PCAN-USB FD was not available.

BUSMASTER on the PCAN-USB showed `0x09F11216` (PGN 127250 from address 22)
once a second with changing data, and sent `0x234` frames without errors.
(Not written down: the exact BUSMASTER output.)

A first checker run just before the BUSMASTER test failed: no answers, and
"Bus error ... 'heavy'/'warning' limit" on the PCAN, which means nobody
acknowledged its frames. The cause was not found: unconfirmed, a Dupont
contact or the adapter still held by another program. The run after the
BUSMASTER test, with BUSMASTER closed (n2k-pc-tools, nmea2000 2026.11.4):

```
.venv\Scripts\python.exe scripts\n2k_check_node.py --heartbeat --conflict --log captures\check_board.txt
checker: PCAN_USBBUS1, 250000 bit/s, logging to captures\check_board.txt
Answers to the request from address 254: [22]
Checker claimed address 90, NAME 0x40328200FFC0000A (unique 10, manufacturer 2046, function 130, class 25, instance 0)
Nodes on the bus (1):
   22  0xC0328200FFC00002 (unique 2, manufacturer 2046, function 130, class 25, instance 0)
[PASS] 1 target found (manufacturer 2046, unique number 2): address 22
[PASS] 2 checker address not contested
      length               134
      n2k_version          2101
      product_code         1
      model_id             h723zg-n2k test node
      software_version     0.1.0 Dec  6 2026
      model_version        Nucleo-H723ZG
      serial_code          H723-0001
      certification_level  0
      load_equivalency     1
[PASS] 3 Product Information (126996): 134 bytes, model 'h723zg-n2k test node'
      transmit list [59392, 59904, 60160, 60416, 60928, 126208, 126464, 126993, 126996, 126998, 127250]
      receive list  [59392, 59904, 60160, 60416, 60928, 65240, 126208, 127250]
[PASS] 4 transmit list (126464) contains 127250
[PASS] 5 NAK (59392) for a request for 129025: answers [(1, 129025)]
Listening 5 s for PGN 127250 from 22 ...
[PASS] 6 PGN 127250 about once a second, SID counting up: 5 in 5 s, SIDs [99, 100, 101, 102, 103]
      headings (deg) [352.0, 353.0, 354.0, 355.0, 356.0]
Waiting up to 65 s for a heartbeat ...
[PASS] 7 heartbeat (126993): interval 60000 ms
Checker claims the node's address 22 with its lower NAME ...
[PASS] 8 node moves to a new address after losing a conflict: claimed 23

RESULT PASS: 8 passed, 0 failed
```

Unlike the PC node, the board answered the request from address 254. Every
frame of the run is in `captures\check_board.txt` in n2k-pc-tools.

### Result

The board works as an NMEA 2000 node on a real bus: address claim, Product
Information, PGN lists, NAK, heading once a second, heartbeat, and a new
address after losing a contest. Not yet done: a run with both PCANs (the
sniffer on the PCAN-USB FD) and two terminators measured at 60 Ω.

---

## FDCAN1 clock moved to PLL2Q, 80 MHz (2026-12-26)

Preparation for a CAN FD test: 137.5 MHz cannot give 2 Mbit/s exactly.

### What changed

- CubeMX (script mode, `.ioc` edited first): PLL2 on, HSE 8 MHz / M 1 x N 40
  = 320 MHz, / Q 4 = 80 MHz. FDCAN kernel clock source PLL2Q instead of
  PLL1Q. PLL2 had been off and nothing else uses it.
- Nominal bit timing: prescaler 8 (10 MHz tq clock), 1 + 34 + 5 = 40 tq per
  bit, 250 kbit/s, sample point 87.5 %, SJW 4. Before: prescaler 11,
  1 + 43 + 6 = 50 tq, 88 %.
- Generated code: only `Core/Src/fdcan.c` changed (timing values and the
  PLL2 set-up in `HAL_FDCAN_MspInit`). CubeMX also rewrote five other files
  with different line endings only; those were restored.

### Loopback build (`CAN_TRANSCEIVER=OFF`), built and flashed with F5

This run was before the timing line below was added. Self-test (excerpt):

```
n2k | library open, loopback (self-test will run) mode | NAME 0xC0328200FFC00002 | preferred address 22 | library took 2664 B of heap
n2k T 00:00:00.239 18EEFF16 02 00 C0 FF 00 82 32 C0
...
n2k test | 1 address claim at start: address 22 (wanted 22) PASS
n2k test | 2 answer to request for 60928: 1 claim(s) from 22 PASS
n2k test | 3 answer to request for 126996: 20 Fast Packet frames (want 20) PASS
n2k test | 4 answer to request for 130312: 1 NAK(s) (59392) to 50 PASS
n2k test | 5 heading from 50 received and decoded: yes PASS
n2k test | 6 address conflict: moved from 22 to 23, claimed 23 PASS
n2k test | RESULT PASS: 6 passed, 0 failed
...
n2k | address 23 | can tx 39 rx 39, tx full 0, fifo lost 0, queue full 0 | TEC 0 REC 0 bus-off 0 | echoes dropped 33 | stack 4124 B | heap 7840 B
```

Same frames, times and counters as the Phase 2 loopback run. Loopback does
not check the bit rate against another device; the bus test below does.

### Timing line at start-up

The node now prints the bit timing once at start-up, read back from the
FDCAN registers and the RCC (`can_bus_get_timing()`).

### Bus build (`CAN_TRANSCEIVER=ON`) with the WeAct

Bus: the Click and the WeAct USB to CAN V2, each with its 120 Ω terminator,
as on 2026-12-25.

Board alone first (no PC program had the WeAct open, so nothing
acknowledged its frames). COM10, excerpt:

```
n2k | library open, normal, transceiver on mode | NAME 0xC0328200FFC00002 | preferred address 22 | library took 2664 B of heap
n2k | FDCAN1 normal | kernel 80000000 Hz / prescaler 8 | 1 + 34 + 5 = 40 tq | 250000 bit/s | sample point 87.5 % | SJW 4
n2k T 00:00:00.240 18EEFF16 02 00 C0 FF 00 82 32 C0
n2k T 00:00:01.067 09F11216 00 00 00 FF 7F FF 7F FC
...
n2k T 00:00:14.067 09F11216 0D DD 08 FF 7F FF 7F FC
n2k | address 22 | can tx 11 rx 0, tx full 0, fifo lost 0, queue full 0 | TEC 128 REC 0 bus-off 0 | echoes dropped 0 | stack 4496 B | heap 7872 B
```

After 14 s no more `n2k T` lines: unconfirmed, the 16-frame Tx FIFO was
full with frames nobody acknowledged. TEC 128 (error passive) is what a lone
node shows; it was the same on 2026-12-25.

Checker on the WeAct (n2k-pc-tools), board left running. A first run
without `--heartbeat --conflict` passed checks 1 to 6. The full run:

```
python scripts\n2k_check_node.py --adapter weact --heartbeat --conflict
checker: WeAct USB to CAN V2 (candleLight, gs_usb index 0), 250000 bit/s
Answers to the request from address 254: [22]
Checker claimed address 90, NAME 0x40328200FFC0000A (unique 10, manufacturer 2046, function 130, class 25, instance 0)
Nodes on the bus (1):
   22  0xC0328200FFC00002 (unique 2, manufacturer 2046, function 130, class 25, instance 0)
[PASS] 1 target found (manufacturer 2046, unique number 2): address 22
[PASS] 2 checker address not contested
[PASS] 3 Product Information (126996): 134 bytes, model 'h723zg-n2k test node'
[PASS] 4 transmit list (126464) contains 127250
[PASS] 5 NAK (59392) for a request for 129025: answers [(1, 129025)]
Listening 5 s for PGN 127250 from 22 ...
[PASS] 6 PGN 127250 about once a second, SID counting up: 5 in 5 s, SIDs [153, 154, 155, 156, 157]
      headings (deg) [153.0, 154.0, 155.0, 156.0, 157.0]
Waiting up to 65 s for a heartbeat ...
[PASS] 7 heartbeat (126993): interval 60000 ms
Checker claims the node's address 22 with its lower NAME ...
[PASS] 8 node moves to a new address after losing a conflict: claimed 23

RESULT PASS: 8 passed, 0 failed
```

### Result

FDCAN1 runs from PLL2Q at 80 MHz with 40 tq per bit and an 87.5 % sample
point. The loopback self-test (6/6) and the checker on a real bus with the
WeAct (8/8) pass as before. Next: a CAN FD test build.

---

## CAN FD test build (2026-12-26)

CMake option `CAN_FD_TEST=ON`: a test task runs instead of the NMEA 2000
node (see the developer guide, section 8). CAN FD with bit rate switching,
500 kbit/s arbitration, 2 Mbit/s data, 64-byte frames, transmitter delay
compensation on.

### Loopback (`CAN_FD_TEST=ON`, `CAN_TRANSCEIVER=OFF`)

COM10, excerpt:

```
tick 0 | link up | ip 0.0.0.0 | stack 3388 B | heap 12648 B
fd | FDCAN1 internal loopback | kernel 80000000 Hz | CAN FD on, bit rate switching on
fd | arbitration: prescaler 2 | 1 + 69 + 10 = 80 tq | 500000 bit/s | sample point 87.5 % | SJW 10
fd | data:        prescaler 2 | 1 + 14 + 5 = 20 tq | 2000000 bit/s | sample point 75.0 % | SJW 5
fd | transmitter delay compensation on | offset 28 | filter 0 (kernel clock periods)
fd T 00:00:01.076 00FD0016 [64] FD BRS #1
fd R 00:00:01.079 00FD0016 [64] FD BRS #1 data ok
...
fd T 00:00:10.082 00FD0016 [64] FD BRS #10
fd | tx 10 (failed 0) | rx own 9, pc 0, other 0 | not FD 0, no BRS 0, bad data 0 | echoed 0 (failed 0)
fd | TEC 0 REC 0 bus-off 0 | last error arbitration -, data none | TDCV 30 (375 ns) | tx full 0, fifo lost 0, queue full 0
fd test | loopback: 10 sent, 9 received back, 0 bad, 0 not FD, 0 without BRS PASS
fd R 00:00:10.113 00FD0016 [64] FD BRS #10 data ok
...
fd | tx 20 (failed 0) | rx own 19, pc 0, other 0 | not FD 0, no BRS 0, bad data 0 | echoed 0 (failed 0)
fd | TEC 0 REC 0 bus-off 0 | last error arbitration -, data none | TDCV 30 (375 ns) | tx full 0, fifo lost 0, queue full 0
```

- Every frame came back as FD with BRS, 64 bytes, data intact. "9 of 10"
  at the check is the frame still in flight; it arrived 30 ms later.
- `TDCV 30 (375 ns)` was labelled wrongly in this build. RM0468: TDCV is
  the secondary sample point, measured delay + offset. So 30 = offset 28 +
  2 kernel clock periods (25 ns) of delay inside the chip. The status line
  now prints the delay and TDCV separately.
- About 3 ms from `fd T` to `fd R`: unconfirmed, mostly the time to print
  the `fd T` line at 115200 baud; a 64-byte frame at these rates is well
  under 1 ms on the wire.
- Free heap 12648 B: more than the NMEA 2000 build, which has the library.

### Board alone on the bus (`CAN_FD_TEST=ON`, `CAN_TRANSCEIVER=ON`)

Board, Click and WeAct wired as before; no PC program had the WeAct open, so
nothing acknowledged the frames. COM10, excerpt:

```
fd | FDCAN1 normal | kernel 80000000 Hz | CAN FD on, bit rate switching on
fd | arbitration: prescaler 2 | 1 + 69 + 10 = 80 tq | 500000 bit/s | sample point 87.5 % | SJW 10
fd | data:        prescaler 2 | 1 + 14 + 5 = 20 tq | 2000000 bit/s | sample point 75.0 % | SJW 5
fd | transmitter delay compensation on | offset 28 | filter 0 (kernel clock periods)
fd T 00:00:01.086 00FD0016 [64] FD BRS #1
...
fd T 00:00:10.085 00FD0016 [64] FD BRS #10
fd | tx 10 (failed 0) | rx own 0, pc 0, other 0 | not FD 0, no BRS 0, bad data 0 | echoed 0 (failed 0)
fd | TEC 128 REC 0 bus-off 0 | last error arbitration -, data ack | TX-to-RX delay 16 (200 ns), TDCV 44 | tx full 0, fifo lost 0, queue full 0
...
fd T 00:00:16.077 00FD0016 [64] FD BRS #16
fd T #17: Tx FIFO full, not sent
...
fd | tx 16 (failed 14) | rx own 0, pc 0, other 0 | not FD 0, no BRS 0, bad data 0 | echoed 0 (failed 0)
fd | TEC 128 REC 0 bus-off 0 | last error arbitration -, data ack | TX-to-RX delay 16 (200 ns), TDCV 44 | tx full 14, fifo lost 0, queue full 0
```

- TX-to-RX delay through the pins, the TLE9252V and back: 16 kernel clock
  periods, 200 ns, the same in every status line (loopback: 25 ns). That is
  40 % of a 500 ns data bit, so transmitter delay compensation is needed at
  2 Mbit/s. Not yet compared with the TLE9252V datasheet.
- TEC 128 and an acknowledge error, as expected with no other active node.
  The error showed as the data-phase code (DLEC), not the arbitration one;
  unconfirmed why.
- 16 frames went into the 16-element Tx FIFO, then "Tx FIFO full": the
  first frame is retried for ever, as in the classic "board alone" run.

### Against the WeAct with CAN FD (`CAN_FD_TEST=ON`, `CAN_TRANSCEIVER=ON`)

Bus: the board with the Click and the WeAct USB to CAN V2, 120 Ω at each
end. PC side: n2k-pc-tools `scripts/can_fd_test.py` (CAN FD support for the
WeAct added in n2k-pc-tools PR #10). The board was reset a few seconds
before the run.

The WeAct's own timing (read with `--probe`): 160 MHz clock, arbitration
prescaler 8, 1 + 34 + 5 = 40 tq, 87.5 %; data prescaler 2, 1 + 29 + 10 =
40 tq, 75 %. Different tq from the board's, same bit rates and sample
points.

```
python scripts\can_fd_test.py --adapter weact --duration 20
can_fd_test: WeAct USB to CAN V2 (candleLight, gs_usb index 0), 500000 bit/s arbitration, 2000000 bit/s data
  arbitration: prescaler 8 | 1 + 34 + 5 = 40 tq | sample point 87.5 % | SJW 4
  data: prescaler 2 | 1 + 29 + 10 = 40 tq | sample point 75.0 % | SJW 10
board 00FD0016 [64] FD BRS ESI #1 data ok
board 00FD0016 [64] FD BRS #2 data ok
...
board 00FD0016 [64] FD BRS #25 data ok

[PASS] 1 board frames: FD, BRS, 64 bytes, data ok, about 1 per second: 25 good, 0 bad in 20 s, counters [1]..[25], gaps 0
[PASS] 2 every PC frame echoed back intact (FD, BRS, 64 bytes): sent 98, echoed 98, missing 0, bad 0, send failed 0, round trip median 5.7 ms, max 10.4 ms
[PASS] 3 no error frames and no other frames: error frames 0, other frames 0

RESULT PASS: 3 passed, 0 failed
```

- Board to PC: 25 of 25 frames intact. The frames queued before the WeAct
  was opened went out at the start, hence 25 in 20 s.
- PC to board and back: 98 of 98 echoes intact.
- Frame #1 carried ESI: the board was error passive (TEC 128, nobody had
  acknowledged it yet) when it sent it.
- Round trip 5.7 ms median: unconfirmed, mostly USB and the board printing
  its `fd R` line before the echo.
- COM10 was not recorded for this run.

### Against the PCAN-USB FD with CAN FD, three devices on the bus

A Y cable added the PCAN-USB FD to the bus: board + Click, WeAct, PCAN-USB
FD. CANH to CANL with everything unplugged: about 65 Ω (two terminators,
the Click's and the WeAct's; the rest unconfirmed, contacts and leads). The
WeAct stayed connected but was not opened, so it stayed off the bus.

`can_fd_test.py --adapter pcan-fd --duration 20`: the PCAN-USB FD with the
board's own timing (80 MHz, prescaler 2, 80 tq / 20 tq), through python-can.
The board was reset a few seconds before. Result lines:

```
[PASS] 1 board frames: FD, BRS, 64 bytes, data ok, about 1 per second: 23 good, 0 bad in 20 s, counters [1]..[23], gaps 0
[PASS] 2 every PC frame echoed back intact (FD, BRS, 64 bytes): sent 98, echoed 98, missing 0, bad 0, send failed 0, round trip median 5.7 ms, max 11.7 ms
[PASS] 3 no error frames and no other frames: error frames 0, other frames 0

RESULT PASS: 3 passed, 0 failed
```

Then the WeAct again on the same three-device bus, the PCAN-USB FD
connected but not opened (`can_fd_test.py --adapter weact --duration 20`,
board reset a few seconds before). The start of the output was not
captured; the rest:

```
board 00FD0016 [64] FD BRS #6 data ok
...
board 00FD0016 [64] FD BRS #23 data ok

[PASS] 1 board frames: FD, BRS, 64 bytes, data ok, about 1 per second: 23 good, 0 bad in 20 s, counters [1]..[23], gaps 0
[PASS] 2 every PC frame echoed back intact (FD, BRS, 64 bytes): sent 98, echoed 98, missing 0, bad 0, send failed 0, round trip median 5.7 ms, max 7.9 ms
[PASS] 3 no error frames and no other frames: error frames 0, other frames 0

RESULT PASS: 3 passed, 0 failed
```

### Result

CAN FD works between the board (FDCAN1 + TLE9252V Click) and two different
adapters, the WeAct (its own 160 MHz timing) and the PCAN-USB FD (the
board's timing), at 500 kbit/s / 2 Mbit/s with 64-byte frames, in both
directions, with no errors.

## Classic NMEA 2000 run with three devices on the bus (2026-12-27)

Back to the NMEA 2000 node build (`CAN_FD_TEST=OFF`, `CAN_TRANSCEIVER=ON`,
FDCAN1 at 80 MHz, 250 kbit/s), built and flashed with F5. Same bus as the
CAN FD runs: board + Click, WeAct, PCAN-USB FD on a Y cable, about 65 Ω.
For the first time two adapters were open on the bus at once, both in normal
(acknowledging) mode:

- the WeAct as the sniffer, in one window:
  `n2k_sniff.py --adapter weact --log captures\three_node.txt`
- the PCAN-USB FD as the checker, in a second window while the sniffer ran:
  `n2k_check_node.py --adapter pcan-fd --heartbeat --conflict`

Both scripts are in n2k-pc-tools. COM10 was recorded from about 3 s after
reset, so the start-up lines (mode and timing) are not in it.

### Checker (PCAN-USB FD)

```
checker: PCAN-USB FD (device ID 0, classic CAN), 250000 bit/s
Answers to the request from address 254: [22]
Checker claimed address 90, NAME 0x40328200FFC0000A (unique 10, manufacturer 2046, function 130, class 25, instance 0)
Nodes on the bus (1):
   22  0xC0328200FFC00002 (unique 2, manufacturer 2046, function 130, class 25, instance 0)
[PASS] 1 target found (manufacturer 2046, unique number 2): address 22
[PASS] 2 checker address not contested
      length               134
      n2k_version          2101
      product_code         1
      model_id             h723zg-n2k test node
      software_version     0.1.0 Dec 27 2026
      model_version        Nucleo-H723ZG
      serial_code          H723-0001
      certification_level  0
      load_equivalency     1
[PASS] 3 Product Information (126996): 134 bytes, model 'h723zg-n2k test node'
      transmit list [59392, 59904, 60160, 60416, 60928, 126208, 126464, 126993, 126996, 126998, 127250]
      receive list  [59392, 59904, 60160, 60416, 60928, 65240, 126208, 127250]
[PASS] 4 transmit list (126464) contains 127250
[PASS] 5 NAK (59392) for a request for 129025: answers [(1, 129025)]
Listening 5 s for PGN 127250 from 22 ...
[PASS] 6 PGN 127250 about once a second, SID counting up: 5 in 5 s, SIDs [32, 33, 34, 35, 36]
      headings (deg) [32.0, 33.0, 34.0, 35.0, 36.0]
Waiting up to 65 s for a heartbeat ...
[PASS] 7 heartbeat (126993): interval 60000 ms
Checker claims the node's address 22 with its lower NAME ...
[PASS] 8 node moves to a new address after losing a conflict: claimed 23

RESULT PASS: 8 passed, 0 failed
```

### Sniffer log (WeAct)

`captures\three_node.txt` in n2k-pc-tools, YD RAW: 144 frames from
12:11:15.659 to 12:12:44.461. The sniffer's own summary line was not
recorded, and YD RAW holds only data frames, so this log does not show
the error-frame count. Taken from the log:

| Time | Frames | What |
|---|---|---|
| 12:11:15.659 to .664 | `18EEFF16`, 12 × `09F11216`, `1DF01116` | The board's backlog going out as soon as the WeAct opened: address claim, heading SIDs 0 to 11, heartbeat |
| 12:11:16.433 onwards | `09F11216` | Heading once a second |
| 12:11:32.241 / .245 | `18EAFFFE`, `18EEFF16` | Request for Address Claim from 254; the board answers 4 ms later |
| 12:11:33.742 | `18EEFF5A` | The checker claims 90 |
| 12:11:33.992 / .997 | `18EAFF5A`, `18EEFF16` | The checker's request; the board answers 5 ms later |
| 12:11:35.493 to .647 | `18EA165A` × 3, `19EE5A16`, `19F01416`, `18E85A16` | Requests for 126996, 126464, 129025; Product Information and the PGN lists as Fast Packet; NAK for 129025 10 ms after its request |
| 12:12:13.639 | `1DF01116` | Heartbeat |
| 12:12:13.642 | `18EEFF16` with NAME ending `40` | The checker claims 22 with its lower NAME |
| 12:12:13.649 | `18EEFF17` | The board claims 23, 7 ms later |
| 12:12:14.461 onwards | `09F11217` | Heading from 23, SID 70 onwards |

- Heading: 101 frames, SIDs 0 to 100. None missing and no gap over 1.2 s
  between frames, across the address change.
- The backlog was 12 headings this time, not the 53 plus lost SIDs seen on
  2026-12-25. The board had run alone for only about 12 s after flashing,
  so its transmit queue never filled.
- The two heartbeats in the log are 58 s apart, not 60. COM10 explains it
  (below): the board sent them exactly 60 s apart, and the first one waited
  in the queue until the WeAct opened.

### Board console (COM10)

The `tick`, `blink` and heading `T` lines are left out here. The board's
times count from reset, which was at about 12:11:03.39 PC time: its second
heartbeat, 00:01:10.245, is 12:12:13.639 in the sniffer log.

```
n2k | address 22 | can tx 11 rx 0, tx full 0, fifo lost 0, queue full 0 | TEC 128 REC 0 bus-off 0 | echoes dropped 0 | stack 4496 B | heap 7872 B
n2k T 00:00:10.245 1DF01116 60 EA 00 FF FF FF FF FF
n2k | address 22 | can tx 22 rx 0, tx full 0, fifo lost 0, queue full 0 | TEC 106 REC 0 bus-off 0 | echoes dropped 0 | stack 4496 B | heap 7872 B
n2k R 00:00:28.869 18EAFFFE 00 EE 00
n2k T 00:00:28.872 18EEFF16 02 00 C0 FF 00 82 32 C0
n2k rx | PGN 59904 from 254 to 255, 3 bytes
n2k | address 22 | can tx 33 rx 1, tx full 0, fifo lost 0, queue full 0 | TEC 95 REC 0 bus-off 0 | echoes dropped 0 | stack 4272 B | heap 7872 B
n2k R 00:00:30.369 18EEFF5A 0A 00 C0 FF 00 82 32 40
n2k rx | PGN 60928 from 90 to 255, 8 bytes
n2k R 00:00:30.619 18EAFF5A 00 EE 00
n2k T 00:00:30.622 18EEFF16 02 00 C0 FF 00 82 32 C0
n2k rx | PGN 59904 from 90 to 255, 3 bytes
n2k R 00:00:32.119 18EA165A 14 F0 01
n2k T 00:00:32.122 19F01416 00 86 35 08 01 00 68 37
...   (20 frames of Product Information, 4.6 to 4.9 ms apart)
n2k T 00:00:32.211 19F01416 13 00 01 FF FF FF FF FF
n2k rx | PGN 59904 from 90 to 22, 3 bytes
n2k R 00:00:32.219 18EA165A 00 EE 01
n2k T 00:00:32.222 19EE5A16 00 22 00 00 E8 00 00 EA
...   (5 frames of the transmit list, then 4 of the receive list)
n2k T 00:00:32.260 19EE5A16 23 ED 01 12 F1 01 FF FF
n2k rx | PGN 59904 from 90 to 22, 3 bytes
n2k R 00:00:32.268 18EA165A 01 F8 01
n2k T 00:00:32.272 18E85A16 01 FF FF FF FF 01 F8 01
n2k rx | PGN 59904 from 90 to 22, 3 bytes
n2k | address 22 | can tx 74 rx 6, tx full 0, fifo lost 0, queue full 0 | TEC 54 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k | address 22 | can tx 84 rx 6, tx full 0, fifo lost 0, queue full 0 | TEC 44 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k | address 22 | can tx 94 rx 6, tx full 0, fifo lost 0, queue full 0 | TEC 34 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k | address 22 | can tx 104 rx 6, tx full 0, fifo lost 0, queue full 0 | TEC 24 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k T 00:01:10.245 1DF01116 60 EA 01 FF FF FF FF FF
n2k R 00:01:10.250 18EEFF16 0A 00 C0 FF 00 82 32 40
n2k T 00:01:10.254 18EEFF17 02 00 C0 FF 00 82 32 C0
n2k rx | PGN 60928 from 22 to 255, 8 bytes
n2k | address changed to 23
n2k | address 23 | can tx 116 rx 7, tx full 0, fifo lost 0, queue full 0 | TEC 12 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k | address 23 | can tx 126 rx 7, tx full 0, fifo lost 0, queue full 0 | TEC 2 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
n2k | address 23 | can tx 136 rx 7, tx full 0, fifo lost 0, queue full 0 | TEC 0 REC 0 bus-off 0 | echoes dropped 0 | stack 4132 B | heap 7840 B
```

- Heartbeats at 00:00:10.245 and 00:01:10.245: exactly 60 s apart. The
  first one was queued at about 12:11:13.6 PC time while nobody acknowledged,
  and reached the bus with the backlog at 12:11:15.663.
- The board answers each request 3 to 4 ms after it is received.
- TEC 128 at 10 s (error passive, nobody acknowledging yet), then down 1 for
  each frame sent, reaching 0 at 1:40. REC stayed 0.
- `tx full 0, fifo lost 0, queue full 0` and `bus-off 0` throughout.
- `rx 7`: the 7 frames the node took in (the requests from 254 and 90, the
  checker's claim of 90, its 3 requests to 22, and its claim of 22).

### Result

The node build passes all 8 checks with three devices on the bus and two
adapters acknowledging at once. The WeAct sniffer saw every frame of the
checker's run with no missing heading SIDs. The board's console agrees
frame for frame, and shows no transmit or receive losses.
