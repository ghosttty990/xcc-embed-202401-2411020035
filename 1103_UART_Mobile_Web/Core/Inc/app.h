/**
  ******************************************************************************
  * @file    app.h
  * @brief   Application: software clock, DHT11 sampling, LCD page,
  *          key adjust and the text protocol for the PC gateway.
  ******************************************************************************
  */
#ifndef __APP_H
#define __APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

void app_init(void);
void app_loop(void);

/* ISR hooks called from HAL_TIM_PeriodElapsedCallback */
void app_tick_1s(void);
void app_scan_digit(void);

/* 0 = last sample valid, 1 = last sample failed (old values are kept) */
uint8_t app_sensor_bad(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_H */
