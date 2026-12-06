# h723zg-n2k

NMEA2000 basic sniffer and future node, using the Nucleo H723ZG board from ST
and the SN65HVD230 VP230 CAN Board Network Transceiver.

Personal, non-commercial project. Not NMEA 2000 certified.

## Origin

Copied from [h723zg-blinky](https://github.com/CDGubel/h723zg-blinky) at
commit `e646796`: STM32H723ZG at 550 MHz, FreeRTOS, lwIP Ethernet, USB CDC,
`printf` over the ST-LINK VCP. CMake + Ninja presets, STM32CubeCLT 1.22.0.

## Getting the code

The NMEA 2000 library ([ttlappalainen/NMEA2000](https://github.com/ttlappalainen/NMEA2000),
MIT) is a git submodule in `lib/NMEA2000`. Clone with:

```
git clone --recursive https://github.com/CDGubel/h723zg-n2k.git
```

or, after a plain clone, run `git submodule update --init`.

## Docs

- `docs/DEVELOPER_GUIDE.md`: how the firmware is built and how to add your
  own code (tasks, memory, interrupts, console, the CAN driver API).
- `docs/n2k-bring-up-notes.md`: measured bench results, phase by phase.
- `docs/n2k-ecosystem.md`: the open-source NMEA 2000 libraries and tools we
  build on (checked), and how they fit together.
- `docs/NMEA2000_NODE_KICKOFF.md`: goals, design notes and the phase plan.
- `docs/bring-up-notes.md`, `docs/peripheral-roadmap.md`: carried over from
  the blinky template; they describe the template's bring-up.

## Bench safety

The transceivers (CAN FD Click with TLE9252V, SN65HVD230 module) are not
isolated. Bench use only; never connect this setup to a boat's NMEA 2000
backbone. The default build (`CAN_TRANSCEIVER=OFF`) keeps FDCAN1 in internal
loopback and the transceiver in Stand-by.
