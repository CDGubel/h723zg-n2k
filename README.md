# h723zg-n2k

NMEA2000 basic sniffer and future node, using the Nucleo H723ZG board from ST
and the SN65HVD230 VP230 CAN Board Network Transceiver.

Personal, non-commercial project. Not NMEA 2000 certified.

## Origin

Copied from [h723zg-blinky](https://github.com/CDGubel/h723zg-blinky) at
commit `e646796`: STM32H723ZG at 550 MHz, FreeRTOS, lwIP Ethernet, USB CDC,
`printf` over the ST-LINK VCP. CMake + Ninja presets, STM32CubeCLT 1.22.0.

## Docs

- `docs/NMEA2000_NODE_KICKOFF.md`: goals, design notes and the phase plan.
- `docs/bring-up-notes.md`, `docs/peripheral-roadmap.md`: carried over from
  the blinky template; they describe the template's bring-up.

## Bench safety

The SN65HVD230 module is not isolated. Bench use only; never connect this
setup to a boat's NMEA 2000 backbone.
