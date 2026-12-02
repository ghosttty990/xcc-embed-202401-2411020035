/**
  ******************************************************************************
  * @file    usart.h
  * @brief   USART1 (PA9/PA10, 115200 8N1) - link to the PC gateway.
  ******************************************************************************
  */
#ifndef __USART_H
#define __USART_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

extern UART_HandleTypeDef huart1;

void MX_USART1_UART_Init(void);

/* blocking transmit of a text line already terminated with \r\n */
void uart_send(const char *s);

/* formatted line, adds \r\n, max 180 chars */
void uart_sendf(const char *fmt, ...);

/* -1 when the receive ring is empty */
int  uart_getc(void);
uint16_t uart_available(void);

#ifdef __cplusplus
}
#endif

#endif /* __USART_H */
