# NUCLEO-H723ZG bring-up: blinky to Ethernet

Notes from bringing a NUCLEO-H723ZG from nothing to a network-attached
FreeRTOS application, September-October 2026. Written down mainly because
bugs along the way compiled and linked cleanly, and each one surfaced a long
way from where it actually lived.

**Final state:** STM32H723ZG at a hardware-verified 550 MHz, FreeRTOS with
two application tasks, `printf` over the ST-LINK virtual COM port, and lwIP
holding a DHCP lease and answering pings.

---

## 1. Hardware and toolchain

| | |
|---|---|
| Board | NUCLEO-H723ZG (MB1364) |
| MCU | STM32H723ZGT6, Cortex-M7, 1 MB flash, rev Z, device ID `0x483` |
| Debug probe | on-board ST-LINK/V3E, USB PID `0x374E` |
| Toolchain | STM32CubeCLT 1.22.0 — gcc 14.3.1, gdb 15.2.90, CubeProgrammer 2.23.0 |
| Build | CMake 4.3.1 + Ninja 1.13.2, `CMakePresets.json` |
| Config | STM32CubeMX 6.18.1, HAL package STM32Cube_FW_H7 V1.13.0 |
| Editor | VS Code + Cortex-Debug over the ST-LINK GDB server |

### Board signals worth memorising

| Function | Pin |
|---|---|
| LED1 green | `PB0` |
| LED2 yellow | `PE1` |
| LED3 red | `PB14` |
| User button | `PC13` |
| VCP TX / RX | `PD8` / `PD9` (USART3, AF7) |

### Two environment decisions that paid off

**Keep every compiled path free of spaces.** The Windows username here
contains a space. ST-generated makefiles and several embedded tools mishandle
spaces in paths that reach a compiler command line. The CubeMX repository was
moved to `C:\STM32Cube\Repository` and projects live under `C:\STM32\projects`.

**Disable the `STM32Cube Debug Core` VS Code extension.** It activates on
`onDebug` — which fires for *every* debug type — and silently cancels the
launch. No error, no Debug Console output, no adapter process, and nothing in
VS Code's own logs. It breaks Cortex-Debug and ST's own adapter alike. This
cost an hour before the diagnosis: *absence of evidence was the evidence.* No
`startDebugging` entry in `%APPDATA%\Code\logs\<session>\window1\exthost.log`
means the launch never reached the debug service, which points at an
extension, not at the configuration.

---

## 2. Milestone 1 — blinky and UART

Straightforward, with two things that are not obvious.

**HSE is a bypass clock, not a crystal.** There is no HSE crystal on this
board; an 8 MHz square wave arrives from the ST-LINK's MCO output. In CubeMX
select **BYPASS Clock Source**. Choosing "Crystal/Ceramic Resonator" drives
OSC_OUT against that signal and the PLL never locks.

**Two muxes, two jobs.** *PLL Source Mux* selects which oscillator feeds PLL1;
*System Clock Mux* selects what becomes SYSCLK. Leaving the system mux on HSE
gives a read-only 8 MHz SYSCLK and no way to type a target frequency — the
PLL is simply bypassed. Set PLL source to HSE, system mux to PLLCLK, then
SYSCLK becomes editable.

CubeMX solved 550 MHz using the **fractional** PLL:

```
DIVM1 = 1, DIVN1 = 68, FRACN1 = 6144, DIVP1 = 1
multiplier = 68 + 6144/8192 = 68.75
VCO = 8 MHz x 68.75 = 550 MHz  ->  SYSCLK 550 MHz, HCLK 275 MHz, VOS0
```

An integer solution exists too (`DIVM1 = 4, DIVN1 = 275`), but note the VCO
ceiling: the HAL header states the wide range is 192–836 MHz (128–560 MHz on
some parts). A 1100 MHz VCO is illegal on this device.

### printf over the VCP

Two pieces, both required:

```c
/* main.c, USER CODE BEGIN 4 -- overrides the __weak stub in syscalls.c */
int _write(int file, char *ptr, int len)
{
  (void)file;
  if (HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)ptr,
                        (uint16_t)len, HAL_MAX_DELAY) != HAL_OK) return -1;
  return len;
}
```

```c
/* main.c, USER CODE BEGIN 2 -- without this, nothing ever appears */
setvbuf(stdout, NULL, _IONBF, 0);
```

The `setvbuf` matters: newlib buffers stdout, so the retarget works perfectly
and produces no output until the buffer happens to fill.

---

## 3. Milestone 2 — FreeRTOS

**Move the HAL timebase to TIM6 before enabling FreeRTOS.** SysTick becomes
the scheduler's tick; if the HAL still drives it too, they collide. The
failure is delayed and confusing — everything boots, tasks start, then the
first `osDelay()` hangs or the tick rate doubles.

**Stack sizing, measured rather than guessed.** Two tasks, both calling
`printf` through a shared helper:

| Task | Allocated | Peak used |
|---|---|---|
| `defaultTask` (5 varargs) | 4096 B | 576 B |
| `blinkTask` (3 varargs) | 4096 B | 488 B |

CubeMX's default is 128 words = **512 B**. The first task overflows it. This
is worth internalising: `printf` through newlib is a stack hog, and a stack
overflow does not fail cleanly — it corrupts whatever is adjacent.

**Thread-safe printf needs the mutex around the whole call**, not inside
`_write`:

```c
static void rt_printf(const char *fmt, ...)
{
  va_list args;
  int locked = (printMutex != NULL) &&
               (osMutexAcquire(printMutex, osWaitForever) == osOK);
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
  if (locked) osMutexRelease(printMutex);
}
```

Because stdout is unbuffered, one `printf()` reaches `_write()` many times.
Locking inside `_write` would make each fragment atomic while still letting
two tasks interleave *mid-line*, producing shredded output that looks like a
UART fault. The mutex uses `osMutexPrioInherit` to avoid priority inversion.

**API trap:** `osThreadGetStackSpace(NULL)` returns **0**, not the current
thread's headroom — `cmsis_os2.c` rejects a NULL handle and returns zero
rather than erroring, so it reads as "no stack left". Use
`osThreadGetStackSpace(osThreadGetId())`.

**Not a bug:** CubeMX builds FreeRTOS with the `portable/GCC/ARM_CM4F` port on
this Cortex-M7. The separate `ARM_CM7/r0p1` port exists only for an errata on
early r0p1 cores; ARM_CM4F is the documented choice for later revisions.

---

## 4. Milestone 3 — Ethernet and lwIP

This is where the H7 stops behaving like a faster Cortex-M4.

### Memory architecture

The H7 does not have "RAM at different addresses" — it has RAM on
**different buses**, and the distinction is physical.

| Region | Base | Size | Reachable by |
|---|---|---|---|
| ITCMRAM | `0x00000000` | 64 K | CPU only |
| DTCMRAM | `0x20000000` | 128 K | **CPU only** |
| RAM_D1 (AXI) | `0x24000000` | 320 K | CPU + DMA |
| RAM_D2 | `0x30000000` | 32 K | CPU + DMA |
| RAM_D3 | `0x38000000` | 16 K | CPU + DMA |

TCM hangs off dedicated ports on the core itself: fastest memory on the chip,
zero wait states, and **no wire exists** from any DMA engine to it. By default
CubeMX puts `.data`, `.bss`, the heap and all task stacks in DTCM — perfect
for milestones 1 and 2, fatal for milestone 3.

RAM_D2 is preferred for Ethernet (not strictly required — the ETH DMA can
reach RAM_D1 across the domain bridge) because it is the MAC's own power
domain, avoids crossing the bridge, and leaves D1 free of contention.

### Descriptor rings in one paragraph

A descriptor is a small struct the DMA reads to find out where a packet buffer
is. Descriptors form a circular ring, and a single **OWN** bit is the entire
handshake between CPU and DMA: `OWN = 1` means the DMA owns the slot, `OWN = 0`
means the CPU does. Because OWN is *polled*, descriptors must never be
cacheable — a cached copy would show `OWN = 1` forever while packets pile up
in RAM. Note the two-level indirection: the DMA reads the descriptor *and* the
buffer, so both must be DMA-reachable.

Sizing is asymmetric for a reason. RAM_D2 holds only packets in flight at the
hardware boundary — at 100 Mbit/s a maximum-size frame arrives every ~121 µs,
so four buffers give ~485 µs of slack, which at 550 MHz is ~266,000 cycles to
service an interrupt. RAM_D1 holds what the *protocol* must retain:
unacknowledged TCP data, reassembly queues, per-socket windows, scaling with
bandwidth-delay product and connection count. Microseconds versus
milliseconds — hence 32 KB and 320 KB.

### RAM_D2 layout as built

```
0x30000000   96 B     DMARxDscrTab              (.RxDescripSection)
0x30000080   96 B     DMATxDscrTab              (.TxDescripSection)
0x30000100   18819 B  memp_memory_RX_POOL_base  (.Rx_PoolSection)
             -------
             ~19 KB of 32 KB (58%)
```

The pool is large because receive is **zero-copy**: a buffer is handed to lwIP
as a pbuf and is not returned until the application is done with it, so the
pool must be deeper than the ring. `ETH_RX_BUFFER_CNT` is 12 against
`ETH_RX_DESC_CNT` of 4. (ST's own comment in `ethernetif.c` says the count
should be between 1x and 2x the descriptor count; that comment predates the
zero-copy design. Do not "fix" it downward — buffer starvation under load is
a miserable failure.)

---

## 5. The four faults

None of these produced a compiler or linker error.

### Fault 1 — CubeMX assigned the wrong TX pins

CubeMX defaulted `RMII_TX_EN` and `RMII_TXD0` to **PB11/PB12**. Those are
valid ETH alternate functions on the die, so CubeMX sees no conflict — but on
MB1364 they are not routed to the PHY. The correct pins are **PG11/PG13**.

| Signal | Board | CubeMX default | |
|---|---|---|---|
| RMII_REF_CLK | PA1 | PA1 | ok |
| RMII_MDIO | PA2 | PA2 | ok |
| RMII_MDC | PC1 | PC1 | ok |
| RMII_CRS_DV | PA7 | PA7 | ok |
| RMII_RXD0 | PC4 | PC4 | ok |
| RMII_RXD1 | PC5 | PC5 | ok |
| **RMII_TX_EN** | **PG11** | PB11 | **wrong** |
| **RMII_TXD0** | **PG13** | PB12 | **wrong** |
| RMII_TXD1 | PB13 | PB13 | ok |

**Why it would have been nasty:** every receive pin and MDIO/MDC are correct,
so the PHY is readable, auto-negotiation completes, and the link-up callback
fires. Every diagnostic reports a healthy network while nothing can ever
transmit. An asymmetric RX-works/TX-dead failure with a healthy link is one of
the worst shapes a bring-up bug can take.

**Ground truth** is in the firmware package, not the datasheet:
`Projects/NUCLEO-H723ZG/Applications/LwIP/*/Src/ethernetif.c`, in
`HAL_ETH_MspInit()`. Caught before first flash by diffing CubeMX's pinout
against it.

### Fault 2 — descriptors placed in unreachable memory

CubeMX emits section attributes:

```c
ETH_DMADescTypeDef DMARxDscrTab[] __attribute__((section(".RxDescripSection")));
ETH_DMADescTypeDef DMATxDscrTab[] __attribute__((section(".TxDescripSection")));
__attribute__((section(".Rx_PoolSection"))) u8_t memp_memory_RX_POOL_base[];
```

The linker script declared `RAM_D2` as a region but placed nothing in it. The
linker treats unmatched sections as **orphans** and silently appends them to
the nearest reasonable output section — in this case DTCM:

```
0x20004a34  DMARxDscrTab              <- DTCM, DMA cannot reach
0x20004a94  DMATxDscrTab              <- DTCM
0x200000b0  memp_memory_RX_POOL_base  <- DTCM
```

It linked cleanly. The tell was the memory report: `RAM_D2: 0 B (0.00%)`.

**Fix** — in `STM32H723xG_flash.ld`, before the `/DISCARD/` block:

```ld
.lwip_sec (NOLOAD) :
{
  . = ABSOLUTE(0x30000000);
  *(.RxDescripSection)
  . = ABSOLUTE(0x30000080);
  *(.TxDescripSection)
  . = ABSOLUTE(0x30000100);
  *(.Rx_PoolSection)
} >RAM_D2
```

**Trap within the trap:** the linker script is **not in Ninja's dependency
graph**. Editing it produces `ninja: no work to do` and you keep running the
old binary. Delete the `.elf` to force a relink.

Verify with the symbol table, not with hope:

```
arm-none-eabi-nm --defined-only build/Debug/h723zg-blinky.elf | grep DMARxDscrTab
```

### Fault 3 — D2 SRAM was never clocked

**Symptom:** HardFault immediately after the first tick.

```
CFSR = 0x00000400   bit 10 = IMPRECISERR
HFSR = 0x40000000   bit 30 = FORCED
BFAR = 0x00000000   BFARVALID clear -- address not captured
```

An **imprecise** bus fault is itself the clue: the CPU issued a *buffered*
write, moved on, and the bus error returned cycles later. That is why BFAR is
invalid and the PC points nowhere useful. On STM32H7 the classic cause is
writing to memory or a peripheral whose clock is not enabled.

STM32H7 gates each SRAM domain separately. The enable already exists in
`SystemInit()` — behind a guard:

```c
#if defined(DATA_IN_D2_SRAM)
  RCC->AHB2ENR |= (RCC_AHB2ENR_D2SRAM1EN | RCC_AHB2ENR_D2SRAM2EN);
#endif
```

CubeMX never defines `DATA_IN_D2_SRAM` because it has no idea the linker
script was hand-edited. The tool that generated the addresses and the tool
that must clock the memory do not talk to each other.

**Fix, and the scope subtlety that matters:**

```cmake
# MUST be directory scope, ABOVE add_subdirectory(cmake/stm32cubemx)
add_compile_definitions(DATA_IN_D2_SRAM)
```

`target_compile_definitions()` on the executable looks right and does
**nothing** — CubeMX compiles `system_stm32h7xx.c` into the `STM32_Drivers`
OBJECT library, which never sees definitions scoped to the executable target.
Confirm with `compile_commands.json` rather than assuming.

Verify at runtime: `RCC->AHB2ENR` at `0x580244DC` should have bits 29–30 set
(`0x60000000`).

### Fault 4 — interface thread stack 8.8x too small

**Symptom:** `configASSERT(pxQueue->uxItemSize == 0)` failing in
`xQueueGiveFromISR`. The handle passed was `TxPktSemaphore` — correct — but
its control block read:

```
pxQueue    = 0x20003618   (== TxPktSemaphore, so the handle is right)
uxItemSize = 0x20003660   (should be 0; this is a pointer 0x48 bytes later)
```

A valid semaphore whose contents had been overwritten with pointer-shaped
data. FreeRTOS allocates **task stacks out of `ucHeap`** alongside these
control blocks, so an overflowing stack smashing a neighbour is the classic
cause.

**Root cause:** in `ethernetif.c`,

```c
#define INTERFACE_THREAD_STACK_SIZE ( 350 )
attributes.stack_size = INTERFACE_THREAD_STACK_SIZE;
```

CMSIS-RTOS **v2 takes `stack_size` in bytes** — `cmsis_os2.c` divides by
`sizeof(StackType_t)`. The 350 is a leftover from CMSIS-RTOS **v1**, where it
meant *words*. So the thread running the entire receive path into lwIP got
350 bytes = 87 words, **below `configMINIMAL_STACK_SIZE` (128 words)**.

ST's own examples for this board use `6 * 512 = 3072`.

**Fix:** `#define INTERFACE_THREAD_STACK_SIZE ( 6 * 512 )`. Conveniently this
sits inside `USER CODE BEGIN OS_THREAD_STACK_SIZE_WITH_RTOS`, so the edit
survives regeneration.

**Why it hid so well:** `configCHECK_FOR_STACK_OVERFLOW` is **off** by
default. With it enabled FreeRTOS would have trapped in
`vApplicationStackOverflowHook` and named the task. Instead the overflow ran
silently into the heap and surfaced three layers away as an assert about a
semaphore that was perfectly valid until its neighbour scribbled on it.

### Also: cache maintenance against a disabled cache

`ethernetif.c` calls `SCB_InvalidateDCache_by_Addr()` unconditionally in
`HAL_ETH_RxLinkCallback` — ST's glue assumes their `CPU_CACHE_Enable()` ran.
With the D-cache disabled this faults. Guarded so it is correct either way:

```c
if ((SCB->CCR & SCB_CCR_DC_Msk) != 0U)
{
  SCB_InvalidateDCache_by_Addr((uint32_t *)buff, Length);
}
```

---

## 6. Debugging techniques that actually worked

**Read the stacked exception frame.** When a fault is imprecise the
debugger's call stack is useless, but the hardware-stacked frame still holds
the PC:

```
p/x $lr        # EXC_RETURN: bit 2 set -> PSP was in use (a FreeRTOS task)
x/8xw $psp     # R0 R1 R2 R3 R12 LR PC xPSR  -- the 7th word is the PC
```

Then resolve it:

```
arm-none-eabi-addr2line -f -C -e build/Debug/h723zg-blinky.elf 0x0801767a
```

This took us from "it hangs somewhere" to a file and line number in one step,
twice. An imprecise fault lands a few instructions past the culprit, but in
the right function — which is all that is needed.

**Cortex-Debug console specifics.** Type raw GDB commands with **no `-exec`
prefix** (the prefix produces `Undefined MI command: exec`). And **pause
first** — GDB refuses to read memory while the core is running.

**Fault register decode.** `CFSR` at `0xE000ED28` packs three registers:
byte 0 MemManage, byte 1 BusFault, bytes 2–3 UsageFault. Trust `BFAR`
(`0xE000ED38`) only when CFSR bit 15 (BFARVALID) is set.

**Absence of evidence is evidence.** No process, no log file, no adapter —
that pattern says the failure happened *before* the subsystem you are
inspecting, not inside it. It is what identified the VS Code extension
cancelling debug launches.

**Verify placement, do not assume it.** `arm-none-eabi-nm` on the ELF and the
`-D` flags in `compile_commands.json` both told the truth when the build
output and the configuration dialog did not.

---

## 7. Outstanding

| Item | Where | Why |
|---|---|---|
| `configCHECK_FOR_STACK_OVERFLOW = 2` | CubeMX → FreeRTOS → Config parameters | Would have turned fault 4 into one message naming the task |
| `TCPIP_THREAD_STACKSIZE` 1024 → 2048 | CubeMX → LWIP → Key Options | ST's examples use 2048; same under-sizing class as fault 4 |
| ST-LINK firmware update | `STLinkUpgrade.jar` in CubeCLT | Currently V3J6M2; the GDB server reports an update available |

**Done since:** the I-cache, D-cache and the RAM_D2 MPU regions were all
completed as a controlled experiment — see section 9. The MPU regions live
in `MPU_Config_Ethernet()` in `main.c` rather than in CubeMX, so they sit
next to the reasoning and survive regeneration.

---

## 8. Verified result

```
tick 16 | link up | ip 192.168.68.51 | stack 3396 B | heap 18240 B

$ ping 192.168.68.51
Reply from 192.168.68.51: bytes=32 time=5ms TTL=255
Packets: Sent = 4, Received = 4, Lost = 0 (0% loss)

$ arp -a 192.168.68.51
192.168.68.51    00-80-e1-00-00-00    dynamic
```

A completed DHCP lease proves more than the ping does: DISCOVER out, OFFER in,
REQUEST out, ACK in — transmit, receive, ARP, UDP, the descriptor rings and
the interrupt path, all exercised before a single ICMP packet was sent.

---

## 9. Caches and the MPU

Added after milestone 3, as a controlled experiment: the board already had a
working network, which gives an unambiguous pass/fail signal.

### Measuring first

A DWT cycle-counter probe runs in `main()` before the scheduler starts, times
an identical workload three times — caches off, I-cache, I+D cache — and
prints the result once the VCP is up. The workload re-reads an 8 KB window of
flash (`volatile`, so the compiler cannot hoist the loads) with a little
branchy arithmetic. 8 KB fits inside the 16 KB D-cache.

The point of measuring is **not** the speed figure. Enabling a cache produces
no observable change, so without a number you cannot distinguish "it worked"
from "the call did nothing".

| | `-O0` (Debug) | `-Os` (Release) |
|---|---|---|
| caches off | 8,774,993 cy (15954 us) | 1,147,522 cy (2086 us) |
| I-cache | 5,664,377 cy — 1.54x | 1,147,460 cy — **1.00x** |
| I+D cache | 3,731,503 cy — 2.35x | 265,122 cy — **4.32x** |

Three conclusions, one of which overturned a confident explanation:

**The I-cache does nothing here at `-Os`** — 62 cycles out of 1.15 million.
The optimised inner loop is small enough that the H7's flash read buffer
already covers it. The 1.54x seen at `-O0` was not bus contention (my first
explanation); it was simply that unoptimised code is bloated enough to
outgrow that buffer. This is a property of *this microbenchmark*, which is
close to the worst case for showing I-cache value — real firmware with a
large branchy footprint would exercise it far more.

**The D-cache is the whole story for this workload, and the arithmetic
confirms the hardware model:**

```
-Os, caches off:  1,147,522 / 131,072 iterations = 8.75 cycles each
-Os, I+D cache:     265,122 / 131,072 iterations = 2.02 cycles each
```

8.75 cycles is almost exactly one flash access — 4 AXI cycles at 275 MHz is
8 core cycles at 550 MHz. The optimised loop was doing nothing but waiting on
flash.

**Optimisation level dwarfed both.** `-Os` with no caches beats `-O0` with no
caches by 7.6x. End to end, `-O0`+no-cache to `-Os`+both-caches is 33x.

### Enabling the caches without the MPU — what actually happens

Same binary, same board, same cable, only the cache bits changed:

```
caches off:   tick 19 | link up | ip 192.168.68.65    <- lease arrives
caches on:    tick 0..39 | link up | ip 0.0.0.0       <- 20 s, never
```

Note the failure mode. **Nothing crashes.** Tasks keep running, LEDs keep
blinking, the heap stays flat, the link reports up. DHCP simply never
completes. No fault, no error, no clue — which is why a coherency bug sends
people to inspect the PHY and the router.

### The MPU regions that fix it

`MPU_Config_Ethernet()` in `main.c` (`USER CODE BEGIN 4`), called from
`USER CODE BEGIN Init` — after CubeMX's `MPU_Config()` sets region 0, and
before the caches come on.

| Region | Base | Size | Type | Covers |
|---|---|---|---|---|
| 0 | `0x00000000` | 4 GB | no-access, subregions `0x87` | CubeMX's speculative-access guard |
| 1 | `0x30000000` | 32 KB | Normal, **non-cacheable**, shareable | the zero-copy RX pool |
| 2 | `0x30000000` | 256 B | **Device**, non-cacheable, bufferable | the Rx/Tx descriptor rings |

Three things worth knowing:

- **Higher-numbered regions win where they overlap.** That is what lets
  region 2 carve the descriptors out of region 1 with no address arithmetic.
- **Descriptors get Device, not merely non-cacheable.** Device forbids
  reordering and merging, which the polled OWN-bit handshake depends on.
- **The buffer pool gets Normal non-cacheable, not Device.** `memcpy` over
  Device memory is painfully slow, and packet payloads need no ordering
  guarantees — only visibility.

ARMv7-M constraints: region sizes are powers of two, minimum 32 bytes, and
the base must be aligned to the region's own size.

### Result

```
30 pings at 1472 bytes (max without fragmentation): 30/30, 0% loss
```

An early burst showed ~40% loss at 1400 bytes, which did not reproduce on any
later run at any size from 32 to 1472 bytes — almost certainly ARP and the
DHCP exchange still settling when the first burst was fired, though that is
an inference rather than something proven.

### Related

`ethernetif.c` calls `SCB_InvalidateDCache_by_Addr()` in
`HAL_ETH_RxLinkCallback`. It is guarded here on `SCB->CCR & SCB_CCR_DC_Msk`
so it is correct whether or not the cache is on — ST's original assumes their
`CPU_CACHE_Enable()` ran, and faults otherwise.

---

## 10. Milestone 4 — USB device (CDC)

### The peripheral is called OTG_HS, and that is not a mistake

CubeMX's database for STM32H723ZGTx offers `USB_OTG_HS` and `USB_OTG_HS1`.
There is **no `USB_OTG_FS` on this part at all** — full-speed device runs
through the OTG_HS block's internal FS PHY on PA11/PA12. Hence ST's code
pairing `USB1_OTG_HS_CLK_ENABLE` with `AF10_OTG1_FS`. Seeing "HS" while
configuring a full-speed device looks wrong and isn't.

Settings that matter:

| Setting | Value | Why |
|---|---|---|
| Mode | `Device_Only`, Internal FS Phy | Host mode would need the board to supply VBUS |
| Activate VBUS | **Disable** | VBUS is not routed to the sense pin here; enabled, the stack waits forever for a level that never arrives |
| Enable internal IP DMA | **Disabled** | It would make USB a second bus master behind the CPU — the coherency problem of section 9, except these buffers have no MPU region |
| NVIC OTG_HS_IRQn | priority 5 | Same FreeRTOS rule as ETH |
| USB clock | HSI48 | Crystal-less USB |

### Why nothing happened before the firmware existed

Plugging the user USB connector into a PC produced no enumeration and no
error — not even "Unknown USB Device". That is correct. A USB device
announces itself purely electrically, by pulling **D+ high** through a
pull-up that lives *inside* the peripheral and is only switched on when the
device stack initialises. No firmware, no pull-up, and the host cannot
distinguish the board from an empty socket.

### Two deviations from ST's reference, one real

**PA11/PA12 are not configured as GPIO anywhere.** CubeMX's `HAL_PCD_MspInit`
sets the clock source, the voltage detector, the peripheral clock and the
NVIC — but no `HAL_GPIO_Init`. ST's older hand-written example *does*
configure them as `GPIO_AF10_OTG1_FS`.

It enumerated anyway, which settles it: on the internal FS PHY the pads are
driven by the USB block directly, bypassing the alternate-function mux.
CubeMX is right to omit it. Tested rather than "fixed".

**CRS is not generated, and probably should be.** ST's reference configures
the Clock Recovery System (`RCC_CRS_SYNC_SOURCE_USB1`) to trim HSI48 against
USB start-of-frame packets. CubeMX emitted none, so HSI48 runs untrimmed —
roughly 1% where USB wants 0.25%. It enumerates fine at room temperature;
it is out of spec and a candidate for flakiness at temperature extremes.
Still outstanding.

### `HAL_PWREx_EnableUSBVoltageDetector()`

Present, emitted twice (`usb_device.c` and `usbd_conf.c`). On this family the
USB transceiver has its own supply rail that must be explicitly enabled;
omitting it gives silent non-enumeration. Worth checking rather than assuming
after any regeneration.

### The trap in CDC_Transmit_HS

**It does not copy.** It hands the stack a pointer and returns immediately;
the transfer completes later in interrupt context. A buffer on the stack is
freed and overwritten while the endpoint is still reading it. Both buffers
here are `static`, and the echo copies out of the USB receive buffer before
re-arming reception rather than transmitting from it directly.

It also returns `USBD_BUSY` if a previous transfer is still in flight. The
demo ignores the return value, and one line was visibly dropped during
testing. Real code should check it.

### Result

```
COM10  STLink Virtual COM Port    <- the debugger
COM3   USB Serial Device          <- the board itself

device -> host :  blink 10/30/40 from the H723 over USB CDC
host -> device -> host :  sent ROUND-TRIP-TEST-123, got ROUND-TRIP-TEST-123
```

All four milestones complete, with Ethernet and both caches still running
alongside.
