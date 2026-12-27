# h723zg-n2k developer guide

How this firmware is put together, and how to add your own code to it without
breaking what already works.

Status at the time of writing (2026-12-06): Phase 1 is done (FDCAN1 in
internal loopback). The NMEA 2000 library is ported (Phase 4, part 1; see
section 9). The firmware can now be built for a real bus with a CAN FD Click
transceiver (Phase 2, section 8); that build has not run on the bench yet. For measured results see
`n2k-bring-up-notes.md`; for the project goals and phase plan see
`NMEA2000_NODE_KICKOFF.md`.

---

## 1. What runs on the board

STM32H723ZG at 550 MHz on a NUCLEO-H723ZG, running FreeRTOS (through the
CMSIS-RTOS v2 API, `cmsis_os2.h`).

Start-up order, in `Core/Src/main.c`:

1. MPU set-up: CubeMX's region 0, then `MPU_Config_Ethernet()` makes RAM_D2
   non-cacheable for the Ethernet DMA.
2. Clocks: `SystemClock_Config()`.
3. Peripherals: `MX_GPIO_Init()`, `MX_FDCAN1_Init()`, `MX_TIM2_Init()`.
4. `bench_cache()`: times a workload with caches off, I-cache, I+D cache.
   **Both caches are left ON.**
5. `MX_FREERTOS_Init()` creates the tasks (`Core/Src/freertos.c`).
6. LEDs, user button and the console UART (BSP functions).
7. `osKernelStart()`. From here on, only tasks and interrupts run. The
   `while (1)` loop at the end of `main()` never runs.

Then `StartDefaultTask` brings up lwIP (Ethernet, DHCP) and USB CDC, prints
the cache benchmark, starts the CAN driver and the NMEA 2000 node (or the
Phase 1 loopback test, see `APP_RUN_N2K_NODE` in `freertos.c`), and prints a
status line every 500 ms.

### Tasks

| Task | Priority | Stack | Created in | Does |
|---|---|---|---|---|
| `defaultTask` | Normal | 4 KB | `freertos.c` (CubeMX) | Start-up, then `tick ...` line every 500 ms, green LED |
| `blinkTask` | BelowNormal | 4 KB | `freertos.c` | Yellow LED every 300 ms, `blink ...` line on the console and on USB CDC |
| `n2k` | Normal | 6 KB | `App/Src/n2k_node.cpp` | The NMEA 2000 node (section 9). Runs when `APP_RUN_N2K_NODE` is 1 (the default) |
| `canLoopback` | Normal | 4 KB | `App/Src/can_loopback.c` | Phase 1 test: one CAN frame a second. Runs when `APP_RUN_N2K_NODE` is 0 |
| `EthIf` | Realtime | 3 KB | `LWIP/Target/ethernetif.c` | Ethernet receive |
| `EthLink` | BelowNormal | 3 KB | `LWIP/App/lwip.c` | Ethernet cable up/down |
| tcpip | Normal | 1 KB | lwIP | The lwIP stack itself |
| Timer service | FreeRTOS 2 (very low) | 1 KB | FreeRTOS | Software timers |

### Interrupts

The number is the NVIC priority: **lower number = more urgent**.

| Interrupt | Priority | Handler |
|---|---|---|
| FDCAN1 line 0 | 5 | `HAL_FDCAN_RxFifo0Callback`, `HAL_FDCAN_ErrorStatusCallback` in `can_bus.c` |
| ETH | 5 | lwIP Ethernet driver |
| USB OTG_HS | 5 | USB device stack |
| User button (EXTI 13) | 15 | `BSP_PB_Callback` (weak, not overridden yet) |
| TIM6 (HAL tick) | 15 | HAL time base, 1 kHz |
| PendSV / SysTick | 15 | FreeRTOS |

**Rule:** an interrupt that calls any FreeRTOS function (`osMessageQueuePut`,
`osSemaphoreRelease`, `xQueueSendFromISR`, ...) must have priority **5 or
higher in number** (5..15). Priorities 0..4 are never masked by FreeRTOS, so
they must not touch it at all. This limit is
`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY` in `FreeRTOSConfig.h`.

---

## 2. Build, flash, debug

Tools: STM32CubeCLT 1.22.0 (gcc 14.3.1), CMake presets, Ninja. CubeMX 6.18.1
for the `.ioc`. VS Code with Cortex-Debug.

The NMEA 2000 library is a git submodule (`lib/NMEA2000`). Clone with
`git clone --recursive`, or after a plain clone run
`git submodule update --init`. Without it the configure step stops with a
message saying so.

| Do | How |
|---|---|
| Configure | `cmake --preset Debug` (task "Configure Debug") |
| Build | `cmake --build --preset Debug` (task "Build Debug", Ctrl+Shift+B) |
| Release build | `cmake --preset Release` then `cmake --build --preset Release` |
| Build for the real bus | `cmake --preset Debug -DCAN_TRANSCEIVER=ON`, then build as usual (section 8) |
| Back to loopback | `cmake --preset Debug -DCAN_TRANSCEIVER=OFF`, then build |
| CAN FD test build | `cmake --preset Debug -DCAN_FD_TEST=ON` (back: `=OFF`), then build (section 8) |
| Flash without debugging | task "Flash" (STM32_Programmer_CLI) |
| Debug | F5, "Debug (ST-LINK)". Builds first, stops at `main` |
| Attach to a running board | "Attach (ST-LINK)" |

Output: `build/Debug/h723zg-n2k.elf`. The link step prints the memory use per
region; check it after every change that adds buffers.

Consoles:

| Port | What | Settings |
|---|---|---|
| COM10 | ST-LINK virtual COM port (USART3, PD8/PD9). All `rt_printf` output | 115200 8-N-1 |
| COM3 | The board's own USB port (USB CDC). `blink ...` lines; echoes what you send | any baud rate |

Open COM10 **before** resetting the board if you want the start-up lines.
COM3 only exists a few seconds after the board starts (USB enumeration).

Environment traps, all learned the hard way:

- Keep every path free of spaces. The project lives in `C:\STM32\projects`.
- Keep the VS Code extension "STM32Cube Debug Core" disabled: it silently
  cancels debug launches.
- Ninja does not notice changes to the linker script
  (`STM32H723xG_flash.ld`). Delete the `.elf` after editing it.

### Other tool versions or locations

The command-line build doesn't depend on where the tools are installed: CMake
finds `arm-none-eabi-gcc`, `cmake` and `ninja` on the PATH, which the
STM32CubeCLT installer sets up. The VS Code debug files, though, name the
CubeCLT folder directly, as `C:/ST/STM32CubeCLT_1.22.0/...`:

| File | Settings |
|---|---|
| `.vscode/launch.json` | `serverpath`, `stm32cubeprogrammer`, `gdbPath`, `svdFile`, in both configurations ("Debug (ST-LINK)" and "Attach (ST-LINK)") |
| `.vscode/settings.json` | `cortex-debug.armToolchainPath`, `cortex-debug.gdbPath` |

If CubeCLT is somewhere else, or is another version, replace
`C:/ST/STM32CubeCLT_1.22.0` in those two files with your own folder. Use
forward slashes, even on Windows. Then F5 works again. Until then, the
command-line build and the "Flash" task still work, as long as
`STM32_Programmer_CLI` is on the PATH.

On Linux or macOS:
- CubeCLT installs under `/opt/st/` on Linux and `/opt/ST/` on macOS. The
  `.exe` endings go.
- The ST-LINK console shows up as `/dev/ttyACM0` (Linux) or
  `/dev/tty.usbmodem...` (macOS), not COM10.
- Neither has been tried with this project.

A different CubeCLT version may bring a different gcc. The code was built
with gcc 14.3.1 (CubeCLT 1.22.0). Check the link step's memory report after
switching.

---

## 3. Where your code goes

```
App/                    <-- YOUR code. CubeMX never touches it.
  Inc/                      headers (*.h)
  Src/                      sources (*.c, *.cpp)
lib/NMEA2000/           ttlappalainen/NMEA2000 (git submodule). Do not edit
Core/                   CubeMX-generated: main.c, freertos.c, fdcan.c, tim.c, ...
Drivers/                ST HAL and BSP. Do not edit.
Middlewares/            FreeRTOS, USB device library. Do not edit.
LWIP/                   lwIP, CubeMX-generated
USB_DEVICE/             USB CDC, CubeMX-generated
cmake/stm32cubemx/      CubeMX-generated build file. Do not edit: overwritten
CMakeLists.txt          Top-level build file. YOURS: add your files here
docs/                   Notes and this guide
```

### Adding a source file

1. Put the `.h` in `App/Inc/` and the `.c` (or `.cpp`) in `App/Src/`.
2. Add it to the top-level `CMakeLists.txt`:

   ```cmake
   target_sources(${CMAKE_PROJECT_NAME} PRIVATE
       # Add user sources here
       ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/can_bus.c
       ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/can_loopback.c
       ${CMAKE_CURRENT_SOURCE_DIR}/App/Src/my_module.c      # <-- new
   )
   ```

   `App/Inc` is already on the include path for files in `App/` and `Core/`
   (not for files under `LWIP/` or `USB_DEVICE/`, which are built
   separately).
3. Build. CMake re-configures by itself when `CMakeLists.txt` changes.

C and C++ can be mixed. C++ is built without exceptions and RTTI
(`-fno-exceptions -fno-rtti`). A C++ function called from C needs
`extern "C"`; a C header used from C++ needs the `#ifdef __cplusplus`
wrapper shown in section 4 (all headers in `App/Inc` have it).

### Editing CubeMX-generated files

Files under `Core/`, `LWIP/` and `USB_DEVICE/` are rewritten every time
CubeMX generates code. **Only text between a matching pair of markers
survives:**

```c
/* USER CODE BEGIN 2 */
  ... your code here is kept ...
/* USER CODE END 2 */
```

Anything outside these markers is lost on the next generation, without
warning. Keep such edits small: a call into your `App/` code, an `#include`.
Put the real logic in `App/`.

### Changing the hardware set-up (pins, peripherals, clocks)

Do it in CubeMX, in `h723zg-n2k.ioc`, not by hand in `Core/`. Then:

1. Generate code.
2. Look at `git diff`. Check that your `USER CODE` sections are still there
   and that nothing unexpected changed (CubeMX sometimes also updates
   templates, as it did with `stm32h7xx_hal_timebase_tim.c` in Phase 1).
   CubeMX also rewrites some untouched files with other line endings.
   `git diff --ignore-cr-at-eol --stat` shows only the real changes;
   restore the others with `git checkout -- <file>`.
3. If a new peripheral was added, check that its `MX_..._Init()` call
   appeared in `main()` and its HAL driver file in
   `cmake/stm32cubemx/CMakeLists.txt`.
4. Build, and compare the memory use with the last good build.

---

## 4. Adding a task

A task is a function that never returns. Put it in its own module, with a
`..._start()` function that creates it, as `can_loopback.c` does.

`App/Inc/my_module.h`:

```c
#ifndef MY_MODULE_H
#define MY_MODULE_H

#ifdef __cplusplus
extern "C" {
#endif

void my_module_start(void);

#ifdef __cplusplus
}
#endif

#endif /* MY_MODULE_H */
```

`App/Src/my_module.c`:

```c
#include "my_module.h"
#include "cmsis_os2.h"
#include "console.h"

static const osThreadAttr_t my_task_attr = {
  .name       = "myTask",
  .stack_size = 1024 * 2,                 /* bytes, not words */
  .priority   = (osPriority_t)osPriorityBelowNormal,
};

static void my_task(void *argument)
{
  uint32_t n = 0;

  (void)argument;
  for (;;)
  {
    rt_printf("myTask %lu | stack free %lu B\r\n",
              (unsigned long)n++,
              (unsigned long)osThreadGetStackSpace(osThreadGetId()));
    osDelay(1000);                         /* milliseconds */
  }
}

void my_module_start(void)
{
  if (osThreadNew(my_task, NULL, &my_task_attr) == NULL)
  {
    rt_printf("myTask: not created (out of heap?)\r\n");
  }
}
```

Start it from `StartDefaultTask` in `Core/Src/freertos.c`, inside the
`USER CODE BEGIN StartDefaultTask` section, next to `can_bus_start()`; and add
`#include "my_module.h"` in the `USER CODE BEGIN Includes` section.

Guidelines:

- **Never busy-wait.** Every loop must block somewhere (`osDelay`, waiting on
  a queue, a semaphore, `can_bus_receive`). A task at Normal priority that
  never blocks starves everything below it, including the console.
- **Priority:** BelowNormal for background work, Normal for most things.
  Above Normal only for short, time-critical work. Do not use Realtime
  (Ethernet uses it).
- **Stack size:** start at 2–4 KB, then measure. Print
  `osThreadGetStackSpace()` (free bytes left, lowest ever seen) and keep at
  least a few hundred bytes free. `printf`-style formatting is the usual big
  user: the CAN loopback task, which mostly prints, uses about 900 B. Stack overflows are caught (see section 7).
- **Sharing data between tasks:** use a queue (`osMessageQueueNew`) to pass
  data, or a mutex (`osMutexNew`) around shared variables. A plain global
  written by one task and read by another is only safe for a single aligned
  32-bit value.

---

## 5. Memory

### RAM regions

| Region | Address | Size | Used for | DMA can reach it? |
|---|---|---|---|---|
| DTCM | `0x20000000` | 128 KB | Global variables, the FreeRTOS heap, the start-up stack. About 45 % used | No |
| RAM_D1 (AXI) | `0x24000000` | 320 KB | Nothing yet | Yes (DMA1/2, MDMA) |
| RAM_D2 | `0x30000000` | 32 KB | Ethernet DMA descriptors and buffers (`.lwip_sec`). About 58 % used. Non-cacheable | Yes |
| RAM_D3 | `0x38000000` | 16 KB | Nothing yet | BDMA only |
| Flash | `0x08000000` | 1 MB | Code and constants. About 20 % used | |

All ordinary variables go to DTCM, which is the fastest memory. The linker
script has no output section for RAM_D1 or RAM_D3 yet. To put a large buffer
there, a section has to be added to `STM32H723xG_flash.ld` first.

### The FreeRTOS heap

Every task stack, queue, mutex and semaphore comes out of one 32 KB heap
(`configTOTAL_HEAP_SIZE`, `heap_4`). The `tick ...` line shows what is left:
**12,584 B free** with everything in Phase 1 running.

Rough costs: a task = its stack size + about 100 B; a queue = items x item
size + about 80 B. If `osThreadNew` or `osMessageQueueNew` returns `NULL`, the
heap is full: make stacks smaller, or raise `configTOTAL_HEAP_SIZE` in
`FreeRTOSConfig.h` (through CubeMX, FREERTOS > Config parameters). DTCM has
room for it.

C++ `new` and `delete` also use the FreeRTOS heap (`App/Src/cpp_runtime.cpp`),
so objects show up in the `tick` line's figure. The NMEA 2000 library
allocates only while it starts, never later.

`malloc` (newlib) is a separate, small heap. `cpp_runtime.cpp` makes it
thread-safe (it suspends the scheduler during each `malloc`/`free`), but it is
still small and can fragment. In your own code, allocate statically, or with
`pvPortMalloc` from the FreeRTOS heap.

### Caches and DMA

The instruction and data caches are **on**. This matters only for DMA:

> A buffer that a DMA engine reads or writes must be in a non-cacheable
> memory region, or the CPU and the DMA see different data. There is no crash
> and no error, just wrong data, sometimes.

RAM_D2 is already non-cacheable (`MPU_Config_Ethernet()` in `main.c`). To
add a DMA buffer, put it in RAM_D2's free part or add an MPU region over the
part of RAM_D1 you use. FDCAN does not use DMA, so the CAN code is not
affected. See `peripheral-roadmap.md` section 1 for more.

---

## 6. Interrupt handlers (callbacks)

HAL callbacks such as `HAL_FDCAN_RxFifo0Callback` or `BSP_PB_Callback` run
inside the interrupt. In them:

- Do the minimum: read the hardware, copy the data, hand it to a task with
  `osMessageQueuePut(q, &item, 0, 0)` (timeout **0**) or
  `osSemaphoreRelease()`.
- **Never** call `rt_printf`, `printf`, `osDelay`, or anything that waits.
- Variables shared with a task should be `volatile`.

Example: the user button (the blue one, B1). The BSP already sets up its
interrupt; define the callback in one of your files to replace the empty
default:

```c
#include "stm32h7xx_nucleo.h"
#include "cmsis_os2.h"

static osSemaphoreId_t button_sem;   /* create with osSemaphoreNew(1, 0, NULL) */

void BSP_PB_Callback(Button_TypeDef Button)
{
  if (Button == BUTTON_USER)
  {
    (void)osSemaphoreRelease(button_sem);
  }
}

/* In a task: */
/*   if (osSemaphoreAcquire(button_sem, osWaitForever) == osOK) { ... } */
```

---

## 7. Console output and error signs

### `rt_printf` (`App/Inc/console.h`)

```c
#include "console.h"
rt_printf("value %lu\r\n", (unsigned long)x);
```

- Goes to COM10. Works like `printf`; end lines with `\r\n`.
- Holds a mutex for the whole call, so lines from different tasks do not
  mix. **Task context only.**
- Blocking: it returns when the text has been sent at 115200 baud (about
  87 µs per character). A long line costs several milliseconds of the
  calling task's time.
- Use `%lu` with a `(unsigned long)` cast for `uint32_t` values.

### USB CDC (COM3)

`CDC_Transmit_HS(buf, len)` from `usbd_cdc_if.h` sends bytes on COM3. It does
not wait: it keeps the pointer, so **the buffer must stay valid** after the
call (a `static` buffer, as in `StartBlinkTask`). It returns `USBD_BUSY` if
the previous transfer has not finished. Incoming bytes arrive in
`CDC_Receive_HS()` in `USB_DEVICE/App/usbd_cdc_if.c`, which at the moment
echoes them back.

### LEDs

| LED | Meaning |
|---|---|
| Green (LD1) | Toggled by `defaultTask` every 500 ms |
| Yellow (LD2) | Toggled by `blinkTask` every 300 ms |
| Red (LD3) | **On steady: a task overflowed its stack.** The console shows `*** STACK OVERFLOW in task: <name> ***` and the board stops |

If both green and yellow stop blinking, the scheduler is stuck: a task that
never blocks, an interrupt that never returns, or a fault. Attach the
debugger ("Attach (ST-LINK)") and look at where it is.

---

## 8. The CAN driver (`App/Inc/can_bus.h`)

Classic CAN, 29-bit IDs, 250 kbit/s, on FDCAN1 (PD0 = RX, PD1 = TX). The
peripheral set-up (pins, bit timing, Message RAM) is in CubeMX and
`Core/Src/fdcan.c`. `can_bus.c` starts and uses it, and sets the mode from
the build option below.

**Clock and bit timing.** FDCAN1 runs from PLL2Q at 80 MHz. PLL2 is used for
nothing else, so the CPU (550 MHz), the buses and the other peripherals do
not depend on it. 80 MHz divides exactly into the usual CAN rates (250 k,
500 k, 1 M, 2 M, 4 M, 5 Mbit/s), which a later CAN FD test needs.

| Setting | Value |
|---|---|
| PLL2 | HSE 8 MHz / M 1 x N 40 = 320 MHz, / Q 4 = 80 MHz (P and R outputs not enabled) |
| Nominal prescaler | 8 (10 MHz time-quantum clock) |
| Bit | 1 sync + 34 seg1 + 5 seg2 = 40 tq, 250 000 bit/s |
| Sample point | 87.5 % (the J1939 / NMEA 2000 value) |
| SJW | 4 |

The node prints these values at start-up, read back from the hardware
(`n2k | FDCAN1 ... | 1 + 34 + 5 = 40 tq | 250000 bit/s | sample point 87.5 %`).
The WeAct candleLight adapter uses the same bit shape (10 MHz, 40 tq,
87.5 %). Until 2026-12-26 FDCAN1 ran from PLL1Q at 137.5 MHz with
prescaler 11 and 50 tq per bit (88 %). That clock cannot give 2 Mbit/s
exactly, which is why it was changed.

| Function | Does |
|---|---|
| `int can_bus_start(void)` | Starts TIM2 and FDCAN1, sets the filter (accept all 29-bit IDs, reject 11-bit and remote frames) and the transceiver's EN/NSTB pins. Called once, from `StartDefaultTask`. 0 = ok |
| `int can_bus_transceiver_on(void)` | 1 when EN and NSTB are both high (transceiver in Normal mode) |
| `int can_bus_send(uint32_t id, const uint8_t *data, uint8_t len)` | Puts one frame in the Tx FIFO (16 deep). Does not wait. 0 = ok, -1 = FIFO full. Safe from several tasks |
| `int can_bus_receive(can_frame_t *frame, uint32_t timeout_ms)` | Takes the next received frame, waiting up to `timeout_ms` (`0` = do not wait, `osWaitForever` = wait forever). 0 = got one |
| `void can_bus_get_stats(can_stats_t *s)` | Counters: frames, drops, errors, TEC/REC |
| `int can_bus_send_fd(uint32_t id, const uint8_t *data, uint8_t len, uint8_t flags)` | Like `can_bus_send()`, with `CAN_FLAG_FD` / `CAN_FLAG_BRS` and FD lengths (12 ... 64). FD frames only in the `CAN_FD_TEST` build |
| `void can_bus_get_timing(can_timing_t *t)` | Bit timing (both phases when FD is on) and mode as read back from the hardware |
| `void can_bus_get_protocol(can_protocol_t *p)` | Last error codes (arbitration and data phase), TDCV and the measured TX-to-RX delay (TDCV - offset). Reading resets the error codes |
| `uint32_t can_bus_time_us(void)` | Current timestamp counter, 1 µs per count, wraps after about 71.6 minutes |

A received frame:

```c
typedef struct {
  uint32_t t_us;     /* timestamp, TIM2 microseconds */
  uint32_t id;       /* 29-bit ID */
  uint8_t  len;      /* 0..8, or 12/16/20/24/32/48/64 for CAN FD */
  uint8_t  flags;    /* CAN_FLAG_FD, CAN_FLAG_BRS, CAN_FLAG_ESI; 0 = classic */
  uint8_t  data[CAN_MAX_DATA];   /* 8, or 64 in the CAN_FD_TEST build */
} can_frame_t;
```

How a frame travels: FDCAN Rx FIFO 0 (32 frames, in hardware) -> RX interrupt
timestamps it and copies it into a FreeRTOS queue (64 frames; 16 in the
`CAN_FD_TEST` build) ->
`can_bus_receive()` in your task.

Things to know:

- **Only one task should call `can_bus_receive()`.** With two readers, each
  frame goes to only one of them, whichever asks first. If several parts of
  the code need frames, have one task receive and pass them on.
- **The NMEA 2000 node (`n2k` task) is that reader right now** (the loopback
  test when `APP_RUN_N2K_NODE` is 0). To see NMEA 2000 messages in your own
  code, use the library's message handler (section 9) rather than a second
  reader.
- If your task falls behind, frames are dropped and counted: `rx_queue_full`
  (software queue full) or `rx_fifo_lost` (hardware FIFO full). Check them
  with `can_bus_get_stats()`.
- **Bus-off** (too many transmit errors) is recovered from automatically;
  each one is counted in `bus_off`.
- On a real bus, sending only succeeds if another node is there to
  acknowledge the frame.

**Loopback or real bus: the `CAN_TRANSCEIVER` build option** (CMake, in
`CMakeLists.txt`). The value stays in `build/Debug` until you change it; the
configure step prints which one is set.

| `CAN_TRANSCEIVER` | FDCAN1 | Transceiver EN, NSTB | Self-test |
|---|---|---|---|
| `OFF` (default) | internal loopback, as `fdcan.c` sets it. Nothing leaves the chip | low: Stand-by, off the bus | runs |
| `ON` | normal mode (`can_bus_start()` runs `HAL_FDCAN_Init()` again with `FDCAN_MODE_NORMAL`) | high: Normal mode | does not run |

The `.ioc` still says internal loopback on purpose: CubeMX regeneration does
not change the mode, and the default build never sends on a bus. The `n2k |
library open, ... mode` line on COM10 says which build is running.

**CAN FD test: the `CAN_FD_TEST` build option.** NMEA 2000 is classic CAN
only, so this is a separate test of the hardware (controller, Click, cable,
PC adapter) at CAN FD rates. It works with either `CAN_TRANSCEIVER` setting.

| `CAN_FD_TEST` | What runs | FDCAN1 |
|---|---|---|
| `OFF` (default) | the NMEA 2000 node | classic CAN, 250 kbit/s (`fdcan.c`) |
| `ON` | `App/Src/can_fd_test.c` instead of the node | CAN FD with bit rate switching, set in `can_bus_start()` |

FD settings (80 MHz kernel clock, prescaler 2 in both phases, 25 ns per tq):

| Phase | Bit | Rate | Sample point | SJW |
|---|---|---|---|---|
| Arbitration | 1 + 69 + 10 = 80 tq | 500 kbit/s | 87.5 % | 10 |
| Data | 1 + 14 + 5 = 20 tq | 2 Mbit/s | 75 % | 5 |

- Message RAM: 64-byte elements (32 Rx, 16 Tx).
- Transmitter delay compensation: on, offset 28 kernel clock periods
  (DataPrescaler x DataTimeSeg1), filter 0.

The test task:

- sends a 64-byte FD frame with bit rate switching, ID `0x00FD0016`, once a
  second. Bytes 0..3 are a counter, and byte i is counter + i;
- prints every frame it receives and checks its data;
- sends every FD frame with ID `0x00FD0032` (the PC) back unchanged as
  `0x00FD0116`;
- every 10 s prints counters, TEC/REC, the last error codes of both phases
  and the measured TX-to-RX delay. The hardware reports TDCV = delay +
  offset (RM0468); the line shows both;
- in internal loopback, prints a PASS/FAIL line after 10 s: every frame sent
  must have come back intact, as FD with bit rate switching.

Only on the bench: never on a bus with real equipment.

**Transceiver wiring.** [MikroE CAN FD Click](https://www.mikroe.com/can-fd-click)
v1.00 (MIKROE-3933, TLE9252V), with Dupont wires to the Nucleo. From the
schematic and parts list on MikroE's product page:

| Click pin (mikroBUS label) | TLE9252V | Nucleo |
|---|---|---|
| RX | TxD (input) | CN9 pin 27, PD1 (FDCAN1_TX) |
| TX | RxD (output) | CN9 pin 25, PD0 (FDCAN1_RX) |
| CS | EN | CN9 pin 29, PG0 |
| RST | NSTB | CN9 pin 30, PG1 |
| +5V | VCC | CN8 pin 9, 5V |
| +3.3V | VIO (with the VIO SEL jumper on 3V3) | CN8 pin 7, 3V3 |
| GND | GND | CN8 pin 11, GND |

On the Click:

- EN and NSTB have pull-downs inside the TLE9252V. With them low, or not
  wired, the transceiver stays in Stand-by and does not drive the bus.
- The Click has a 120 Ω split terminator (2 × 60.4 Ω and 4700 pF to GND),
  always fitted. On the bench it is the second terminator.
- The DE-9 (CN1): CANH on pin 7, CANL on pin 2, GND on pin 3, read from the
  schematic.
- J1 (VBAT), J2 (TxD/RxD test pins) and the WAKE switch are not used.

Example: print every received frame.

```c
can_frame_t f;
for (;;)
{
  if (can_bus_receive(&f, osWaitForever) == 0)
  {
    rt_printf("%lu R %08lX [%u]\r\n",
              (unsigned long)f.t_us, (unsigned long)f.id, (unsigned)f.len);
  }
}
```

---

## 9. The NMEA 2000 node (`App/Src/n2k_node.cpp`)

The board runs ttlappalainen/NMEA2000 (MIT), the library most open-source
N2K devices use. The library does everything above the CAN frame: address
claim, Fast Packet, ISO requests, product information, heartbeat.

| File | Does |
|---|---|
| `lib/NMEA2000/` | The library, a git submodule pinned to one commit. Do not edit |
| `App/Src/NMEA2000_stm32h7.cpp` | Driver class: the library's three hooks (`CANOpen`, `CANSendFrame`, `CANGetFrame`) on top of `can_bus`, plus `millis()` from `HAL_GetTick()` |
| `App/Src/cpp_runtime.cpp` | `new`/`delete` on the FreeRTOS heap; thread-safe `malloc` |
| `App/Src/n2k_node.cpp` | The `n2k` task: sets up the node, runs the library, sends a test PGN, prints a status line |

The node's identity (in `n2k_node.cpp`):

| Setting | Value | Why |
|---|---|---|
| Manufacturer code | 2046 | Not assigned to anyone (see `n2k-ecosystem.md`). Never use a real manufacturer's code |
| Unique number | 2 | Must differ from every other node on the bench: the PC node in n2k-pc-tools uses 1 |
| Device class / function | 25 / 130 | "Inter/Intranetwork Device / PC Gateway", as in the library's examples |
| Preferred address | 22 | The PC node uses 100 |
| Test PGN | 127250 Vessel Heading, once a second | Turns 1 degree a second, so it is easy to follow in a capture |

**Using the library.** Everything happens in the `n2k` task, because the
library is not thread-safe. The loop calls `NMEA2000.ParseMessages()` every
millisecond; that is where frames are read, messages reassembled and requests
answered. To send, build a message with a `SetN2k...()` function from
`N2kMessages.h` and call `NMEA2000.SendMsg(msg)`. Received messages arrive in
`msg_handler()`; decode them with the matching `ParseN2k...()` function. Add
each PGN you send to `TransmitMessages[]` and each one you read to
`ReceiveMessages[]`: other devices ask for these lists.

**Loopback.** In FDCAN loopback the controller receives every frame it
sends. The driver class drops these echoes (frames from our own address), or
the library would take its own address claim for a conflict. In loopback the
task also runs a **self-test**: it plays a second node at address 50, sends
requests and an address conflict, and prints `n2k test | ... PASS/FAIL` lines
and a `RESULT` line. The self-test runs only in loopback, never on a real
bus.

**Console.** `N2K_TRACE_FRAMES` (1 by default) prints every frame sent (`T`)
and received (`R`) in Yacht Devices RAW style, with the time since start-up.
Set it to 0 when the output gets too busy.

**Tx FIFO refusals are normal.** The product information is 20 frames and
the hardware Tx FIFO holds 16. If the library sends them faster than the bus
takes them, the extra ones are refused, kept in the library's send buffer and
sent a millisecond later, and `tx full` in the status line goes up. With
`N2K_TRACE_FRAMES` on this does not happen: printing each frame takes about
4.6 ms, which spaces the frames out (measured: `tx full 0`). With tracing
off, expect it.

---

## 10. Known oddities in the code

- In `main.c`, the comment above `bench_cache()` says it "leaves BOTH CACHES
  OFF". It does not: both caches stay on (the console confirms it), and that
  is the intended state. The comment in `StartDefaultTask` that says "the
  caches are OFF again" is out of date in the same way.
- The "EXPERIMENT" comment at the end of `bench_cache()` says RAM_D2 is
  cacheable. It is not: `MPU_Config_Ethernet()` makes it non-cacheable, and
  it runs before the caches are switched on.
- The `printf` loop at the end of `main()` never runs (the scheduler never
  returns). It is left over from the template.

---

## 11. Checklist for a change

1. Code in `App/`, files listed in the top-level `CMakeLists.txt`.
2. Edits to `Core/` files only inside `USER CODE` sections.
3. Build: 0 errors, 0 warnings. Note the memory use.
4. Flash and run with COM10 open from reset. Check:
   - the `tick` line: free heap still a few KB or more;
   - your task's free stack (`osThreadGetStackSpace`);
   - green and yellow LEDs still blinking, red off.
5. Record real bench output in `n2k-bring-up-notes.md`.
6. Commit on a branch, one piece of work per branch.
