# STM32H723ZG / NUCLEO-H723ZG — peripheral inventory and project roadmap

What the silicon offers, what this board actually exposes, what ST already
demonstrates on it, and a suggested order for working through it.

Sources: CubeMX's own MCU database (`db/mcu/STM32H723ZGTx.xml`), its board
definition (`G75_Nucleo_NUCLEO-H723ZG_STM32H723ZGT_Board_AllConfig.ioc`), and
`STM32Cube_FW_H7_V1.13.0/Projects/NUCLEO-H723ZG/`.

---

## 1. The rule that now governs every new peripheral

Since the cache work (section 9 of `bring-up-notes.md`), **the D-cache is on**.
That changes the cost of every DMA-driven peripheral you add from here:

> Any buffer a DMA engine reads or writes must be in a **non-cacheable MPU
> region**, or you must do explicit cache maintenance around every transfer.

Get it wrong and the failure is the one you have already seen: no crash, no
fault, no error — just wrong data, intermittently. This applies to ADC+DMA,
SPI+DMA, I2C+DMA, UART+DMA, all of it. It is *not* a special Ethernet problem;
Ethernet was simply the first one you hit.

Memory currently available for DMA buffers:

| Region | Base | Size | Used | Notes |
|---|---|---|---|---|
| RAM_D1 (AXI) | `0x24000000` | 320 K | 0% | Reachable by DMA1/DMA2/MDMA. Completely free |
| RAM_D2 | `0x30000000` | 32 K | 58% | ~13 K spare. Already has non-cacheable MPU regions |
| RAM_D3 | `0x38000000` | 16 K | 0% | The only RAM **BDMA** can reach. Free |
| DTCM | `0x20000000` | 128 K | ~45% | **No DMA can reach it.** Code, stacks, heap |

The cheapest pattern for a new DMA project: put the buffer in RAM_D2 inside
the existing non-cacheable region, or extend `MPU_Config_Ethernet()` with a
region over whichever part of RAM_D1 you use.

---

## 2. Wired on the board — usable with no extra hardware

CubeMX's board file configures exactly these:

| Peripheral | Pins | Status |
|---|---|---|
| ETH (RMII, LAN8742A PHY) | PA1 PA2 PA7 PB13 PC1 PC4 PC5 PG11 PG13 | **done** — milestone 3 |
| USB_OTG_HS (FS PHY) | PA11 PA12 (+PA9 VBUS, PA10 ID) | **done** — milestone 4 |
| USART3 → ST-LINK VCP | PD8 PD9 | **done** — milestone 1 |
| LD1 / LD2 / LD3 | PB0 / PE1 / PB14 | **done** |
| User button B1 | PC13 (EXTI) | partly — BSP init only |
| LSE crystal 32.768 kHz | OSC32_IN/OUT | unused — needed for RTC |

Note on VBUS: the board file *does* list `PA9 = USB_OTG_HS_VBUS`. When we set
up USB I claimed VBUS was not routed; that was inference from ST's MspInit,
not fact. Sensing is disabled in our build and it works, which is a valid
configuration either way — but the justification I gave was wrong.

---

## 3. On the die and reachable via the Zio / morpho headers

These need jumper wires and, in some cases, an external part — but the pins
are brought out.

**Analogue**

| | Notes |
|---|---|
| ADC1, ADC2, ADC3 | 16-bit. ADC3 is in the D3 domain and pairs with BDMA |
| DAC1 | 2 channels, typically PA4 / PA5 |
| COMP1, COMP2 | Analogue comparators |
| OPAMP1, OPAMP2 | On-chip op-amps, can be chained to ADC |
| VREFBUF | Internal reference buffer |
| DTS | Digital temperature sensor — no pins at all, pure register reads |

**Serial / bus**

| | Notes |
|---|---|
| I2C1–I2C5 | I2C4/I2C5 can run in the low-power domain |
| SPI1–SPI6 | SPI6 is D3-domain, works with BDMA |
| USART1/2/3/6/10, UART4/5/7/8/9, LPUART1 | USART3 is taken by the VCP |
| FDCAN1/2/3 | **Needs an external CAN transceiver** — see §5 |
| SDMMC1, SDMMC2 | Needs a card socket |
| SWPMI1, MDIOS, SPDIFRX1, HDMI_CEC | Niche; pins exist, no board support |

**Timing / control**

| | Notes |
|---|---|
| TIM1, TIM8 | Advanced — complementary PWM, dead-time, motor control |
| TIM2, TIM3, TIM4, TIM5 | General purpose, 32-bit (TIM2/TIM5) |
| TIM12–TIM17, TIM23, TIM24 | General purpose / basic |
| TIM6, TIM7 | Basic. **TIM6 is taken** — it is the HAL timebase |
| LPTIM1–LPTIM5 | Low-power timers, run in Stop mode |
| RTC | Needs the LSE crystal, which the board has |
| IWDG1, WWDG1 | Watchdogs |

**Compute / data movement**

| | Notes |
|---|---|
| DMA1, DMA2 | Reach D1/D2 memory |
| BDMA | D3 domain only — **RAM_D3 at `0x38000000`** |
| MDMA | Master DMA, can chain descriptors; reaches everything incl. DTCM |
| DMA2D | 2-D graphics blitter ("Chrom-ART") |
| CORDIC | Hardware trig / vector maths |
| FMAC | Hardware FIR/IIR filter accelerator |
| CRC | Hardware CRC, user-definable polynomial |
| RNG | True random number generator |
| RAMECC | ECC monitoring on internal RAM |

---

## 4. Present on the die, impractical on this board

Not worth planning projects around unless you add hardware:

- **LTDC** — LCD-TFT controller. No display connector.
- **DCMI / PSSI** — camera / parallel interface. No camera FPC on this board.
- **FMC** — external SDRAM/NOR controller. No memory fitted.
- **OCTOSPI1/2 + OCTOSPIM** — external QSPI flash. Not fitted.
- **SAI1, SAI4, I2S1/2/3/6, PDM2PCM, SPDIFRX1** — audio. No codec.
- **DFSDM1** — sigma-delta, for external modulators.

---

## 5. Pin conflicts to plan around

Your current project consumes:

```
PA1 PA2 PA7 PA11 PA12   PB13   PC1 PC4 PC5   PD8 PD9   PG11 PG13
```

Plus LD1/LD2/LD3 (PB0, PE1, PB14) and B1 (PC13).

**FDCAN is the one that needs care** — every instance has an option that
collides with something you are already using:

| | Options | Verdict |
|---|---|---|
| FDCAN1_RX/TX | PA11/PA12 · PB8/PB9 · PD0/PD1 | PA11/PA12 **clash with USB** → use **PB8/PB9** or PD0/PD1 |
| FDCAN2_RX/TX | PB12/PB13 · PB5/PB6 | PB13 **is ETH_TXD1** → use **PB5/PB6** |
| FDCAN3_RX/TX | PD12/PD13 · PF6/PF7 · PG9/PG10 | all free (PG11/PG13 are ETH, PG9/PG10 are not) |

---

## 6. Reference examples that already exist for *this* board

A huge head start — these are written and tested against NUCLEO-H723ZG, so
pin assignments are correct out of the box.

**HAL examples** (`Projects/NUCLEO-H723ZG/Examples/`)

```
COMP  CORDIC  CRC  DAC  DMA  DTS  FLASH  FMAC  GPIO  HAL  I2C  IWDG
LPTIM  MDMA  OPAMP  PSSI  PWR  RCC  RNG  RTC  SPI  TIM  UART  USART  WWDG
```

Notable ones for your plan: `SPI_FullDuplex_ComDMA`, `SPI_FullDuplex_ComIT`,
`I2C_TwoBoards_ComDMA`, `I2C_TwoBoards_ComIT`, `TIM_DMA`, `DMAMUX_RequestGen`,
`MDMA_LinkedList`, `FMAC_FIR_DMAToIT`, `CORDIC_Sin_DMA`, `DAC_SignalsGeneration`.

**LL examples** (`Projects/NUCLEO-H723ZG/Examples_LL/`) — includes the only
ADC reference for this board: `ADC_AnalogWatchdog`. Also `CRS_Synchronization_IT`,
which is the CRS setup still missing from our USB build.

**Gaps for this board** — adapt from elsewhere in the package:

| Want | Nearest reference |
|---|---|
| ADC with HAL + DMA | `NUCLEO-H743ZI/Examples/ADC/ADC_DMA_Transfer` — same Nucleo-144 form factor |
| ADC analog watchdog, oversampling, dual mode | H743ZI / H7A3ZI-Q / H735G-DK variants |
| FDCAN | `STM32H735G-DK/Examples/FDCAN/...` — **no Nucleo example exists** |

---

## 7. An important correction to the plan

**"FDCAN with DMA" is not a thing on STM32H7.** The FDCAN peripheral has its
own dedicated **Message RAM** and hardware FIFOs; messages move between the
CAN core and that RAM internally, with no DMA channel involved. You configure
Rx FIFO 0/1, Tx FIFO/queue, and filters, then work by **interrupt or polling**.

So the CAN project is "FDCAN + interrupts + Message RAM configuration", which
is plenty to learn — the Message RAM layout is fiddly and is its own source of
silent misbehaviour if the element sizes do not match the configuration.

Also: **FDCAN needs an external transceiver** (e.g. a 3.3 V-capable MCP2562FD
or TCAN332 breakout) and, for a real bus, a second node. The gentler start is
**`FDCAN_Loopback`** — internal loopback mode needs no transceiver and no bus
at all, and proves the configuration and the Message RAM layout before any
wiring exists.

---

## 8. Suggested order

Each builds on the previous, and each adds exactly one new idea.

| # | Project | New idea |
|---|---|---|
| 1 | **ADC single channel, polling** | Analogue basics, calibration, Vref |
| 2 | **ADC + DMA circular + timer trigger** | DMA with the D-cache on — the rule in §1, for real. Trigger from TIM, half/full-transfer interrupts, double buffering |
| 3 | **DAC + TIM + DMA** | Waveform generation; feed it back into the ADC and compare |
| 4 | **TIM PWM + input capture** | Measure your own PWM; encoder mode if you have a knob |
| 5 | **SPI + DMA to a sensor or loopback** | Full-duplex DMA, chip select timing |
| 6 | **I2C + DMA** | Addressing, clock stretching, bus recovery |
| 7 | **FDCAN loopback → two nodes** | Message RAM, filters, FIFOs, interrupts (no DMA) |
| 8 | **CORDIC / FMAC with DMA** | Hardware maths accelerators — unusual and genuinely H7-specific |
| 9 | **RTC + LSE + standby wake** | Low power, backup domain, the crystal the board already has |
| 10 | **BDMA + SRAM4 (RAM_D3)** | The D3 domain — the one memory region nothing has touched yet |

Project 2 is the one I would not skip. It is where the cache lesson stops
being an Ethernet story and becomes a general rule, and the failure mode is
identical: plausible-looking numbers that are quietly wrong.

---

## 9. Template notes

`h723zg-blinky` works as a starting template, with caveats:

**Keep:** the CMake/preset layout, `.vscode/` debug config, the `_write`
printf retarget, `rt_printf` + mutex, `MPU_Config_Ethernet()` as the pattern
for adding non-cacheable regions, the cache benchmark as a verification probe,
and `configCHECK_FOR_STACK_OVERFLOW`.

**Strip for a focused peripheral project:** lwIP and ETH (they cost ~19 K of
RAM_D2 and three tasks), and USB unless you want it. A smaller project makes
the peripheral under study easier to reason about.

**Carry over the habits that actually saved time:**

- Diff CubeMX's pin assignment against ST's example for this board *before*
  the first build — that is what caught the Ethernet TX pins.
- Verify placement with `arm-none-eabi-nm`, not by assumption.
- Check `compile_commands.json` when a `#define` does not appear to work.
- Keep everything inside `USER CODE` blocks.
- Delete the `.elf` after editing the linker script; Ninja does not track it.
