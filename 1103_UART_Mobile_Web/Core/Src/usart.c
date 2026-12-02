/**
  ******************************************************************************
  * @file    usart.c
  * @brief   USART1 for the PC gateway link.
  *          PA9 = TX, PA10 = RX, 115200 8N1, no flow control.
  *          RX is interrupt driven into a 256 byte ring so that the main loop
  *          (DHT11 bit-banging, LCD refresh) never loses a byte.
  ******************************************************************************
  */
#include "usart.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

UART_HandleTypeDef huart1;

#define RX_RING_SIZE 256

static uint8_t rx_byte;
static volatile uint8_t  rx_ring[RX_RING_SIZE];
static volatile uint16_t rx_head;
static volatile uint16_t rx_tail;
static volatile uint8_t  rx_overflow;

static void usart_start_rx(void)
{
  HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
}

void MX_USART1_UART_Init(void)
{
  GPIO_InitTypeDef gpio = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_USART1_CLK_ENABLE();

  gpio.Pin       = GPIO_PIN_9 | GPIO_PIN_10;
  gpio.Mode      = GPIO_MODE_AF_PP;
  gpio.Pull      = GPIO_PULLUP;
  gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
  gpio.Alternate = GPIO_AF7_USART1;
  HAL_GPIO_Init(GPIOA, &gpio);

  huart1.Instance          = USART1;
  huart1.Init.BaudRate     = 115200;
  huart1.Init.WordLength   = UART_WORDLENGTH_8B;
  huart1.Init.StopBits     = UART_STOPBITS_1;
  huart1.Init.Parity       = UART_PARITY_NONE;
  huart1.Init.Mode         = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }

  HAL_NVIC_SetPriority(USART1_IRQn, 3, 0);
  HAL_NVIC_EnableIRQ(USART1_IRQn);

  usart_start_rx();
}

/* CubeMX would place this in stm32f4xx_it.c; it lives here with the driver. */
void USART1_IRQHandler(void)
{
  HAL_UART_IRQHandler(&huart1);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    uint16_t next = (uint16_t)((rx_head + 1) % RX_RING_SIZE);
    if (next != rx_tail)
    {
      rx_ring[rx_head] = rx_byte;
      rx_head = next;
    }
    else
    {
      rx_overflow = 1;
    }
    usart_start_rx();
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    __HAL_UART_CLEAR_OREFLAG(huart);
    usart_start_rx();
  }
}

uint16_t uart_available(void)
{
  return (uint16_t)((rx_head + RX_RING_SIZE - rx_tail) % RX_RING_SIZE);
}

int uart_getc(void)
{
  int c;
  if (rx_head == rx_tail)
  {
    return -1;
  }
  c = rx_ring[rx_tail];
  rx_tail = (uint16_t)((rx_tail + 1) % RX_RING_SIZE);
  return c;
}

void uart_send(const char *s)
{
  HAL_UART_Transmit(&huart1, (uint8_t *)s, (uint16_t)strlen(s), 200);
}

void uart_sendf(const char *fmt, ...)
{
  char buf[192];
  va_list ap;
  int n;

  va_start(ap, fmt);
  n = vsnprintf(buf, sizeof(buf) - 3, fmt, ap);
  va_end(ap);
  if (n < 0)
  {
    return;
  }
  if (n > (int)sizeof(buf) - 3)
  {
    n = (int)sizeof(buf) - 3;
  }
  buf[n++] = '\r';
  buf[n++] = '\n';
  buf[n]   = '\0';
  HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)n, 200);
}
