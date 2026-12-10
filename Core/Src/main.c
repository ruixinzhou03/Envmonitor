/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.</center></h2>
  *
  * This software component is licensed by ST under BSD 3-Clause license,
  * the "License"; You may not use this file except in compliance with the
  * License. You may obtain a copy of the License at:
  *                        opensource.org/licenses/BSD-3-Clause
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "rtc.h"
#include "usart.h"
#include "gpio.h"
#include "fsmc.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "lcd.h"
#include "key.h"
#include "input.h"
#include "menu.h"
#include "rtc_time.h"   /* Bsp 的时间模块(与 CubeMX 的 rtc.h 同名异构, 故带后缀) */
#include "sensor.h"     /* App: 数据中枢唯一写者(DHT11 模拟模式) */
#include "flash_cfg.h"  /* Bsp: 阈值配置持久化(内部 FLASH 最后一页) */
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

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* printf 重定向：C 库输出最终都落到 fputc 逐字符发出，
 * 把它接到 USART1，printf 就通了。阻塞式发送，M7 协议阶段再搬去 uart_dma.c */
int fputc(int ch, FILE *f)
{
    HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, HAL_MAX_DELAY);
    return ch;
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  MX_FSMC_Init();
  MX_RTC_Init();
  MX_ADC1_Init();
  /* USER CODE BEGIN 2 */
  printf("\r\n\r\n[EnvMonitor] build %s %s\r\n", __DATE__, __TIME__);
  printf("[EnvMonitor] sysclk = %lu MHz, enter main loop\r\n",
         SystemCoreClock / 1000000UL);

  /* M1: 屏幕就绪(认屏+初始化+清屏) → 菜单起航。
   * lcd_boot_demo()(三色带验收画面)保留在 lcd.c, 调试屏时可随时再叫它 */
  lcd_init();
  printf("[LCD] ID=0x%04X %s\r\n", (unsigned)lcddev.id,
         lcd_ready() ? "ready" : "NOT recognized");
  flash_cfg_init();       /* M6: 读配置页(magic/CRC 不过则写默认值) */
  sensor_init();          /* M4: 采集侧就绪(DHT11 模拟模式/真模式在此分流) */
  menu_init();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* 调度器(架构文档 §3.2): 每个模块自查"到点了没", 全程无阻塞 delay */
    key_scan();        /* Bsp: 按键扫描+消抖+长短按(内部自限 20ms) */
    input_process();   /* App: 物理事件 → 统一键值队列 */
    rtc_service();     /* Bsp: RTC 秒计数刷新到缓存(内部自限 500ms) */
    sensor_service();   /* App: 按节拍采集 → 写 env_data(DHT11 2s) */
    menu_process();    /* App: 键值响应(实时) + 页面刷新(100ms) */

    /* LED0 心跳：非阻塞时间片——这是全项目所有周期任务的通用模板
     * （架构文档 §3.2），M1 起菜单/采集/报警全都照这个样子写 */
    static uint32_t last_ms = 0;
    if (HAL_GetTick() - last_ms >= 500)
    {
        last_ms = HAL_GetTick();
        HAL_GPIO_TogglePin(LED0_GPIO_Port, LED0_Pin);
    }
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
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE|RCC_OSCILLATORTYPE_LSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.LSEState = RCC_LSE_ON;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_RTC|RCC_PERIPHCLK_ADC;
  PeriphClkInit.RTCClockSelection = RCC_RTCCLKSOURCE_LSE;
  /* ★ F1 ADC 时钟硬上限 14MHz(RM0008)。CubeMX 6.3 对 F1 有 bug: ADC prescaler
     不在界面暴露且 .ioc 缓存值(8M)与生成代码矛盾, 实际生成 DIV2=36MHz 违规
     —— ADC 在 36MHz 下行为不可预期(读数漂移/损坏风险)。
     PCLK2=72MHz → DIV6 = 12MHz, 唯一合规且≤14MHz 的选择(DIV4=18 仍超)。
     注意: 这行在生成区, CubeMX 再生成会冲掉 —— 若再生成后 ADC 读数异常,
     第一件事就是回来看这里(2026-12-09 真板踩坑记录)。 */
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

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
