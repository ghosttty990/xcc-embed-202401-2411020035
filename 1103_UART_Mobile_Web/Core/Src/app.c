/**
  ******************************************************************************
  * @file    app.c
  * @brief   Lab application.
  *
  *  Local functions (kept from the previous labs):
  *    - software clock: base 2025-12-01 00:00:00, TIM6 1 Hz, no RTC, reset
  *      returns to the initial value, no cross-day persistence
  *    - 6 digit 7-segment display, TIM7 1 kHz multiplex, HH:MM:SS
  *    - PE0/PE1/PE2 adjust hour / minute / second
  *    - DHT11 on PC13, ILI9341 page on FSMC NE4
  *
  *  New for this lab:
  *    - USART1 (115200 8N1) text protocol to the PC gateway
  *        ENV <date> <time> T=xx.xC H=xx.x%
  *        ERR DHT11 TIMEOUT|CHECKSUM
  *        ACK TIME OK <date> <time>   /   ACK TIME NG BAD_FIELD
  *    - downlink: 7 raw bytes, no header
  *        [year-2000, month, day, hour, minute, second, xor(0..5)]
  *      0xFF is the host resync padding and is ignored while idle.
  ******************************************************************************
  */
#include "app.h"
#include "dht11.h"
#include "tim.h"
#include "usart.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* FSMC mapping (same as the previous lab)                                    */
/* ------------------------------------------------------------------------- */
#define FSMC_NE3_BASE   0x68000000UL   /* 6 digit segment board            */
#define FSMC_NE4_BASE   0x6C000000UL   /* ILI9341: A6 selects command/data */
#define LCD_CMD_ADDR    (FSMC_NE4_BASE)
#define LCD_DATA_ADDR   (FSMC_NE4_BASE + 0x80)

#define COLOR_BLACK     0x0000
#define COLOR_WHITE     0xFFFF
#define COLOR_CYAN      0x07FF
#define COLOR_GREEN     0x07E0
#define COLOR_RED       0xF800
#define COLOR_GREY      0x8410
#define COLOR_BLUE      0x001F
#define COLOR_WHITE     0xFFFF
#define COLOR_NAVY      0x0010
#define COLOR_ORANGE    0xFD20
#define COLOR_BLUE_BG   0x02B6   /* the solid panel blue in the reference */

#define LCD_W           320
#define LCD_H           240

/* ------------------------------------------------------------------------- */
/* Software clock                                                            */
/* ------------------------------------------------------------------------- */
typedef struct
{
  uint16_t year;
  uint8_t  month;
  uint8_t  day;
  uint8_t  hour;
  uint8_t  minute;
  uint8_t  second;
} swclock_t;

static volatile swclock_t g_clock = {2025, 12, 1, 0, 0, 0};
static volatile uint8_t   g_digits[6] = {0, 0, 0, 0, 0, 0};
static volatile uint8_t   g_scan_index;

static uint8_t g_t_int, g_t_dec, g_h_int, g_h_dec;   /* last valid sample */
static volatile uint8_t g_sensor_bad = 1;

static uint32_t g_last_dht_ms;
static uint32_t g_boot_ms;

/* ------------------------------------------------------------------------- */
/* 7-segment table (common anode, select active low)                          */
/* ------------------------------------------------------------------------- */
static const uint8_t seg_code[11] =
    {0xC0, 0xF9, 0xA4, 0xB0, 0x99, 0x92, 0x82, 0xF8, 0x80, 0x90, 0xFF};
static const uint8_t bit_sel[6] = {0xFE, 0xFD, 0xFB, 0xF7, 0xEF, 0xDF};

static void seg_write(uint16_t word)
{
  *((volatile uint16_t *)FSMC_NE3_BASE) = word;
}

/* ------------------------------------------------------------------------- */
/* LCD primitives                                                            */
/* ------------------------------------------------------------------------- */
static void lcd_cmd(uint8_t c)
{
  *((volatile uint16_t *)LCD_CMD_ADDR) = c;
}

static void lcd_data(uint16_t d)
{
  *((volatile uint16_t *)LCD_DATA_ADDR) = d;
}

static void lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
  lcd_cmd(0x2A);
  lcd_data(x0 >> 8); lcd_data(x0 & 0xFF);
  lcd_data(x1 >> 8); lcd_data(x1 & 0xFF);
  lcd_cmd(0x2B);
  lcd_data(y0 >> 8); lcd_data(y0 & 0xFF);
  lcd_data(y1 >> 8); lcd_data(y1 & 0xFF);
  lcd_cmd(0x2C);
}

static void lcd_fill(uint16_t color)
{
  uint32_t i;
  lcd_window(0, 0, LCD_W - 1, LCD_H - 1);
  for (i = 0; i < (uint32_t)LCD_W * LCD_H; i++)
  {
    lcd_data(color);
  }
}

static void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                          uint16_t color)
{
  uint32_t i;
  if (w == 0 || h == 0) return;
  lcd_window(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
  for (i = 0; i < (uint32_t)w * h; i++)
  {
    lcd_data(color);
  }
}

static void lcd_init_panel(void)
{
  HAL_Delay(50);
  lcd_cmd(0xCF); lcd_data(0x00); lcd_data(0xC1); lcd_data(0x30);
  lcd_cmd(0xED); lcd_data(0x64); lcd_data(0x03); lcd_data(0x12); lcd_data(0x81);
  lcd_cmd(0xE8); lcd_data(0x85); lcd_data(0x10); lcd_data(0x7A);
  lcd_cmd(0xCB); lcd_data(0x39); lcd_data(0x2C); lcd_data(0x00); lcd_data(0x34); lcd_data(0x02);
  lcd_cmd(0xF7); lcd_data(0x20);
  lcd_cmd(0xEA); lcd_data(0x00); lcd_data(0x00);
  lcd_cmd(0xC0); lcd_data(0x1B);
  lcd_cmd(0xC1); lcd_data(0x01);
  lcd_cmd(0xC5); lcd_data(0x30); lcd_data(0x30);
  lcd_cmd(0xC7); lcd_data(0xB7);
  lcd_cmd(0x36); lcd_data(0x68);          /* landscape, RGB */
  lcd_cmd(0x3A); lcd_data(0x55);          /* 16 bit RGB565 */
  lcd_cmd(0xB1); lcd_data(0x00); lcd_data(0x1A);
  lcd_cmd(0xB6); lcd_data(0x0A); lcd_data(0xA2);
  lcd_cmd(0xF2); lcd_data(0x00);
  lcd_cmd(0x26); lcd_data(0x01);
  lcd_cmd(0xE0); lcd_data(0x0F); lcd_data(0x2A); lcd_data(0x28); lcd_data(0x08);
  lcd_data(0x0E); lcd_data(0x08); lcd_data(0x54); lcd_data(0xA9); lcd_data(0x43);
  lcd_data(0x0A); lcd_data(0x0F); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00);
  lcd_cmd(0xE1); lcd_data(0x00); lcd_data(0x15); lcd_data(0x17); lcd_data(0x07);
  lcd_data(0x11); lcd_data(0x06); lcd_data(0x2B); lcd_data(0x56); lcd_data(0x3C);
  lcd_data(0x05); lcd_data(0x10); lcd_data(0x0F); lcd_data(0x3F); lcd_data(0x3F); lcd_data(0x0F);
  lcd_cmd(0x11);
  HAL_Delay(120);
  lcd_cmd(0x29);
}

/* 5x7 font, one byte per column, bit0 = top row */
static const uint8_t font5x7[44][5] =
{
  {0x00, 0x00, 0x00, 0x00, 0x00}, /* space */
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 0 */
  {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 1 */
  {0x42, 0x61, 0x51, 0x49, 0x46}, /* 2 */
  {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 3 */
  {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 4 */
  {0x27, 0x45, 0x45, 0x45, 0x39}, /* 5 */
  {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 6 */
  {0x01, 0x71, 0x09, 0x05, 0x03}, /* 7 */
  {0x36, 0x49, 0x49, 0x49, 0x36}, /* 8 */
  {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 9 */
  {0x00, 0x00, 0x14, 0x00, 0x00}, /* : */
  {0x08, 0x08, 0x08, 0x08, 0x08}, /* - */
  {0x00, 0x60, 0x60, 0x00, 0x00}, /* . */
  {0x23, 0x13, 0x08, 0x64, 0x62}, /* % */
  {0x14, 0x14, 0x14, 0x14, 0x14}, /* = */
  {0x08, 0x08, 0x3E, 0x08, 0x08}, /* + */
  {0x20, 0x10, 0x08, 0x04, 0x02}, /* / */
  {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* A */
  {0x7F, 0x49, 0x49, 0x49, 0x36}, /* B */
  {0x3E, 0x41, 0x41, 0x41, 0x22}, /* C */
  {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* D */
  {0x7F, 0x49, 0x49, 0x49, 0x41}, /* E */
  {0x7F, 0x09, 0x09, 0x09, 0x01}, /* F */
  {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* G */
  {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* H */
  {0x00, 0x41, 0x7F, 0x41, 0x00}, /* I */
  {0x20, 0x40, 0x41, 0x3F, 0x01}, /* J */
  {0x7F, 0x08, 0x14, 0x22, 0x41}, /* K */
  {0x7F, 0x40, 0x40, 0x40, 0x40}, /* L */
  {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* M */
  {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* N */
  {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* O */
  {0x7F, 0x09, 0x09, 0x09, 0x06}, /* P */
  {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* Q */
  {0x7F, 0x09, 0x19, 0x29, 0x46}, /* R */
  {0x46, 0x49, 0x49, 0x49, 0x31}, /* S */
  {0x01, 0x01, 0x7F, 0x01, 0x01}, /* T */
  {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* U */
  {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* V */
  {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* W */
  {0x63, 0x14, 0x08, 0x14, 0x63}, /* X */
  {0x07, 0x08, 0x70, 0x08, 0x07}, /* Y */
  {0x61, 0x51, 0x49, 0x45, 0x43}  /* Z */
};

static const uint8_t *font_glyph(char c)
{
  if (c == ' ') return font5x7[0];
  if (c >= '0' && c <= '9') return font5x7[1 + (c - '0')];
  if (c >= 'A' && c <= 'Z') return font5x7[18 + (c - 'A')];
  if (c >= 'a' && c <= 'z') return font5x7[18 + (c - 'a')];
  switch (c)
  {
    case ':': return font5x7[11];
    case '-': return font5x7[12];
    case '.': return font5x7[13];
    case '%': return font5x7[14];
    case '=': return font5x7[15];
    case '+': return font5x7[16];
    case '/': return font5x7[17];
    default:  return font5x7[0];
  }
}

static void lcd_char(uint16_t x, uint16_t y, char c, uint8_t scale,
                     uint16_t fg, uint16_t bg)
{
  const uint8_t *g = font_glyph(c);
  uint16_t px, py;

  lcd_window(x, y, (uint16_t)(x + 5 * scale - 1), (uint16_t)(y + 7 * scale - 1));
  for (py = 0; py < (uint16_t)(7 * scale); py++)
  {
    uint8_t row = (uint8_t)(py / scale);
    for (px = 0; px < (uint16_t)(5 * scale); px++)
    {
      uint8_t col = (uint8_t)(px / scale);
      lcd_data(((g[col] >> row) & 1u) ? fg : bg);
    }
  }
}

static void lcd_text(uint16_t x, uint16_t y, const char *s, uint8_t scale,
                     uint16_t fg, uint16_t bg)
{
  while (*s)
  {
    lcd_char(x, y, *s++, scale, fg, bg);
    x = (uint16_t)(x + 6 * scale);
  }
}

/* ------------------------------------------------------------------------- */
/* Clock helpers                                                             */
/* ------------------------------------------------------------------------- */
static uint8_t days_in_month(uint16_t year, uint8_t month)
{
  static const uint8_t dim[12] =
      {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month == 2)
  {
    uint8_t leap = ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
    return (uint8_t)(28 + leap);
  }
  return dim[month - 1];
}

static void clock_normalize(volatile swclock_t *c)
{
  if (c->second >= 60) { c->second -= 60; c->minute++; }
  if (c->minute >= 60) { c->minute -= 60; c->hour++; }
  if (c->hour >= 24)   { c->hour -= 24; c->day++; }
  while (c->day > days_in_month(c->year, c->month))
  {
    c->day -= days_in_month(c->year, c->month);
    c->month++;
    if (c->month > 12)
    {
      c->month = 1;
      c->year++;
      if (c->year > 2099) c->year = 2000;
    }
  }
}

static void digits_from_clock(void)
{
  g_digits[0] = (uint8_t)(g_clock.hour / 10);
  g_digits[1] = (uint8_t)(g_clock.hour % 10);
  g_digits[2] = (uint8_t)(g_clock.minute / 10);
  g_digits[3] = (uint8_t)(g_clock.minute % 10);
  g_digits[4] = (uint8_t)(g_clock.second / 10);
  g_digits[5] = (uint8_t)(g_clock.second % 10);
}

void app_tick_1s(void)
{
  g_clock.second++;
  clock_normalize(&g_clock);
  digits_from_clock();
}

void app_scan_digit(void)
{
  uint8_t i = g_scan_index;
  seg_write((uint16_t)((bit_sel[i] << 8) | seg_code[g_digits[i]]));
  g_scan_index = (uint8_t)((i + 1) % 6);
}

uint8_t app_sensor_bad(void)
{
  return g_sensor_bad;
}

/* ------------------------------------------------------------------------- */
/* Key adjust: PE0 hour, PE1 minute, PE2 second (active low, pull-up)        */
/* ------------------------------------------------------------------------- */
static void keys_init(void)
{
  GPIO_InitTypeDef gpio = {0};
  __HAL_RCC_GPIOE_CLK_ENABLE();
  gpio.Pin  = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2;
  gpio.Mode = GPIO_MODE_INPUT;
  gpio.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOE, &gpio);
}

static void keys_scan(void)
{
  static uint8_t held[3] = {0, 0, 0};
  static uint8_t cnt[3]  = {0, 0, 0};
  const uint16_t pins[3] = {GPIO_PIN_0, GPIO_PIN_1, GPIO_PIN_2};
  uint8_t i;

  for (i = 0; i < 3; i++)
  {
    if (HAL_GPIO_ReadPin(GPIOE, pins[i]) == GPIO_PIN_RESET)
    {
      if (cnt[i] < 3) cnt[i]++;
      if (cnt[i] == 3 && !held[i])
      {
        held[i] = 1;
        __disable_irq();
        if (i == 0) g_clock.hour   = (uint8_t)((g_clock.hour + 1) % 24);
        if (i == 1) g_clock.minute = (uint8_t)((g_clock.minute + 1) % 60);
        if (i == 2) g_clock.second = 0;
        clock_normalize(&g_clock);
        digits_from_clock();
        __enable_irq();
      }
    }
    else
    {
      cnt[i] = 0;
      held[i] = 0;
    }
  }
}

/* ------------------------------------------------------------------------- */
/* Text protocol                                                             */
/* ------------------------------------------------------------------------- */
static void send_env(void)
{
  uart_sendf("ENV %04u-%02u-%02u %02u:%02u:%02u T=%u.%uC H=%u.%u%%",
             g_clock.year, g_clock.month, g_clock.day,
             g_clock.hour, g_clock.minute, g_clock.second,
             g_t_int, g_t_dec, g_h_int, g_h_dec);
}

#define RX_FRAME_LEN 7
#define RX_BUF_LEN   32

static uint8_t  g_frame[RX_BUF_LEN];
static uint8_t  g_frame_len;

static uint8_t frame_fields_valid(const uint8_t *f)
{
  uint16_t year = (uint16_t)(2000 + f[0]);
  if (f[1] < 1 || f[1] > 12) return 0;
  if (f[2] < 1 || f[2] > days_in_month(year, f[1])) return 0;
  if (f[3] > 23 || f[4] > 59 || f[5] > 59) return 0;
  return 1;
}

static void frame_apply(const uint8_t *f)
{
  __disable_irq();
  g_clock.year   = (uint16_t)(2000 + f[0]);
  g_clock.month  = f[1];
  g_clock.day    = f[2];
  g_clock.hour   = f[3];
  g_clock.minute = f[4];
  g_clock.second = f[5];
  digits_from_clock();
  __enable_irq();
}

static void rx_push(uint8_t b)
{
  uint8_t i;

  /* 0xFF is the host resync padding, only meaningful while idle */
  if (g_frame_len == 0 && b == 0xFF)
  {
    return;
  }

  if (g_frame_len >= RX_BUF_LEN)
  {
    memmove(g_frame, g_frame + 1, RX_BUF_LEN - 1);
    g_frame_len--;
  }
  g_frame[g_frame_len++] = b;

  while (g_frame_len >= RX_FRAME_LEN)
  {
    uint8_t ck = (uint8_t)(g_frame[0] ^ g_frame[1] ^ g_frame[2] ^
                           g_frame[3] ^ g_frame[4] ^ g_frame[5]);
    if (ck == g_frame[6])
    {
      if (frame_fields_valid(g_frame))
      {
        frame_apply(g_frame);
        uart_sendf("ACK TIME OK %04u-%02u-%02u %02u:%02u:%02u",
                   g_clock.year, g_clock.month, g_clock.day,
                   g_clock.hour, g_clock.minute, g_clock.second);
        g_frame_len = 0;
        return;
      }
      uart_send("ACK TIME NG BAD_FIELD\r\n");
      g_frame_len = 0;
      return;
    }
    /* bad checksum: slide one byte to recover the frame boundary */
    for (i = 0; i + 1 < g_frame_len; i++)
    {
      g_frame[i] = g_frame[i + 1];
    }
    g_frame_len--;
  }
}

static void rx_poll(void)
{
  int c;
  uint16_t guard = 0;

  while ((c = uart_getc()) >= 0 && guard++ < 128)
  {
    rx_push((uint8_t)c);
  }
}

/* ------------------------------------------------------------------------- */
/* DHT11 task                                                                */
/* ------------------------------------------------------------------------- */
static void dht_task(void)
{
  uint8_t ti = 0, td = 0, hi = 0, hd = 0;
  dht11_status_t st = dht11_read(&ti, &td, &hi, &hd);

  if (st == DHT11_OK)
  {
    g_t_int = ti;
    g_t_dec = td;
    g_h_int = hi;
    g_h_dec = hd;
    g_sensor_bad = 0;
    send_env();
  }
  else if (!g_sensor_bad)
  {
    g_sensor_bad = 1;
    uart_sendf("ERR DHT11 %s",
               (st == DHT11_ERR_TIMEOUT) ? "TIMEOUT" : "CHECKSUM");
  }
}

/* ------------------------------------------------------------------------- */
/* LCD page                                                                  */
/* ------------------------------------------------------------------------- */
#define LINE_MAX 24
static char g_last_time[LINE_MAX]   = "";
static char g_last_date[LINE_MAX]   = "";
static char g_last_temp[LINE_MAX]   = "";
static char g_last_humi[LINE_MAX]   = "";
static char g_last_status[LINE_MAX] = "";

static const char *g_week[7] =
    {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
     "Saturday"};

static uint8_t weekday_index(uint16_t y, uint8_t m, uint8_t d)
{
  static const uint8_t t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) { y -= 1; }
  return (uint8_t)((y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7);
}

static void lcd_line(uint16_t x, uint16_t y, char *last, const char *now,
                     uint8_t scale, uint16_t fg, uint16_t bg)
{
  if (strcmp(last, now) == 0)
  {
    return;
  }
  strncpy(last, now, LINE_MAX - 1);
  last[LINE_MAX - 1] = '\0';
  lcd_text(x, y, now, scale, fg, bg);
}

static void lcd_refresh(void)
{
  char buf[32];

  snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
           g_clock.hour, g_clock.minute, g_clock.second);
  lcd_line(88, 58, g_last_time, buf, 3, COLOR_ORANGE, COLOR_GREEN);

  snprintf(buf, sizeof(buf), "%04u-%02u-%02u %s",
           g_clock.year, g_clock.month, g_clock.day,
           g_week[weekday_index(g_clock.year, g_clock.month, g_clock.day)]);
  lcd_line(100, 94, g_last_date, buf, 1, COLOR_NAVY, COLOR_WHITE);

  if (g_sensor_bad)
  {
    lcd_line(20, 124, g_last_temp, "Temp: --.- C", 2, COLOR_GREY, COLOR_BLUE_BG);
    lcd_line(20, 156, g_last_humi, "Humi: --.- %RH", 2, COLOR_GREY, COLOR_BLUE_BG);
    lcd_line(20, 200, g_last_status, "DHT11: ERR", 2, COLOR_WHITE, COLOR_BLUE_BG);
  }
  else
  {
    snprintf(buf, sizeof(buf), "Temp: %u.%u C", (unsigned)g_t_int, (unsigned)g_t_dec);
    lcd_line(20, 124, g_last_temp, buf, 2, COLOR_WHITE, COLOR_BLUE_BG);
    snprintf(buf, sizeof(buf), "Humi: %u.%u %%RH", (unsigned)g_h_int, (unsigned)g_h_dec);
    lcd_line(20, 156, g_last_humi, buf, 2, COLOR_WHITE, COLOR_BLUE_BG);
    lcd_line(20, 200, g_last_status, "DHT11: OK", 2, COLOR_WHITE, COLOR_BLUE_BG);
  }
}

/* ------------------------------------------------------------------------- */
/* Init and main loop                                                        */
/* ------------------------------------------------------------------------- */
void app_init(void)
{
  lcd_init_panel();
  lcd_fill(COLOR_WHITE);
  lcd_fill_rect(0, 104, LCD_W, LCD_H - 104, COLOR_BLUE_BG);   /* lower panel  */
  lcd_fill_rect(64, 46, 192, 46, COLOR_GREEN);                /* clock banner */
  lcd_text(82, 16, "USART Clock + DHT11 Monitor", 1, COLOR_NAVY, COLOR_WHITE);

  keys_init();
  dht11_init();

  g_t_int = 0; g_t_dec = 0; g_h_int = 0; g_h_dec = 0;
  g_sensor_bad = 1;
  g_boot_ms    = HAL_GetTick();
  g_last_dht_ms = g_boot_ms;

  uart_send("BOOT SparkF407 DHT11-WEB 115200\r\n");
  lcd_refresh();
}

void app_loop(void)
{
  uint32_t now = HAL_GetTick();
  static uint32_t t_keys = 0, t_lcd = 0;

  rx_poll();

  if ((uint32_t)(now - t_keys) >= 10)
  {
    t_keys = now;
    keys_scan();
  }

  if ((uint32_t)(now - t_lcd) >= 200)
  {
    t_lcd = now;
    lcd_refresh();
  }

  /* first sample 2 s after reset, then one per second */
  if ((uint32_t)(now - g_boot_ms) >= 2000 &&
      (uint32_t)(now - g_last_dht_ms) >= 1000)
  {
    g_last_dht_ms = now;
    dht_task();
  }
}

/* TIM6 / TIM7 callbacks */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    app_tick_1s();
  }
  else if (htim->Instance == TIM7)
  {
    app_scan_digit();
  }
}
