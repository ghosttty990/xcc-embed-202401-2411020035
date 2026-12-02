/**
  ******************************************************************************
  * @file    dht11.h
  * @brief   DHT11 on PC13, single-wire bit-banged with the DWT cycle counter.
  ******************************************************************************
  */
#ifndef __DHT11_H
#define __DHT11_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

typedef enum
{
  DHT11_OK = 0,
  DHT11_ERR_TIMEOUT,
  DHT11_ERR_CHECKSUM
} dht11_status_t;

void dht11_init(void);

/**
  * @brief  Read one sample. Blocking for about 25 ms.
  * @param  t_int  temperature integer part  (degC)
  * @param  t_dec  temperature decimal part  (0.1 degC)
  * @param  h_int  humidity integer part     (%RH)
  * @param  h_dec  humidity decimal part     (0.1 %RH)
  * @retval DHT11_OK on success, error code otherwise; outputs untouched on error.
  */
dht11_status_t dht11_read(uint8_t *t_int, uint8_t *t_dec,
                          uint8_t *h_int, uint8_t *h_dec);

#ifdef __cplusplus
}
#endif

#endif /* __DHT11_H */
