/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "FreeRTOS.h"
#include "cmsis_os2.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include "usbd_cdc_if.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"
#include <stdarg.h>
#include <stdio.h>
#include "console.h"
#include "can_bus.h"
#include "can_loopback.h"
#include "can_fd_test.h"
#include "n2k_node.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* What runs on FDCAN1: 1 = the NMEA 2000 node (Phase 4), 0 = the Phase 1
 * loopback frame test. Only one of them: both would read the same RX queue. */
#define APP_RUN_N2K_NODE  1

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */
extern uint32_t g_bench_nocache, g_bench_icache, g_bench_idcache, g_bench_dwt_ok;
extern struct netif gnetif;   /* defined in LWIP/App/lwip.c */
static osMutexId_t printMutex = NULL;
static const osMutexAttr_t printMutex_attr = {
  .name = "printMutex",
  .attr_bits = osMutexPrioInherit,   /* avoid priority inversion on the UART */
};

static osThreadId_t blinkTaskHandle = NULL;
static const osThreadAttr_t blinkTask_attributes = {
  .name = "blinkTask",
  .stack_size = 1024 * 4,
  .priority = (osPriority_t) osPriorityBelowNormal,
};
static uint32_t tick_count = 0;

/* USER CODE END Variables */
/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .stack_size = 1024 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */
/* rt_printf() is declared in console.h so App/ modules can use it. */
void StartBlinkTask(void *argument);

/* USER CODE END FunctionPrototypes */

void StartDefaultTask(void *argument);

extern void MX_LWIP_Init(void);
extern void MX_USB_DEVICE_Init(void);
void MX_FREERTOS_Init(void); /* (MISRA C 2004 rule 8.1) */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
  printMutex = osMutexNew(&printMutex_attr);
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of defaultTask */
  defaultTaskHandle = osThreadNew(StartDefaultTask, NULL, &defaultTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  blinkTaskHandle = osThreadNew(StartBlinkTask, NULL, &blinkTask_attributes);
  /* add threads, ... */
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void *argument)
{
  /* init code for LWIP */
  MX_LWIP_Init();

  /* init code for USB_DEVICE */
  MX_USB_DEVICE_Init();
  /* USER CODE BEGIN StartDefaultTask */
  /* One-shot cache benchmark report. Measured in main() before the scheduler
   * started; the caches are OFF again by the time we get here. */
  if (g_bench_dwt_ok == 0u)
  {
    rt_printf("cache: DWT cycle counter did not start -- no measurement\r\n");
  }
  else
  {
    uint32_t base = g_bench_nocache;
    rt_printf("---- cache benchmark (same workload, 550 MHz) ----\r\n");
    rt_printf("  caches off : %8lu cycles  %6lu us   1.00x\r\n",
              (unsigned long)base, (unsigned long)(base / 550u));
    rt_printf("  I-cache    : %8lu cycles  %6lu us   %lu.%02lux\r\n",
              (unsigned long)g_bench_icache,
              (unsigned long)(g_bench_icache / 550u),
              (unsigned long)(base / g_bench_icache),
              (unsigned long)(((base * 100u) / g_bench_icache) % 100u));
    rt_printf("  I+D cache  : %8lu cycles  %6lu us   %lu.%02lux\r\n",
              (unsigned long)g_bench_idcache,
              (unsigned long)(g_bench_idcache / 550u),
              (unsigned long)(base / g_bench_idcache),
              (unsigned long)(((base * 100u) / g_bench_idcache) % 100u));
    rt_printf("  now running with I-cache %s, D-cache %s\r\n",
              ((SCB->CCR & SCB_CCR_IC_Msk) != 0u) ? "ON " : "OFF",
              ((SCB->CCR & SCB_CCR_DC_Msk) != 0u) ? "ON " : "OFF");
    rt_printf("-------------------------------------------------\r\n");
  }

  (void)argument;

  /* FDCAN1. Started from this task (not from MX_FREERTOS_Init) so the RX
   * interrupt can never fire before the scheduler runs, and so a failure
   * can be printed. */
  if (can_bus_start() == 0)
  {
#if CAN_FD_TEST
    can_fd_test_start();      /* CMake option CAN_FD_TEST: no NMEA 2000 node */
#elif APP_RUN_N2K_NODE
    n2k_node_start();
#else
    can_loopback_start();
#endif
  }
  else
  {
    rt_printf("FDCAN1: can_bus_start() failed -- CAN task not started\r\n");
  }

  /* Infinite loop */
  for(;;)
  {
    BSP_LED_Toggle(LED_GREEN);

    rt_printf("tick %lu | link %s | ip %s | stack %lu B | heap %lu B\r\n",
              (unsigned long)tick_count++,
              netif_is_link_up(&gnetif) ? "up" : "down",
              ip4addr_ntoa(netif_ip4_addr(&gnetif)),
              (unsigned long)osThreadGetStackSpace(osThreadGetId()),
              (unsigned long)xPortGetFreeHeapSize());

    osDelay(500);
  }
  /* USER CODE END StartDefaultTask */
}

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */
/**
  * @brief  Called by FreeRTOS when a task overruns its stack.
  * @note   Deliberately does NOT use rt_printf(): by the time we get here the
  *         scheduler state is already suspect and taking printMutex could
  *         deadlock. Writes straight to USART3 instead.
  */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
  static const char pre[] = "\r\n\r\n*** STACK OVERFLOW in task: ";
  static const char post[] = " ***\r\n";

  (void)xTask;

  HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)pre,  sizeof(pre) - 1u,  HAL_MAX_DELAY);
  HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)pcTaskName,
                    (uint16_t)strlen(pcTaskName), HAL_MAX_DELAY);
  HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)post, sizeof(post) - 1u, HAL_MAX_DELAY);

  BSP_LED_On(LED_RED);          /* LD3 solid = something overflowed */
  taskDISABLE_INTERRUPTS();
  for (;;) { }                  /* halt loudly rather than corrupt quietly */
}
/**
  * @brief  printf() serialised across tasks.
  * @note   stdout is unbuffered, so one printf() reaches _write() many times.
  *         Locking inside _write() would still let two tasks interleave
  *         mid-line, so the mutex has to wrap the whole call.
  */
void rt_printf(const char *fmt, ...)
{
  va_list args;
  int locked = (printMutex != NULL) &&
               (osMutexAcquire(printMutex, osWaitForever) == osOK);

  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);

  if (locked)
  {
    osMutexRelease(printMutex);
  }
}

/**
  * @brief  Second task. 300 ms against the default task's 500 ms -- deliberately
  *         non-harmonic, so the two visibly drift rather than marching in step.
  */
void StartBlinkTask(void *argument)
{
  uint32_t toggles = 0;

  (void)argument;

  for(;;)
  {
    BSP_LED_Toggle(LED_YELLOW);
    toggles++;

    if ((toggles % 10U) == 0U)
    {
      rt_printf("    blink | %lu toggles | stack %lu B\r\n",
                (unsigned long)toggles,
                (unsigned long)osThreadGetStackSpace(osThreadGetId()));

      /* Same line out of the board's OWN USB CDC port. Static because
       * CDC_Transmit_HS() is asynchronous and only stores the pointer. */
      {
        static char usb_line[64];
        int n = snprintf(usb_line, sizeof(usb_line),
                         "blink %lu from the H723 over USB CDC\r\n",
                         (unsigned long)toggles);
        if (n > 0) { (void)CDC_Transmit_HS((uint8_t *)usb_line, (uint16_t)n); }
      }
    }

    osDelay(300);
  }
}

/* USER CODE END Application */

