/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"
#include "FreeRTOS.h"
#include "cmsis_os2.h"
#include "fdcan.h"
#include "lwip.h"
#include "tim.h"
#include "usb_device.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>


/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

COM_InitTypeDef BspCOMInit;

/* USER CODE BEGIN PV */
/* Cache benchmark results, filled before the scheduler starts and printed
 * from the default task once the VCP is up. Cycles at 550 MHz. */
uint32_t g_bench_nocache = 0u;
uint32_t g_bench_icache  = 0u;
uint32_t g_bench_idcache = 0u;
uint32_t g_bench_dwt_ok  = 0u;
static uint32_t tick_count = 0;


/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MPU_Config(void);
void MX_FREERTOS_Init(void);
/* USER CODE BEGIN PFP */
static void MPU_Config_Ethernet(void);
static void bench_cache(void);

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MPU Configuration--------------------------------------------------------*/
  MPU_Config();

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
  MPU_Config_Ethernet();

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_FDCAN1_Init();
  MX_TIM2_Init();
  /* USER CODE BEGIN 2 */
  bench_cache();
  setvbuf(stdout, NULL, _IONBF, 0);


  /* USER CODE END 2 */

  /* Init scheduler */
  osKernelInitialize();  /* Call init function for freertos objects (in cmsis_os2.c) */
  MX_FREERTOS_Init();

  /* Initialize leds */
  BSP_LED_Init(LED_GREEN);
  BSP_LED_Init(LED_YELLOW);
  BSP_LED_Init(LED_RED);

  /* Initialize USER push-button, will be used to trigger an interrupt each time it's pressed.*/
  BSP_PB_Init(BUTTON_USER, BUTTON_MODE_EXTI);

  /* Initialize COM1 port (115200, 8 bits (7-bit data + 1 stop bit), no parity */
  BspCOMInit.BaudRate   = 115200;
  BspCOMInit.WordLength = COM_WORDLENGTH_8B;
  BspCOMInit.StopBits   = COM_STOPBITS_1;
  BspCOMInit.Parity     = COM_PARITY_NONE;
  BspCOMInit.HwFlowCtl  = COM_HWCONTROL_NONE;
  if (BSP_COM_Init(COM1, &BspCOMInit) != BSP_ERROR_NONE)
  {
    Error_Handler();
  }

  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    BSP_LED_Toggle(LED_GREEN);

    printf("tick %lu | SYSCLK %lu Hz | HCLK %lu Hz | button %ld\r\n",
           (unsigned long)tick_count++,
           (unsigned long)HAL_RCC_GetSysClockFreq(),
           (unsigned long)HAL_RCC_GetHCLKFreq(),
           (long)BSP_PB_GetState(BUTTON_USER));

    HAL_Delay(500);

  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Supply configuration update enable
  */
  HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);

  while(!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI48|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.HSI48State = RCC_HSI48_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 68;
  RCC_OscInitStruct.PLL.PLLP = 1;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLL1VCIRANGE_3;
  RCC_OscInitStruct.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
  RCC_OscInitStruct.PLL.PLLFRACN = 6144;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_D3PCLK1|RCC_CLOCKTYPE_D1PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_APB3_DIV2;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV2;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_3) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
/**
  * @brief  Extra MPU regions so RAM_D2 is safe to share with the ETH DMA.
  * @note   Runs after CubeMX's MPU_Config() (which sets region 0, the
  *         speculative-access guard) and before the caches are enabled.
  *         Region numbers matter: on ARMv7-M the HIGHER-numbered region wins
  *         where regions overlap, so region 2 carves the descriptors out of
  *         region 1 without any address arithmetic.
  */
static void MPU_Config_Ethernet(void)
{
  MPU_Region_InitTypeDef r = {0};

  HAL_MPU_Disable();   /* region 0 from MPU_Config() persists in the registers */

  /* Region 1: all 32 KB of RAM_D2 as Normal, NON-CACHEABLE.
   * Covers the lwIP zero-copy RX pool at 0x30000100. Normal (not Device) so
   * memcpy over packet payloads stays fast. */
  r.Enable           = MPU_REGION_ENABLE;
  r.Number           = MPU_REGION_NUMBER1;
  r.BaseAddress      = 0x30000000u;
  r.Size             = MPU_REGION_SIZE_32KB;
  r.SubRegionDisable = 0x00;
  r.TypeExtField     = MPU_TEX_LEVEL1;
  r.AccessPermission = MPU_REGION_FULL_ACCESS;
  r.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  r.IsShareable      = MPU_ACCESS_SHAREABLE;
  r.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  r.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
  HAL_MPU_ConfigRegion(&r);

  /* Region 2: the 256 B of Rx/Tx descriptors as DEVICE memory.
   * Device forbids reordering and merging, which the polled OWN-bit
   * handshake between CPU and DMA depends on. */
  r.Enable           = MPU_REGION_ENABLE;
  r.Number           = MPU_REGION_NUMBER2;
  r.BaseAddress      = 0x30000000u;
  r.Size             = MPU_REGION_SIZE_256B;
  r.SubRegionDisable = 0x00;
  r.TypeExtField     = MPU_TEX_LEVEL0;
  r.AccessPermission = MPU_REGION_FULL_ACCESS;
  r.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
  r.IsShareable      = MPU_ACCESS_NOT_SHAREABLE;
  r.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
  r.IsBufferable     = MPU_ACCESS_BUFFERABLE;
  HAL_MPU_ConfigRegion(&r);

  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}
/**
  * @brief  Fixed workload: repeatedly read an 8 KB window of flash and do a
  *         little branchy arithmetic on it.
  * @note   8 KB fits comfortably inside the 16 KB D-cache, so repeat passes
  *         should hit rather than thrash. `volatile` stops the compiler
  *         hoisting the loads -- we want the memory traffic to actually
  *         happen so the cache has something to do.
  */
static uint32_t bench_workload(void)
{
  const volatile uint32_t *flash = (const volatile uint32_t *)0x08000000u;
  uint32_t acc = 0x12345678u;

  for (uint32_t pass = 0u; pass < 64u; pass++)
  {
    for (uint32_t i = 0u; i < 2048u; i++)
    {
      uint32_t v = flash[i];
      acc += v;
      if ((v & 1u) != 0u) { acc = (acc << 1) | (acc >> 31); }
      else                { acc ^= 0x9E3779B9u; }
    }
  }
  return acc;
}

/**
  * @brief  Time the workload with caches off, then I-cache, then I+D cache.
  * @note   Leaves BOTH CACHES OFF on exit -- this run is otherwise identical
  *         to the firmware we know works, so Ethernet is unaffected. Enabling
  *         them for real is a separate step.
  *         Interrupts are masked so the 1 kHz TIM6 tick cannot skew the count.
  */
static void bench_cache(void)
{
  uint32_t t0;

  /* Enable the DWT cycle counter. */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0u;
  DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;

  /* Confirm it is actually counting before trusting any number below. */
  t0 = DWT->CYCCNT;
  for (volatile uint32_t d = 0u; d < 100u; d++) { }
  g_bench_dwt_ok = (DWT->CYCCNT != t0) ? 1u : 0u;
  if (g_bench_dwt_ok == 0u) { return; }

  __disable_irq();

  t0 = DWT->CYCCNT; (void)bench_workload();
  g_bench_nocache = DWT->CYCCNT - t0;

  SCB_EnableICache();
  t0 = DWT->CYCCNT; (void)bench_workload();
  g_bench_icache = DWT->CYCCNT - t0;

  SCB_EnableDCache();
  t0 = DWT->CYCCNT; (void)bench_workload();
  g_bench_idcache = DWT->CYCCNT - t0;

  /* Restore the known-good state. */
  /* EXPERIMENT: leave both caches ENABLED. The MPU still has only the
   * speculative-access region, so RAM_D2 is cacheable write-back by the
   * ARM default map -- i.e. the Ethernet descriptors and buffers are now
   * cached while the DMA writes them behind the CPU's back. */

  __enable_irq();
}
/**
  * @brief  Retarget the C library printf() to the ST-LINK virtual COM port.
  * @note   USART3 on PD8/PD9, already brought up by BSP_COM_Init() above.
  *         The newlib stub in syscalls.c is declared __weak, so this strong
  *         definition wins at link time.
  */
int _write(int file, char *ptr, int len)
{
  (void)file;
  if (HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)ptr, (uint16_t)len,
                        HAL_MAX_DELAY) != HAL_OK)
  {
    return -1;
  }
  return len;
}


/* USER CODE END 4 */

 /* MPU Configuration */

void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  /* Disables the MPU */
  HAL_MPU_Disable();

  /** Initializes and configures the Region and the memory to be protected
  */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress = 0x0;
  MPU_InitStruct.Size = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;

  HAL_MPU_ConfigRegion(&MPU_InitStruct);
  /* Enables the MPU */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM6 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM6)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
