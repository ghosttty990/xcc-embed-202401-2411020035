/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : 08-10_02_PWM_BreathingLED
  *                   实验四：TIM10_CH1(PF6) PWM 调光，K1(PE0) 循环切换
  *                   常亮(CCR1=800) -> 闪烁(500 ms 翻转) -> 呼吸(2 s) -> 常亮
  *
  *                   结构：EXTI 捕获候选边沿 -> TIM6 1 ms 应用节拍
  *                         -> 主循环消抖、切模式、按时间更新 CCR1
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "tim.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum
{
  KEY_IDLE = 0,   /* 等待候选边沿 */
  KEY_DEBOUNCE,   /* 连续采样确认按下 */
  KEY_LOCKED      /* 已确认按下，等待稳定释放 */
} KeyState_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* ---- 三种模式编号 ---- */
#define MODE_ALWAYS_ON   0U
#define MODE_BLINK       1U
#define MODE_BREATH      2U
#define MODE_COUNT       3U

/* ---- 时间参数，单位 ms，全部由 TIM6 的 1 ms 应用节拍计时 ---- */
#define APP_TICK_MS        1U
#define KEY_DEBOUNCE_MS    20U
#define KEY_DEBOUNCE_CNT   (KEY_DEBOUNCE_MS / APP_TICK_MS)

/* 闪烁：每 500 ms 翻转一次 -> 完整周期约 1 s */
#define BLINK_HALF_MS      500U

/* 呼吸基础 2 s 版本：每 5 ms 更新一次，步长 4，范围 0~800
 *   变亮 200 步 * 5 ms = 1 s，变暗 1 s，完整周期约 2 s
 * 任务4 的 4 s 验证版本：只把 BREATH_STEP_MS 改成 10（PWM 配置不要动）
 */
#define BREATH_STEP_MS     5U
#define BREATH_STEP        4
#define BREATH_MIN         0
#define BREATH_MAX         800

/* 固定占空比测试：置 1 时暂停三种灯效，CCR1 每 1 s 依次取 0/200/400/800 */
#define PWM_FIXED_DUTY_TEST  0
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
static volatile uint32_t app_ms    = 0U;   /* TIM6 每 1 ms 加 1 */
static volatile uint8_t  key_edge  = 0U;   /* EXTI 回调置位：有一次候选边沿 */

static uint8_t  led_mode     = MODE_ALWAYS_ON;
static uint8_t  blink_on     = 1U;
static int16_t  breath_level = 0;
static int8_t   breath_dir   = 1;
static uint32_t mode_next_ms = 0U;

static KeyState_t key_state = KEY_IDLE;
static uint8_t    key_cnt   = 0U;
static uint32_t   key_next_ms = 0U;
static uint8_t    key_pressed_event = 0U;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static uint8_t App_Take_Key_Edge(void);
static void    App_Key_Scan(void);
static void    App_Mode_Enter(uint8_t mode, uint32_t now);
static void    App_Update(void);
#if PWM_FIXED_DUTY_TEST
static void    App_FixedDuty_Test(void);
#endif
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_TIM6_Init();
  MX_TIM10_Init();
  /* USER CODE BEGIN 2 */
  /* 上电默认常亮：先装比较值，再启动 PWM，避免启动瞬间闪一下 */
  __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint32_t)BREATH_MAX);
  if (HAL_TIM_PWM_Start(&htim10, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* 启动 TIM6 更新中断，提供 1 ms 应用节拍 */
  if (HAL_TIM_Base_Start_IT(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
#if PWM_FIXED_DUTY_TEST
    App_FixedDuty_Test();
#else
    App_Update();
#endif
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  *        HSE 8 MHz -> PLL -> SYSCLK 168 MHz, HCLK 168, PCLK1 42, PCLK2 84
  *        TIM6 时钟 = 2 x PCLK1 = 84 MHz
  *        TIM10 时钟 = 2 x PCLK2 = 168 MHz
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** 配置主内部稳压器输出电压 */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** 初始化 RCC 振荡器 */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** 初始化 CPU、AHB 和 APB 总线时钟 */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/**
  * @brief 取走按键候选事件（短临界区，避免读写交错丢事件）
  */
static uint8_t App_Take_Key_Edge(void)
{
  uint32_t primask = __get_PRIMASK();
  uint8_t  edge;

  __disable_irq();
  edge    = key_edge;
  key_edge = 0U;
  __set_PRIMASK(primask);

  return edge;
}

/**
  * @brief 按键消抖状态机：候选边沿 -> 连续 20 ms 低 -> 有效按下
  *                          锁定后连续 20 ms 高 -> 允许下一次
  */
static void App_Key_Scan(void)
{
  uint32_t now = app_ms;

  switch (key_state)
  {
    case KEY_IDLE:
      if (App_Take_Key_Edge() != 0U)
      {
        key_state   = KEY_DEBOUNCE;
        key_cnt     = 0U;
        key_next_ms = now;
      }
      break;

    case KEY_DEBOUNCE:
      if ((int32_t)(now - key_next_ms) >= 0)
      {
        key_next_ms += APP_TICK_MS;

        if (HAL_GPIO_ReadPin(K1_GPIO_Port, K1_Pin) == GPIO_PIN_RESET)
        {
          key_cnt++;
          if (key_cnt >= KEY_DEBOUNCE_CNT)
          {
            key_pressed_event = 1U;
            key_state = KEY_LOCKED;
            key_cnt   = 0U;
          }
        }
        else
        {
          key_state = KEY_IDLE;   /* 抖动或短脉冲，放弃本次 */
        }
      }
      break;

    case KEY_LOCKED:
      if ((int32_t)(now - key_next_ms) >= 0)
      {
        key_next_ms += APP_TICK_MS;

        if (HAL_GPIO_ReadPin(K1_GPIO_Port, K1_Pin) == GPIO_PIN_SET)
        {
          key_cnt++;
          if (key_cnt >= KEY_DEBOUNCE_CNT)
          {
            key_state = KEY_IDLE;
            key_cnt   = 0U;
          }
        }
        else
        {
          key_cnt = 0U;           /* 仍按住：不重复切换 */
        }
      }
      break;

    default:
      key_state = KEY_IDLE;
      break;
  }
}

/**
  * @brief 进入某个模式：统一重置亮度/方向/计时基准
  */
static void App_Mode_Enter(uint8_t mode, uint32_t now)
{
  led_mode = mode;

  switch (mode)
  {
    case MODE_ALWAYS_ON:
      __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint32_t)BREATH_MAX);
      break;

    case MODE_BLINK:
      blink_on = 1U;
      __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint32_t)BREATH_MAX);
      mode_next_ms = now + BLINK_HALF_MS;
      break;

    case MODE_BREATH:
    default:
      breath_level = BREATH_MIN;
      breath_dir   = 1;
      __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint32_t)BREATH_MIN);
      mode_next_ms = now + BREATH_STEP_MS;
      break;
  }
}

/**
  * @brief 主循环业务：按键事件 + 各模式灯效
  *        非阻塞，只做标志/时间判断，保证呼吸和闪烁期间按键仍能及时响应
  */
static void App_Update(void)
{
  uint32_t now = app_ms;

  App_Key_Scan();

  if (key_pressed_event != 0U)
  {
    key_pressed_event = 0U;
    App_Mode_Enter((uint8_t)((led_mode + 1U) % MODE_COUNT), now);
  }

  switch (led_mode)
  {
    case MODE_BLINK:
      if ((int32_t)(now - mode_next_ms) >= 0)
      {
        mode_next_ms += BLINK_HALF_MS;
        blink_on = (uint8_t)(blink_on ? 0U : 1U);
        __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1,
                              blink_on ? (uint32_t)BREATH_MAX : 0U);
      }
      break;

    case MODE_BREATH:
      if ((int32_t)(now - mode_next_ms) >= 0)
      {
        mode_next_ms += BREATH_STEP_MS;

        breath_level = (int16_t)(breath_level + (int16_t)breath_dir * BREATH_STEP);
        if (breath_level >= BREATH_MAX)
        {
          breath_level = BREATH_MAX;
          breath_dir   = -1;
        }
        else if (breath_level <= BREATH_MIN)
        {
          breath_level = BREATH_MIN;
          breath_dir   = 1;
        }
        __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, (uint32_t)breath_level);
      }
      break;

    case MODE_ALWAYS_ON:
    default:
      break;
  }
}

#if PWM_FIXED_DUTY_TEST
/**
  * @brief 固定占空比测试：CCR1 = 0 -> 200 -> 400 -> 800 循环，每档 1 s
  */
static void App_FixedDuty_Test(void)
{
  static const uint32_t duty_table[] = {0U, 200U, 400U, 800U};
  static uint8_t  idx     = 0U;
  static uint32_t next_ms = 0U;

  if ((int32_t)(app_ms - next_ms) >= 0)
  {
    next_ms += 1000U;
    __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, duty_table[idx]);
    idx = (uint8_t)((idx + 1U) % (sizeof(duty_table) / sizeof(duty_table[0])));
  }
}
#endif

/**
  * @brief EXTI 回调：只记录候选边沿（消抖与业务在主循环）
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == K1_Pin)
  {
    key_edge = 1U;
  }
}

/**
  * @brief TIM 周期回调：TIM6 更新中断 -> 1 ms 应用节拍
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    app_ms++;
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  (void)file;
  (void)line;
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
