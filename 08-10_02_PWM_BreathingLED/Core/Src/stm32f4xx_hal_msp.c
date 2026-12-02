/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    stm32f4xx_hal_msp.c
  * @brief   外设 MSP 初始化：时钟使能、NVIC、PF6 复用功能
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

void HAL_MspInit(void)
{

  /* USER CODE BEGIN MspInit 0 */

  /* USER CODE END MspInit 0 */

  __HAL_RCC_SYSCFG_CLK_ENABLE();
  __HAL_RCC_PWR_CLK_ENABLE();

  /* USER CODE BEGIN MspInit 1 */

  /* USER CODE END MspInit 1 */
}

/**
  * @brief TIM 基础功能 MSP 初始化（TIM6：应用节拍）
  */
void HAL_TIM_Base_MspInit(TIM_HandleTypeDef* htim_base)
{
  if (htim_base->Instance == TIM6)
  {
    /* Peripheral clock enable */
    __HAL_RCC_TIM6_CLK_ENABLE();

    /* TIM6 中断配置：更新中断，优先级 2 */
    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, 2U, 0U);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
  }
}

/**
  * @brief TIM PWM 功能 MSP 初始化（TIM10：PWM 输出到 L7/PF6，AF3）
  */
void HAL_TIM_PWM_MspInit(TIM_HandleTypeDef* htim_pwm)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  if (htim_pwm->Instance == TIM10)
  {
    /* Peripheral clock enable */
    __HAL_RCC_TIM10_CLK_ENABLE();

    /* PF6 复用功能：AF3 = TIM10_CH1，推挽输出 */
    __HAL_RCC_GPIOF_CLK_ENABLE();
    GPIO_InitStruct.Pin = L7_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
    GPIO_InitStruct.Alternate = GPIO_AF3_TIM10;
    HAL_GPIO_Init(L7_GPIO_Port, &GPIO_InitStruct);
  }
}
