/**
  ******************************************************************************
  * @file    tim.c
  * @brief   TIM6 (APB1 timer clock 84 MHz): PSC 8399, ARR 9999 -> 1 Hz.
  *          TIM7 (APB1 timer clock 84 MHz): PSC 83,   ARR 999  -> 1 kHz.
  *
  *          TIM6 drives the software clock, TIM7 multiplexes the 6 digit
  *          7-segment display so the display stays alive while the main loop
  *          is blocked inside a DHT11 transaction (~25 ms).
  ******************************************************************************
  */
#include "tim.h"

TIM_HandleTypeDef htim6;
TIM_HandleTypeDef htim7;

void MX_TIM6_Init(void)
{
  TIM_ClockConfigTypeDef clock = {0};

  __HAL_RCC_TIM6_CLK_ENABLE();

  htim6.Instance               = TIM6;
  htim6.Init.Prescaler         = 8399;
  htim6.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim6.Init.Period            = 9999;
  htim6.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }

  clock.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim6, &clock) != HAL_OK)
  {
    Error_Handler();
  }


  HAL_NVIC_SetPriority(TIM6_DAC_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
  HAL_TIM_Base_Start_IT(&htim6);
}

void MX_TIM7_Init(void)
{
  TIM_ClockConfigTypeDef clock = {0};

  __HAL_RCC_TIM7_CLK_ENABLE();

  htim7.Instance               = TIM7;
  htim7.Init.Prescaler         = 83;
  htim7.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim7.Init.Period            = 999;
  htim7.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim7.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim7) != HAL_OK)
  {
    Error_Handler();
  }

  clock.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim7, &clock) != HAL_OK)
  {
    Error_Handler();
  }


  HAL_NVIC_SetPriority(TIM7_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(TIM7_IRQn);
  HAL_TIM_Base_Start_IT(&htim7);
}

void TIM6_DAC_IRQHandler(void)
{
  HAL_TIM_IRQHandler(&htim6);
}

void TIM7_IRQHandler(void)
{
  HAL_TIM_IRQHandler(&htim7);
}
