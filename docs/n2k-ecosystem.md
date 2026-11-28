# NMEA 2000 open-source ecosystem: what we use and why

Checked 2026-11-28 against each project's own repository. Replaces the two
collected notes ("Marine protocol can-based communications" and
"PYTHON NMEA2000"), which were search-engine summaries with some errors
(listed at the end).

---

## 1. Summary

| Role | Choice | Licence | Where it runs |
|---|---|---|---|
| Node stack in the firmware | **ttlappalainen/NMEA2000** (C++) | MIT | STM32, through our own FDCAN port |
| PGN database and decoder | **canboat** | Apache-2.0 | PC (and inside the Python library) |
| PC tools (sniffer, test node, GUI) | **nmea2000** (Python, tomer-w) + python-can | Apache-2.0 / LGPL-3.0 | Windows, project `n2k-pc-tools` |
| Sniffer output format | **Yacht Devices RAW** text | | Read directly by canboat and by `nmea2000` |

All three are free to use in a personal project. None of this makes a device
"NMEA 2000 certified" (see section 6).

---

## 2. ttlappalainen/NMEA2000 (firmware node stack)

<https://github.com/ttlappalainen/NMEA2000>

- **MIT licence** (stated in the README and in `src/NMEA2000.h`).
- Active: last commit 27 Nov 2026. The README says it is used in several
  commercial certified devices.
- Handles what a node must do: ISO address claim, product information,
  heartbeat, ISO requests, PGN lists, Fast Packet, and helpers for building
  and parsing PGNs (`N2kMessages.h`).

### Porting it to this board

A port is a class derived from `tNMEA2000` with three functions:

| Library function | Our driver (`App/Src/can_bus.c`) |
|---|---|
| `bool CANOpen()` | `can_bus_start()` |
| `bool CANSendFrame(unsigned long id, unsigned char len, const unsigned char *buf, bool wait_sent)` | `can_bus_send()` |
| `bool CANGetFrame(unsigned long &id, unsigned char &len, unsigned char *buf)` | `can_bus_receive(&frame, 0)` |

So the existing driver already has the right shape. What the port also
needs:

- **C++ in the build.** The project is C only today (`enable_language(C
  ASM)`). Add CXX with `-fno-exceptions -fno-rtti`, and keep the C/C++
  boundary to one port file.
- **`millis()`**, from the FreeRTOS tick or TIM2.
- **Memory.** The library allocates with `new`: its buffers when `Open()`
  first runs, and objects when devices and product information are set up.
  It does not allocate per frame. Set it up once, from one task, and budget
  the memory (newlib's heap is small and not thread-safe here, see
  `DEVELOPER_GUIDE.md` section 5).
- **One task** owns the library: it feeds received frames in and calls
  `ParseMessages()`.

### Existing STM32 ports (for reference only)

| Port | CAN | Framework | Licence | Use |
|---|---|---|---|---|
| [thementat/NMEA2000_STM32](https://github.com/thementat/NMEA2000_STM32) | FDCAN, STM32H7/G4; defaults to FDCAN1 on PD0/PD1 of the Nucleo-H723ZG | Arduino / PlatformIO | MIT | **Read as a reference.** Only 3 commits, no users, code not reviewed. We write our own port on the HAL |
| [schwinn/NMEA2000_STM32X](https://github.com/schwinn/NMEA2000_STM32X) | bxCAN and FDCAN (F4, G4, U5) | Arduino | **GPLv3** | **Do not copy code from it**: GPLv3 would then apply to the whole firmware |

---

## 3. canboat (PGN database and PC decoder)

<https://github.com/canboat/canboat> — PGN reference:
<https://canboat.github.io/canboat/canboat.html>

- **Apache-2.0 licence** for the code. The PGN database (`canboat.json`) has
  no separate licence; the docs page carries the same Apache-2.0 notice.
- Very active: release v10.0.0 (Nov 2026), commits almost daily.
- The official NMEA database is proprietary. canboat's PGN definitions are
  reverse-engineered from real traffic: very good, but not authoritative.
- Covers standard PGNs and many manufacturer-specific ones.

### On Windows

The C tools are built for Linux and macOS. For Windows there is a prebuilt
Cygwin zip (`canboat-windows-x86_64-<version>.zip`) and a Rust binary; WSL2
is the other option. We mostly will not need it directly: the Python
`nmea2000` package contains canboat's decoder.

### Input formats

`analyzer` reads, among others:

- **Yacht Devices RAW**, directly and auto-detected:
  `19:07:21.014 R 09F8017F 50 C3 ...`. This is why the board's sniffer will
  output this format.
- candump, through `candump2analyzer`.
- `$PCDIN` sentences, Actisense N2K ASCII, and its own CSV format.

---

## 4. nmea2000 (Python, for the PC tools)

<https://github.com/tomer-w/nmea2000> — `pip install nmea2000`

- **Apache-2.0 licence.** Active: v2026.11.3, last commit 23 Nov 2026. Used as
  the back end of the Home Assistant NMEA 2000 integration.
- canboat's decoder compiled in (Rust): decodes and encodes PGNs, including
  Fast Packet.
- **`N2KDevice`**: a complete node on the PC (address claim with NAME
  arbitration, product information, heartbeat, answers to ISO requests).
  This is the PC-side partner for testing the board's node in phase 4.
- Works through **python-can**, so the **PEAK PCAN-USB** works
  (`interface="pcan"`, `channel="PCAN_USBBUS1"`). Also has a `virtual`
  interface for tests with no hardware.
- `nmea2000-cli`: `decode` (any supported text format, including YD RAW),
  `encode`, and `can` for a live bus.
- One Windows wheel for Python 3.11 and later (`cp311-abi3`), so it installs
  on Python 3.13 and 3.14 without a Rust compiler.

Verified on this PC on 2026-11-28 (project `n2k-pc-tools`):
- decode of a YD RAW Vessel Heading frame;
- two simulated nodes on a `virtual` bus resolving an address conflict;
- both PCAN adapters visible to python-can (`PCAN_USBBUS1` PCAN-USB FD,
  `PCAN_USBBUS2` PCAN-USB).

Also verified on 2026-11-28, on a real bus between the two PCAN adapters
(stage 2 of `n2k-pc-tools`): a PC node claiming an address and sending
Vessel Heading and Temperature, decoded live by the other adapter, with 0
error frames.

Things it does that need care (details in the `n2k-pc-tools` README):
- it saves claimed addresses in `%USERPROFILE%\.nmea2000\`;
- its python-can client sends ISO Requests from source address 0 after
  connecting (three, 2 s apart);
- it does not remember the unique number (it saves `unique_number` but reads
  `uniqueNumber`), so the PC node sets it explicitly;
- its default manufacturer code 999 is not unused (see section 6);
- `nmea2000-cli decode --file` decodes but prints nothing.

### Not used

- **python-can + cantools + DBC files**: a DBC can describe single-frame
  PGNs, but not Fast Packet or address claim. Do not decode NMEA 2000 through
  DBC files.
- **Yacht Devices MicroPython `nmea2000` module**: runs only on Yacht
  Devices' own Python gateway hardware.
- **nmea2k** (PyPI): a different Python project, also canboat-based, said to
  follow the C++ library's design. Not checked.

---

## 5. How the pieces fit together on the bench

```
 STM32 board                         Windows PC
 ───────────                         ──────────
 FDCAN1 + transceiver ── CAN bus ─── PCAN-USB ── python-can ── nmea2000 (n2k-pc-tools)
   │                                                            sniffer, test node, GUI
   └─ sniffer: YD RAW over USB CDC ───────────────────────────► nmea2000 decode / canboat analyzer
```

The same frames can be checked from both sides: the board's YD RAW output and
a PCAN capture of the same traffic should decode identically.

---

## 6. Certification, isolation, and safety

- **Certification** only matters for selling or marketing a product as
  "NMEA 2000 certified" (and using the logo). Building and running your own
  nodes needs none. Never describe this project as certified.
- **Manufacturer code** in the NAME: **this project uses 2046**, on the
  board and on the PC (decided 2026-11-28). The Python library's default,
  999, which it calls nonexistent, is decoded by canboat as "Signal K".
  canboat lists no manufacturer for 2046, and ttlappalainen/NMEA2000 uses
  2046 in its examples. Never use a real manufacturer's code.
- **Unique number** in the NAME: each node needs its own. The PC test node
  in `n2k-pc-tools` uses 1 (NAME `0xC0338200FFC00001`), so the board must use
  a different one, and keep it fixed so its NAME does not change between
  power-ups.
- **Isolation**: the SN65HVD230 module and the TLE9252V on the CAN FD Click
  are **not isolated**. On a boat, use an isolated transceiver (ISO1050,
  ADM3053, or a transceiver behind a digital isolator) and a proper power
  arrangement. Bench use only until then.
- NMEA 2000 has no authentication: any node can send anything. Never
  transmit on a bus with real equipment until the node logic is proven on the
  bench.

---

## 7. Corrections to the collected notes

| The notes said | Correct |
|---|---|
| "isolated CAN transceivers (e.g. ISO1050 or SN65HVD230 with digital isolation)" | The SN65HVD230 is **not** isolated. ISO1050 is. |
| Devices "transmitting or reading NMEA 2000 data require formal certification" | Only selling or marketing as certified requires it (the notes themselves say so further down). |
| NMEA2000 C++ has "ready-made ports for ... STM32" | No STM32 port in the library itself; community ports exist (section 2). |
| python-can + cantools with DBC files from canboat to decode | Not suitable for NMEA 2000 (no Fast Packet, no address claim). |
| `nmea2000` "requires Python 3.11+; prebuilt wheels for Windows" | Correct, and the Windows wheel also covers Python 3.14. |
| Sources included Google Shopping links | Not sources. Ignored. |
