/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32h7xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define LED1_Pin GPIO_PIN_2
#define LED1_GPIO_Port GPIOE
#define LED2_Pin GPIO_PIN_3
#define LED2_GPIO_Port GPIOE
#define LED3_Pin GPIO_PIN_4
#define LED3_GPIO_Port GPIOE
#define LED4_Pin GPIO_PIN_5
#define LED4_GPIO_Port GPIOE
#define LCD_CS_Pin GPIO_PIN_6
#define LCD_CS_GPIO_Port GPIOE
#define KEY1_Pin GPIO_PIN_7
#define KEY1_GPIO_Port GPIOE
#define KEY2_Pin GPIO_PIN_8
#define KEY2_GPIO_Port GPIOE
#define KEY3_Pin GPIO_PIN_9
#define KEY3_GPIO_Port GPIOE
#define KEY4_Pin GPIO_PIN_10
#define KEY4_GPIO_Port GPIOE
#define ML307C_RX_Pin GPIO_PIN_12
#define ML307C_RX_GPIO_Port GPIOB
#define ML307C_TX_Pin GPIO_PIN_13
#define ML307C_TX_GPIO_Port GPIOB
#define RS485_TX1_Pin GPIO_PIN_14
#define RS485_TX1_GPIO_Port GPIOB
#define RS485_RX1_Pin GPIO_PIN_15
#define RS485_RX1_GPIO_Port GPIOB
#define RS485_TX2_Pin GPIO_PIN_8
#define RS485_TX2_GPIO_Port GPIOD
#define RS485_RX2_Pin GPIO_PIN_9
#define RS485_RX2_GPIO_Port GPIOD
#define ML307C_EN_Pin GPIO_PIN_11
#define ML307C_EN_GPIO_Port GPIOD
#define RS485DE_2_Pin GPIO_PIN_12
#define RS485DE_2_GPIO_Port GPIOD
#define RS485DE_1_Pin GPIO_PIN_12
#define RS485DE_1_GPIO_Port GPIOA
#define DEBUG_TX_Pin GPIO_PIN_5
#define DEBUG_TX_GPIO_Port GPIOD
#define DEBUG_RX_Pin GPIO_PIN_6
#define DEBUG_RX_GPIO_Port GPIOD
#define LCD_PWM_Pin GPIO_PIN_7
#define LCD_PWM_GPIO_Port GPIOB
#define LCD_SCL_Pin GPIO_PIN_9
#define LCD_SCL_GPIO_Port GPIOB
#define LCD_SDA_Pin GPIO_PIN_0
#define LCD_SDA_GPIO_Port GPIOE
#define LCD_RESET_Pin GPIO_PIN_1
#define LCD_RESET_GPIO_Port GPIOE

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
