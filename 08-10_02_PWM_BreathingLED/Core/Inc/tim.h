/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    tim.h
  * @brief   TIM6（1 ms 应用节拍，更新中断）与 TIM10_CH1（10 kHz PWM）初始化
  ******************************************************************************
  */
/* USER CODE END Header */

#ifndef __TIM_H
#define __TIM_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

extern TIM_HandleTypeDef htim6;
extern TIM_HandleTypeDef htim10;

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

void MX_TIM6_Init(void);
void MX_TIM10_Init(void);

/* USER CODE BEGIN Prototypes */

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __TIM_H */
