# NMEA 2000 node and sniffer on the NUCLEO-H723ZG: kickoff brief

Written 2026-11-27 for a new Claude Code chat. Read it all before doing
anything, then confirm the open questions in section 10 with the user before
writing code.

---

## 1. Goal

Build an NMEA 2000 (N2K) node on the NUCLEO-H723ZG, in two roles:

1. **Sniffer**: receive every frame on an N2K bus, timestamp it and stream it
   to a PC in a format existing tools can decode.
2. **Node**: a proper N2K participant (address claim, product information,
   heartbeat) that can later send real data from the user's own sensors.

The long-term aim is custom modules for the user's future sailboat. This is
personal, non-commercial use: no certification is needed, but nothing may be
marketed as "NMEA 2000 certified".

## 2. Starting point: the h723zg-blinky template

`C:\STM32\projects\h723zg-blinky` (GitHub `CDGubel/h723zg-blinky`, a private
repository; last commit `e646796`) is a working, documented project. **Read
its two docs first**:

- `docs/bring-up-notes.md`: toolchain, the four faults found during bring-up,
  caches and MPU, debugging techniques.
- `docs/peripheral-roadmap.md`: memory map for DMA buffers, **FDCAN pin
  conflicts (section 5)**, FDCAN notes (section 7), template notes (section 9).

What it already has, all verified on the board:

| | |
|---|---|
| MCU | STM32H723ZGT6 at 550 MHz (HSE 8 MHz **bypass** from the ST-LINK MCO) |
| RTOS | FreeRTOS (CMSIS-RTOS v2, heap_4, 32 KB heap), `configCHECK_FOR_STACK_OVERFLOW` on |
| Console | `printf` over USART3 to the ST-LINK VCP (PD8/PD9), thread-safe `rt_printf` |
| Ethernet | lwIP, DHCP, ping; I+D caches on, MPU non-cacheable regions in RAM_D2 |
| USB | OTG_HS in FS mode, CDC device, both directions |
| Build | STM32CubeCLT 1.22.0 (gcc 14.3.1), CMake + Ninja presets, CubeMX 6.18.1, HAL H7 V1.13.0 |
| Debug | VS Code + Cortex-Debug over the ST-LINK GDB server |
| FDCAN clock | already configured: **137.5 MHz from PLL1Q** (`RCC.FDCANFreq_Value` in the `.ioc`) |

Environment rules learned the hard way (from the bring-up notes):

- Keep every compiled path free of spaces (the Windows user name has one).
  Projects live under `C:\STM32\projects`.
- The VS Code extension "STM32Cube Debug Core" must stay disabled; it silently
  cancels debug launches.
- Ninja does not track the linker script: delete the `.elf` after editing it.
- Keep CubeMX-generated files' edits inside `USER CODE` blocks.
- With the D-cache on, any DMA buffer must be in a non-cacheable MPU region.
  (FDCAN does not use DMA, see section 5.)

Note: the template has one uncommitted change, in `.vscode/tasks.json` (a
"build active file" task for `C:\TDM-GCC-32`). It looks accidental; ask the
user before copying it.

## 3. What the user has

- NUCLEO-H723ZG (the template board).
- One **SN65HVD230 ("VP230") CAN transceiver module**, arriving in a few days.
  3.3 V, not isolated. These modules usually carry a 120 ohm terminator; check
  the module (measure CANH-CANL unpowered).
- **PEAK PCAN-USB adapters** (used by the user's Python framework, channels
  `PCAN_USBBUS1` / `PCAN_USBBUS2`). A PCAN adapter is the **second node** the
  roadmap says a real CAN test needs, and also an independent sniffer to check
  the board against.
- A Python framework, `ecu-can`, at
  `C:\Projects\Python_projects\can_xcp_uds_framework` (see section 7).
- No boat bus yet. Everything is bench work for now.

## 4. NMEA 2000 essentials the code must get right

N2K is built on SAE J1939 / ISO 11783 ideas, on classic CAN:

- **250 kbit/s, 29-bit extended IDs only**, classic CAN (no FD), sample point
  around 87.5 %.
- **29-bit ID layout**: priority (3 bits) | reserved (1) | data page (1) |
  PDU format PF (8) | PDU specific PS (8) | source address SA (8).
  - PF < 240 (PDU1, addressed): PS is the destination address and is **not**
    part of the PGN.
  - PF >= 240 (PDU2, broadcast): PS is part of the PGN.
  - Getting this split wrong is the classic first bug; unit-test it.
- **Single-frame PGNs**: 8 data bytes.
- **Fast Packet** (most N2K multi-frame PGNs, up to 223 bytes): byte 0 of each
  frame = sequence counter (upper 3 bits) and frame counter (lower 5 bits);
  frame 0 carries the total length in byte 1 and 6 data bytes; later frames
  carry 7. Frames from different senders and sequences interleave, so
  reassembly is keyed by (source, PGN, sequence).
- **ISO Transport Protocol** (TP.CM / TP.DT, PGNs 60416 / 60160) is used by a
  few PGNs; support can come later.
- **Network management** a node must do:
  - ISO Address Claim, PGN 60928 (64-bit NAME, arbitration by NAME, re-claim
    on conflict);
  - answer ISO Request, PGN 59904;
  - Product Information, PGN 126996;
  - Heartbeat, PGN 126993;
  - PGN lists, PGN 126464.
- The official PGN database is proprietary. The open definitions are
  reverse-engineered, in **canboat** (`canboat.json`).

Do not use a real manufacturer's code in the NAME. Use the code the chosen
library documents for experimental or unregistered devices, and confirm it with
the user.

## 5. FDCAN on this board

- **Instance and pins** (peripheral-roadmap section 5):
  - FDCAN1 on PA11/PA12 clashes with USB, so use **PB8/PB9 or PD0/PD1**.
  - FDCAN2 must use PB5/PB6 (PB13 is Ethernet).
  - FDCAN3 is free on PD12/PD13.
  - Recommendation: **FDCAN1 on PD0/PD1**, keeping PB8/PB9 (the Arduino I2C
    pins) free for sensors. Confirm the header positions in UM2407 before
    wiring.
- **No DMA**: FDCAN has its own Message RAM and FIFOs. Work by interrupt
  (Rx FIFO 0 new-message callback), and size the Message RAM consistently:
  - classic frames, 8-byte elements;
  - 1 or 2 extended filters (or a global "accept non-matching extended into
    FIFO 0");
  - Rx FIFO 0 of 32 to 64 elements;
  - Tx FIFO of 8 to 16 elements.
  - The Message RAM (2560 words) is shared by all three instances; mismatched
    sizes misbehave silently.
- **Bit timing from the existing 137.5 MHz kernel clock**:
  - prescaler 11 gives 12.5 MHz and 50 tq per bit;
  - 1 sync + NominalTimeSeg1 43 + NominalTimeSeg2 6 puts the sample point at
    88 %;
  - SJW 4.
  - Verify these against the reference manual (RM0468) and by exchanging
    frames with a PCAN at 250 kbit/s.
  - An alternative is the 8 MHz HSE: 32 tq, 1+27+4, exactly 87.5 %. But on
    this board HSE comes from the ST-LINK, so it is not for a final design.
- **Start with internal loopback** (`FDCAN_MODE_INTERNAL_LOOPBACK`). It needs
  no transceiver, so it can be done before the module arrives.
- **Sniffer mode** is `FDCAN_MODE_BUS_MONITORING` (silent: never ACKs, never
  transmits). That is right on a real boat bus. On a two-node bench (board and
  PCAN), the silent board gives no ACK, so the PCAN's frames fail. Use normal
  mode on the bench, or add a third node.
- **Timestamps**: a free-running 32-bit timer at 1 MHz (TIM2 or TIM5), read in
  the RX interrupt, is simpler than the FDCAN timestamp counter.
- **Robustness**:
  - handle bus-off with automatic recovery;
  - count RX FIFO overruns and error-counter changes, and report them, because
    the sniffer's worth depends on knowing what it missed.

## 6. Software: what to reuse, what to write

**Node stack**: **ttlappalainen/NMEA2000** (C++, said to be MIT-licensed;
verify the licence file). It handles address claim, product info, heartbeat,
fast packet and the PGN helpers (`N2kMessages.h`). It is hardware-independent
through a small port class:

- Derive from `tNMEA2000` and implement `CANOpen()`, `CANSendFrame()` and
  `CANGetFrame()` on top of the HAL FDCAN driver.
- Provide `millis()`.
- Call `ParseMessages()` regularly from one task.
- Existing STM32 ports target the older bxCAN, so expect to write an H7
  FDCAN port (about 150 lines). Search for an existing one first and report
  what was found.

Integration risks to plan for:

- **The template is C only**: `CMakeLists.txt` has `enable_language(C ASM)`.
  Add CXX, with `-fno-exceptions -fno-rtti`, and keep the C/C++ boundary to
  one `extern "C"` port file.
- **Memory allocation**: the library allocates with `new` (newlib `malloc`,
  outside the FreeRTOS heap). Either do all of its set-up before the
  scheduler starts, or make `malloc` thread-safe
  (`configUSE_NEWLIB_REENTRANT`, malloc lock hooks). Check where `_sbrk`
  places the heap (DTCM) and how much room is left.
- **Task structure**:
  - the RX interrupt pushes frames into a FreeRTOS queue or stream buffer;
  - one N2K task feeds `CANGetFrame()` from it and calls `ParseMessages()`;
  - TX goes through the Tx FIFO, with the library's own queueing when the
    FIFO is full;
  - stack sizes are measured, not guessed (see bring-up fault 4).

**Sniffer output format**: stream frames as text over USB CDC (or the VCP at
first) in a format the open tools already read. **Yacht Devices "RAW"**, one
frame per line, is a good choice:

```
hh:mm:ss.ddd R 19F51323 01 02 03 04 05 06 07 08
```

canboat's `analyzer` and Signal K's `canboatjs` are believed to read it;
verify that before committing to it. The same text can later go out over UDP
on the Ethernet that already works, which makes a Wi-Fi-free N2K-to-Ethernet
gateway for OpenCPN or Signal K.

**PC-side decoding**: **canboat** (`analyzer`, `canboat.json`). Python
alternatives exist on PyPI; evaluate them rather than writing a PGN database.

## 7. The user's Python framework (`ecu-can`)

At `C:\Projects\Python_projects\can_xcp_uds_framework` (GitHub
`CDGubel/can_xcp_uds_framework`, version 0.6.0; the user manual is
`docs/USER_MANUAL.md`). It is a python-can tool for PCAN adapters. On the
N2K bench it is directly useful, unchanged, as the independent second node
and reference sniffer:

| Need | Command (check exact options with `--help`) |
|---|---|
| See frames from the board | `ecu-can listen --interface pcan --channel PCAN_USBBUS2 --bitrate 250000 --duration 30` |
| Record a capture | add `--log capture.asc` (or `.blf`), then `ecu-can decode` later |
| Inject a 29-bit frame | `ecu-can send --interface pcan --channel PCAN_USBBUS2 --bitrate 250000 --extended 0x19F51323 "01 02 03 04 05 06 07 08"` |

Its UDS, ISO-TP, XCP and DBC parts do not apply to N2K. A DBC can describe
single-frame PGNs but not fast packet or address claim, so do not decode N2K
through DBCs.

**Do not change the framework from the N2K chat.** If N2K support in
`ecu-can` becomes worthwhile (for example an `ecu-can n2k` command decoding
with `canboat.json`), propose it to the user as separate work in that repo.

## 8. Suggested phases

Each phase ends with something verified on the bench and committed. Do one at
a time.

| # | Phase | Done when |
|---|---|---|
| 0 | **Copy the template** to `C:\STM32\projects\<name>`. Rename the project (CMake project name, `.ioc`, launch configs). New git repository. Build and flash unchanged | Same console output as the blinky; Ethernet and USB still work |
| 1 | **FDCAN1 internal loopback** at 250 kbit/s, 29-bit, interrupt RX, timer timestamps. No transceiver needed | A sent frame comes back with the same ID and data, printed on the console; the bit timing is shown |
| 2 | **Real bus on the bench**: board + SN65HVD230 + PCAN-USB, two terminators in total. Normal mode | `ecu-can listen` sees the board's frames, and the board prints frames sent by `ecu-can send`; no error frames; the error counters stay at 0 |
| 3 | **Sniffer**: N2K ID decoding (priority, PGN with the PDU1/PDU2 rule, source, destination), YD RAW output over USB CDC, overrun and error counters, a monitoring-mode option | canboat decodes a capture from the board identically to a PCAN capture of the same traffic |
| 4 | **N2K node**: add C++, port the NMEA2000 library to FDCAN, address claim, product info, heartbeat, then one test PGN (for example 130312 temperature or 127508 battery status) | The PCAN capture decoded by canboat shows the claim, the heartbeat, the product info and the test PGN; the board re-claims after an address conflict |
| 5 | **Later**: UDP gateway over Ethernet, real sensors, isolated transceiver, power from the N2K backbone, enclosure and connectors | Planned with the user when phase 4 is done |

## 9. Safety, and the user's working style

**Hardware**:

- The SN65HVD230 is **not isolated**. The board is grounded to the PC through
  USB. Bench use only.
- On a boat, the N2K backbone carries 12 V and its own ground. Never connect
  this setup to a real boat bus without:
  - an isolated transceiver (for example ISO1050 or ADM3053);
  - a proper power arrangement.
- A bus needs exactly two 120 ohm terminators, one at each end, giving
  60 ohm between CANH and CANL with the power off.
- Never transmit on a bus with real equipment until the node logic is proven
  on the bench. A wrong address claim or a flood can upset other devices.

**How the user likes to work** (carried over from the framework project):

- Bench steps one at a time, as a table `Step | Current | Command | Check`.
  Wait for the user's output before the next step.
- The user does all flashing, wiring and powering.
- Commit and push only when the user asks. One branch and one PR per piece
  of work; merge only when asked; delete merged branches.
- Documentation (a `docs/` bring-up notes file like the blinky's) records real
  bench output only. Never write predicted output as measured.
- Use plain words in documentation. Explain any trade-off before acting on
  it.

## 10. Open questions to settle with the user first

1. **Project name and repository**, for example `h723zg-n2k` and a new
   GitHub repository. Should it keep the blinky's git history, or start fresh
   with a first commit noting "copied from h723zg-blinky e646796"?
2. **Keep Ethernet and USB?**
   - The template notes suggest stripping them for focus.
   - For this project they are the output paths (USB CDC for the sniffer,
     Ethernet for a later gateway), so the recommendation is to keep both.
3. **FDCAN1 on PD0/PD1**, or another pin choice?
4. **Sniffer output format**: YD RAW over USB CDC, or another format the user
   already uses (Actisense, candump)?
5. Which **PCAN channel** is free for the N2K bench, given that the B19 bench
   uses `PCAN_USBBUS2`?
6. The **N2K library's licence**, and the manufacturer code to use, confirmed
   before phase 4.
