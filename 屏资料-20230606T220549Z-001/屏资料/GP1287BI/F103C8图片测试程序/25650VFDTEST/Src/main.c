/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * <h2><center>&copy; Copyright (c) 2020 STMicroelectronics.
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
#include "spi.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "stdarg.h"
#include "images.h"

/*
LED = PC13
片选# = PA4
时钟 = PA5
数据 = PA7
高压使能 = PB1
复位# = PB10

为保证中文注译在CUBEMX重新生成时不乱码，此文档已改为GB2312编码
*/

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

// SPI发送八位数据，不控制CS引脚
void SPI_WrtieByte(const uint8_t data)
{
  while (LL_SPI_IsActiveFlag_TXE(SPI1) == RESET) // 等待SPI缓冲区为空
  {
    __NOP();
  }
  LL_SPI_TransmitData8(SPI1, data);
}

// 向VFD写命令
// total：要发送的命令总数
// va ：要发送的具体命令
void WriteCMD(const uint8_t total, ...)
{
  va_list cmd;
  va_start(cmd, total);
  if (LL_SPI_IsEnabled(SPI1))
  {
    LL_GPIO_ResetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
    for (uint8_t i = 0; i < total; i++)
    {
      SPI_WrtieByte(va_arg(cmd, int));
    }
    while (LL_SPI_IsActiveFlag_BSY(SPI1)) // 等待SPI全部发送完成
    {
      __NOP();
    }
    LL_GPIO_SetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
  }
  va_end(cmd);
}

// 向VFD写显示数据
// x：X起始位置
// y：Y起始位置
// y_length：Y折返长度（必须为8的倍数减1，例如：折返长度为8像素，填入0x07）
// data：显示数据数组
// data_size：显示数据数组大小
void WriteDisplayDATA(const uint8_t x, const uint8_t y, const uint8_t y_length, const uint8_t *data, const uint16_t data_size)
{
  if (LL_SPI_IsEnabled(SPI1))
  {
    LL_GPIO_ResetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
    SPI_WrtieByte(0xF0);
    SPI_WrtieByte(x);
    SPI_WrtieByte(y + 0x04); // Y起始位置加了4像素，跳过开头不显示区域
    SPI_WrtieByte(y_length);
    for (uint16_t i = 0; i < data_size; i++)
    {
      SPI_WrtieByte(data[i]);
    }
    while (LL_SPI_IsActiveFlag_BSY(SPI1)) // 等待SPI全部发送完成
    {
      __NOP();
    }
    LL_GPIO_SetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
  }
}

// VFD初始化
void VFD_Init(void)
{
  LL_GPIO_ResetOutputPin(RST_GPIO_Port, RST_Pin);
  LL_mDelay(1);
  LL_GPIO_SetOutputPin(RST_GPIO_Port, RST_Pin);
  LL_mDelay(1);
  WriteCMD(1, 0xAA);                                           // Software Reset
  WriteCMD(3, 0xCC, 0x02, 0x00);                               // VFD Mode Setting
  WriteCMD(8, 0xE0, 0xFF, 0x31, 0x00, 0x20, 0x00, 0x00, 0x80); // Display Area Setting
  WriteCMD(5, 0xB1, 0x20, 0x3F, 0x00, 0x01);                   // Internal Speed Setting
  WriteCMD(3, 0xA0, 0x00, 0x30);                               // Dimming Level Setting （亮度设置，车机默认0x00，0x66，可设置值为0-1023）
  WriteCMD(1, 0x55);                                           // Memory Map Clear
  LL_mDelay(10);                                               // 等待内部RAM清零
  WriteCMD(3, 0xC0, 0x00, 0x04);                               // DW1 position setting
  WriteCMD(3, 0xD0, 0x00, 0x3C);                               // DW2 position setting
  WriteCMD(2, 0x90, 0x00);                                     // 未知命令
  WriteCMD(2, 0x80, 0x00);                                     // Display Mode Setting
  WriteCMD(2, 0x08, 0x00);                                     // T1 INT Setting
}

// VFD清屏
// color：指定颜色（0x00，0xFF）
void VFD_CLS(const uint8_t color)
{
  if (LL_SPI_IsEnabled(SPI1))
  {
    LL_GPIO_ResetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
    SPI_WrtieByte(0xF0);
    SPI_WrtieByte(0);
    SPI_WrtieByte(0x04);
    SPI_WrtieByte(0x37);
    for (uint16_t i = 0; i < 1792; i++)
    {
      SPI_WrtieByte(color);
    }
    while (LL_SPI_IsActiveFlag_BSY(SPI1)) // 等待SPI全部发送完成
    {
      __NOP();
    }
    LL_GPIO_SetOutputPin(SPI1_CS_GPIO_Port, SPI1_CS_Pin);
  }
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
  

  LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_AFIO);
  LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_PWR);

  NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);

  /* System interrupt init*/

  /** NOJTAG: JTAG-DP Disabled and SW-DP Enabled 
  */
  LL_GPIO_AF_Remap_SWJ_NOJTAG();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_SPI1_Init();
  /* USER CODE BEGIN 2 */

  LL_SPI_Enable(SPI1); // 启动SPI1

  LL_GPIO_ResetOutputPin(LED_GPIO_Port, LED_Pin);

  LL_GPIO_SetOutputPin(HVEN_GPIO_Port, HVEN_Pin); // 启动灯丝、高压
  LL_mDelay(2000);                                // 等待灯丝加热

  VFD_Init(); // VFD初始化

  /* USER CODE END 2 */
 
 

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

    WriteDisplayDATA(0, 0, 0x37, gImage_IMG2, sizeof(gImage_IMG2) / sizeof(uint8_t)); // 发送图片2
    LL_mDelay(10000);

    WriteDisplayDATA(0, 0, 0x37, gImage_IMG1, sizeof(gImage_IMG1) / sizeof(uint8_t)); // 发送图片1
    LL_mDelay(3000);

    VFD_CLS(0xFF);
    LL_mDelay(3000);

    VFD_CLS(0x55);
    LL_mDelay(3000);

    VFD_CLS(0xAA);
    LL_mDelay(3000);

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  LL_FLASH_SetLatency(LL_FLASH_LATENCY_2);

   if(LL_FLASH_GetLatency() != LL_FLASH_LATENCY_2)
  {
    Error_Handler();  
  }
  LL_RCC_HSE_Enable();

   /* Wait till HSE is ready */
  while(LL_RCC_HSE_IsReady() != 1)
  {
    
  }
  LL_RCC_PLL_ConfigDomain_SYS(LL_RCC_PLLSOURCE_HSE_DIV_1, LL_RCC_PLL_MUL_9);
  LL_RCC_PLL_Enable();

   /* Wait till PLL is ready */
  while(LL_RCC_PLL_IsReady() != 1)
  {
    
  }
  LL_RCC_SetAHBPrescaler(LL_RCC_SYSCLK_DIV_1);
  LL_RCC_SetAPB1Prescaler(LL_RCC_APB1_DIV_2);
  LL_RCC_SetAPB2Prescaler(LL_RCC_APB2_DIV_1);
  LL_RCC_SetSysClkSource(LL_RCC_SYS_CLKSOURCE_PLL);

   /* Wait till System clock is ready */
  while(LL_RCC_GetSysClkSource() != LL_RCC_SYS_CLKSOURCE_STATUS_PLL)
  {
  
  }
  LL_Init1msTick(72000000);
  LL_SYSTICK_SetClkSource(LL_SYSTICK_CLKSOURCE_HCLK);
  LL_SetSystemCoreClock(72000000);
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

  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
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
     tex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
