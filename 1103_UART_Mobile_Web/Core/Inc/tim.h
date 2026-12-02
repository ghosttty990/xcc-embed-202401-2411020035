/**
  ******************************************************************************
  * @file    tim.h
  * @brief   TIM6 = 1 Hz software clock tick, TIM7 = 1 kHz digit multiplex.
  ******************************************************************************
  */
#ifndef __TIM_H
#define __TIM_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

extern TIM_HandleTypeDef htim6;
extern TIM_HandleTypeDef htim7;

void MX_TIM6_Init(void);
void MX_TIM7_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* __TIM_H */
