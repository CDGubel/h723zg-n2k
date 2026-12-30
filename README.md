# h723zg-n2k

An NMEA 2000 test node on an ST Nucleo-H723ZG board, built on the
[ttlappalainen/NMEA2000](https://github.com/ttlappalainen/NMEA2000) library.
It runs on the STM32H723's own FDCAN1 controller with an external CAN
transceiver.

Personal, non-commercial bench project. Not NMEA 2000 certified. Bench use
only: see [Safety](#safety).

## What it does

- **NMEA 2000 node:**
  - claims an address (prefers 22) and moves to another one if it loses a
    conflict;
  - answers requests, including Product Information (126996) and the PGN
    lists (126464), and sends a NAK for PGNs it doesn't have;
  - sends a heartbeat (126993) every 60 s and Vessel Heading (127250) once a
    second (a test value that counts up).
- **Loopback self-test:** with no transceiver wired, the default build runs
  the node against a simulated second node inside the chip and prints
  PASS/FAIL for 6 checks.
- **CAN FD test build:** 64-byte frames at 500 kbit/s / 2 Mbit/s against a
  PC adapter. This is not NMEA 2000.
- **Also on the board:** FreeRTOS, lwIP Ethernet (DHCP), a USB CDC port, and
  a console on the ST-LINK's virtual COM port.

The companion repo [n2k-pc-tools](https://github.com/CDGubel/n2k-pc-tools)
has the PC side: a sniffer, a test node and a node checker that runs 8
PASS/FAIL checks against this board.

**Tested on the bench**, with the results in
[docs/n2k-bring-up-notes.md](docs/n2k-bring-up-notes.md):
- the node checker passed 8/8 through a PEAK PCAN-USB, a PEAK PCAN-USB FD
  and a WeAct USB to CAN V2 (candleLight);
- the CAN FD test passed against the WeAct and the PCAN-USB FD.

## Hardware

| Part | Notes |
|---|---|
| [ST Nucleo-H723ZG](https://www.st.com/en/evaluation-tools/nucleo-h723zg.html) | Its built-in ST-LINK flashes and debugs the board, carries the console, and supplies the 8 MHz clock |
| [MikroE CAN FD Click](https://www.mikroe.com/can-fd-click) (MIKROE-3933, Infineon TLE9252V) | The CAN transceiver. Has a DE-9 connector and a 120 Ω terminator fitted |
| 7 female-to-female Dupont wires | Click to Nucleo |
| A USB to CAN adapter for the PC | Any of these, used with n2k-pc-tools: PEAK PCAN-USB, PEAK PCAN-USB FD, or a candleLight adapter such as the WeAct USB to CAN V2. CAN FD needs the PCAN-USB FD or the WeAct |
| A second 120 Ω terminator | The adapter's own, if it has one (the WeAct has), or a DE-9 terminator |

None of this is isolated. See [Safety](#safety).

## Wiring

Click pins by their mikroBUS labels, to the Nucleo's CN8 and CN9 headers:

| Click pin | TLE9252V pin | Nucleo |
|---|---|---|
| RX | TxD (input) | CN9 pin 27, PD1 (FDCAN1_TX) |
| TX | RxD (output) | CN9 pin 25, PD0 (FDCAN1_RX) |
| CS | EN | CN9 pin 29, PG0 |
| RST | NSTB | CN9 pin 30, PG1 |
| +5V | VCC | CN8 pin 9, 5V |
| +3.3V | VIO (set the VIO SEL jumper to 3V3) | CN8 pin 7, 3V3 |
| GND | GND | CN8 pin 11, GND |

The bus side: the Click's DE-9 has CANH on pin 7, CANL on pin 2 and GND on
pin 3. A cable from it goes to the PC adapter. The bus needs a 120 Ω
terminator at each end. With everything unpowered, measure CANH to CANL:
about 60 Ω means both terminators are there.

More detail is in [docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md),
section 8.

## Quick start

1. **Install the tools:**
   - [STM32CubeCLT](https://www.st.com/en/development-tools/stm32cubeclt.html)
     1.22.0 (compiler, CMake, Ninja, ST-LINK tools);
   - VS Code with the Cortex-Debug extension;
   - git.

   The VS Code files expect CubeCLT in `C:\ST\STM32CubeCLT_1.22.0`. Somewhere
   else, or another version: see "Other tool versions or locations" in
   [docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md), section 2.
2. **Get the code, with the NMEA 2000 library submodule,** into a path
   without spaces:

   ```
   git clone --recursive https://github.com/CDGubel/h723zg-n2k.git
   ```

   After a plain clone, run `git submodule update --init`.
3. **Build:**

   ```
   cmake --preset Debug
   cmake --build --preset Debug
   ```

4. **Flash:** connect the Nucleo's ST-LINK USB port. Then use the VS Code task
   "Flash", or F5 to flash and debug.
5. **Watch the console:** the ST-LINK virtual COM port at 115200 8-N-1. It
   appears as COM*n* on Windows. Open it before resetting the board, so you
   also see the start-up lines. The default build runs the loopback
   self-test and ends with:

   ```
   n2k test | RESULT PASS: 6 passed, 0 failed
   ```

6. **Go on the bus:** wire the Click as shown above and build with the
   transceiver on:

   ```
   cmake --preset Debug -DCAN_TRANSCEIVER=ON
   cmake --build --preset Debug
   ```

   Flash, then check the node from the PC with n2k-pc-tools'
   `n2k_check_node.py`.

### Builds

| CMake options | What runs |
|---|---|
| (default) `CAN_TRANSCEIVER=OFF` | The NMEA 2000 node in internal loopback, with the 6-step self-test. The transceiver stays in Stand-by |
| `-DCAN_TRANSCEIVER=ON` | The NMEA 2000 node on a real bus at 250 kbit/s |
| `-DCAN_FD_TEST=ON` | The CAN FD test instead of the node. Add `-DCAN_TRANSCEIVER=ON` to use the bus |

CMake remembers the options in `build/Debug`. Pass them again with `=OFF` to
go back.

## Safety

- **The transceiver isn't isolated.** Neither is the USB adapter, nor the
  Nucleo. A fault or a ground difference on a boat can damage the boat's
  equipment, the board and the PC. Bench use only: never connect this setup
  to a boat's NMEA 2000 backbone.
- **The node uses manufacturer code 2046,** which isn't assigned to any
  manufacturer. Never put a real manufacturer's code in it.
- **The default build keeps FDCAN1 in internal loopback** and the transceiver
  in Stand-by, so a fresh build never drives a bus.

## Docs

- [docs/DEVELOPER_GUIDE.md](docs/DEVELOPER_GUIDE.md): how the firmware is
  built and how to add your own code: tasks, memory, interrupts, the console,
  the CAN driver API and the NMEA 2000 node.
- [docs/n2k-bring-up-notes.md](docs/n2k-bring-up-notes.md): measured bench
  results, phase by phase.
- [docs/n2k-ecosystem.md](docs/n2k-ecosystem.md): the open-source NMEA 2000
  libraries and tools this builds on, and how they fit together.
- [docs/NMEA2000_NODE_KICKOFF.md](docs/NMEA2000_NODE_KICKOFF.md): goals,
  design notes and the phase plan.
- `docs/Marine-protocol-CAN-based-communications.docx`,
  `docs/PYTHON-NMEA2000.docx`: background notes on NMEA 2000 and the Python
  libraries.
- [docs/bring-up-notes.md](docs/bring-up-notes.md),
  [docs/peripheral-roadmap.md](docs/peripheral-roadmap.md): carried over
  from the template below. They describe the template's bring-up.

## Origin

Started as a copy of h723zg-blinky, a private template repository, at its
commit `e646796`: the STM32H723ZG at 550 MHz, FreeRTOS, lwIP Ethernet, USB
CDC, and `printf` over the ST-LINK virtual COM port. Built with CMake + Ninja
presets and STM32CubeCLT 1.22.0. Everything this project needs from it is in
this repository, including its two docs, `docs/bring-up-notes.md` and
`docs/peripheral-roadmap.md`.

## Licence

The code and docs written for this project are under the MIT licence: see
[LICENSE](LICENSE). That covers `App/`, `cmake/`, the CMake and VS Code
files, `docs/`, and the user-code sections of the CubeMX-generated files.

The third-party code included here keeps its own licence:

| Path | From | Licence |
|---|---|---|
| `lib/NMEA2000` (submodule) | Timo Lappalainen | MIT |
| `Drivers/STM32H7xx_HAL_Driver` | STMicroelectronics | BSD-3-Clause |
| `Drivers/CMSIS` | Arm, STMicroelectronics | Apache-2.0 |
| `Drivers/BSP` | STMicroelectronics | ST's terms, in the file headers |
| `Middlewares/Third_Party/FreeRTOS` | Amazon (the kernel); Arm (`CMSIS_RTOS_V2`) | MIT (the kernel); Apache-2.0 (`CMSIS_RTOS_V2`) |
| `Middlewares/Third_Party/LwIP` | Swedish Institute of Computer Science and contributors | BSD-3-Clause |
| `Middlewares/ST/STM32_USB_Device_Library` | STMicroelectronics | SLA0044: only for use on ST devices |
| `Core/`, `USB_DEVICE/`, `LWIP/`, `startup_stm32h723xx.s`, `STM32H723xG_flash.ld` | Generated by STM32CubeMX | STMicroelectronics copyright, as in each file's header |

Each folder's `LICENSE` file, or each file's header, has the exact terms.
