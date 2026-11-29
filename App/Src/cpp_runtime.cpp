/**
 * @file    cpp_runtime.cpp
 * @brief   C++ and newlib heap glue for a FreeRTOS firmware.
 *
 * 1. new / delete use the FreeRTOS heap (pvPortMalloc / vPortFree). It is
 *    thread-safe, and what C++ objects take shows up in the "heap" figure of
 *    the console's tick line (xPortGetFreeHeapSize()). Out of memory halts in
 *    configASSERT, like any other FreeRTOS allocation failure here: the code is
 *    built with -fno-exceptions, so there is no std::bad_alloc.
 *
 * 2. malloc (newlib) stays on its own small heap, but is made thread-safe:
 *    newlib calls __malloc_lock / __malloc_unlock around every malloc and
 *    free, and does nothing in them by default. Here they suspend the
 *    scheduler, so two tasks can no longer corrupt the heap. The NMEA 2000
 *    library calls malloc once, at start-up (configuration information
 *    strings); printf may call it too.
 *
 * The NMEA 2000 library allocates only while it starts (devices, buffers,
 * group function handlers), never later, so the heaps do not fragment.
 */
#include <stddef.h>
#include <reent.h>

#include "FreeRTOS.h"
#include "task.h"

static void *rtos_alloc(size_t size)
{
  void *p = pvPortMalloc((size == 0u) ? 1u : size);

  configASSERT(p != nullptr);
  return p;
}

void *operator new(size_t size)   { return rtos_alloc(size); }
void *operator new[](size_t size) { return rtos_alloc(size); }

void operator delete(void *p) noexcept                { vPortFree(p); }
void operator delete[](void *p) noexcept              { vPortFree(p); }
void operator delete(void *p, size_t) noexcept        { vPortFree(p); }
void operator delete[](void *p, size_t) noexcept      { vPortFree(p); }

extern "C" void __malloc_lock(struct _reent *r)
{
  (void)r;
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
  {
    vTaskSuspendAll();
  }
}

extern "C" void __malloc_unlock(struct _reent *r)
{
  (void)r;
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
  {
    (void)xTaskResumeAll();
  }
}
