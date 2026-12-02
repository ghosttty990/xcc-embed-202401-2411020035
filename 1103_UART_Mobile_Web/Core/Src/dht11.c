/**
  ******************************************************************************
  * @file    dht11.c
  * @brief   DHT11 driver, PC13, open-drain style bit-banging.
  *
  *          Timing reference is the Cortex-M4 DWT cycle counter, so the
  *          measurement does not depend on HAL_Delay() resolution.
  *
  *          Start: MCU pulls the line low >= 18 ms, releases it (input with
  *          pull-up). Sensor answers 80 us low + 80 us high, then 40 bits.
  *          Each bit = 50 us low + 26-28 us high (0) or 70 us high (1).
  ******************************************************************************
  */
#include "dht11.h"

#define DHT11_GPIO_PORT  GPIOC
#define DHT11_GPIO_PIN   GPIO_PIN_13

/* 168 MHz core clock -> 168 cycles per microsecond */
#define CYCLES_PER_US    168u

static void dht11_delay_us(uint32_t us)
{
  uint32_t start = DWT->CYCCNT;
  uint32_t ticks = us * CYCLES_PER_US;
  while ((DWT->CYCCNT - start) < ticks)
  {
  }
}

static void dht11_dwt_init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
}

static void dht11_pin_output(void)
{
  GPIO_InitTypeDef gpio = {0};
  gpio.Pin   = DHT11_GPIO_PIN;
  gpio.Mode  = GPIO_MODE_OUTPUT_PP;
  gpio.Pull  = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

static void dht11_pin_input(void)
{
  GPIO_InitTypeDef gpio = {0};
  gpio.Pin   = DHT11_GPIO_PIN;
  gpio.Mode  = GPIO_MODE_INPUT;
  gpio.Pull  = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(DHT11_GPIO_PORT, &gpio);
}

/* Wait until the line equals level, return 0 on success, 1 on timeout. */
static int dht11_wait_level(GPIO_PinState level, uint32_t timeout_us)
{
  uint32_t start = DWT->CYCCNT;
  uint32_t limit = timeout_us * CYCLES_PER_US;

  while (HAL_GPIO_ReadPin(DHT11_GPIO_PORT, DHT11_GPIO_PIN) != level)
  {
    if ((DWT->CYCCNT - start) > limit)
    {
      return 1;
    }
  }
  return 0;
}

void dht11_init(void)
{
  __HAL_RCC_GPIOC_CLK_ENABLE();
  dht11_dwt_init();
  dht11_pin_input();
  HAL_GPIO_WritePin(DHT11_GPIO_PORT, DHT11_GPIO_PIN, GPIO_PIN_SET);
}

dht11_status_t dht11_read(uint8_t *t_int, uint8_t *t_dec,
                          uint8_t *h_int, uint8_t *h_dec)
{
  uint8_t  data[5] = {0};
  uint32_t high_start;
  uint32_t high_cycles;
  uint8_t  i;

  /* Start signal: low >= 18 ms */
  dht11_pin_output();
  HAL_GPIO_WritePin(DHT11_GPIO_PORT, DHT11_GPIO_PIN, GPIO_PIN_RESET);
  HAL_Delay(20);
  HAL_GPIO_WritePin(DHT11_GPIO_PORT, DHT11_GPIO_PIN, GPIO_PIN_SET);
  dht11_delay_us(30);
  dht11_pin_input();

  /* Sensor response: 80 us low, 80 us high */
  if (dht11_wait_level(GPIO_PIN_RESET, 120) != 0)
  {
    return DHT11_ERR_TIMEOUT;
  }
  if (dht11_wait_level(GPIO_PIN_SET, 120) != 0)
  {
    return DHT11_ERR_TIMEOUT;
  }
  if (dht11_wait_level(GPIO_PIN_RESET, 120) != 0)
  {
    return DHT11_ERR_TIMEOUT;
  }

  /* 40 bits, MSB first: 5 bytes */
  for (i = 0; i < 40; i++)
  {
    /* 50 us low starts the bit */
    if (dht11_wait_level(GPIO_PIN_SET, 100) != 0)
    {
      return DHT11_ERR_TIMEOUT;
    }
    high_start = DWT->CYCCNT;
    if (dht11_wait_level(GPIO_PIN_RESET, 120) != 0)
    {
      return DHT11_ERR_TIMEOUT;
    }
    high_cycles = DWT->CYCCNT - high_start;

    data[i / 8] <<= 1;
    if (high_cycles > (50u * CYCLES_PER_US))
    {
      data[i / 8] |= 1u;
    }
  }

  /* Line must be free again before the next transaction */
  dht11_pin_input();

  if ((uint8_t)(data[0] + data[1] + data[2] + data[3]) != data[4])
  {
    return DHT11_ERR_CHECKSUM;
  }

  *h_int = data[0];
  *h_dec = data[1];
  *t_int = data[2];
  *t_dec = data[3];
  return DHT11_OK;
}
