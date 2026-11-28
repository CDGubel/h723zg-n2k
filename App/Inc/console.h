/**
 * @file    console.h
 * @brief   Thread-safe printf to the ST-LINK virtual COM port (USART3).
 *
 * rt_printf() is defined in Core/Src/freertos.c. It holds a mutex for the
 * whole call, so lines from different tasks never interleave. Task context
 * only: never call it from an interrupt.
 */
#ifndef CONSOLE_H
#define CONSOLE_H

#ifdef __cplusplus
extern "C" {
#endif

void rt_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif

#endif /* CONSOLE_H */
