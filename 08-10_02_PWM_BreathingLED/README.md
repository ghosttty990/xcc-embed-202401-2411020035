# 08-10_02_PWM_BreathingLED（实验四：PWM 呼吸灯）

STM32F407ZET6 + Keil MDK（HAL 库）。工程已按实验四要求完成 **常亮 / 闪烁 / 呼吸** 三种模式，
K1 按键循环切换：`常亮 → 闪烁 → 呼吸 → 常亮`。

## 1. 工程结构

```
08-10_02_PWM_BreathingLED/
├── 08-10_02_PWM_BreathingLED.ioc   # CubeMX 配置（引脚/时钟/定时器/PWM）
├── Core/
│   ├── Inc/  main.h gpio.h tim.h stm32f4xx_hal_conf.h stm32f4xx_it.h
│   └── Src/  main.c gpio.c tim.c stm32f4xx_hal_msp.c stm32f4xx_it.c system_stm32f4xx.c
├── Drivers/                        # STM32F4 HAL 库 + CMSIS
└── MDK-ARM/
    ├── 08-10_02_PWM_BreathingLED.uvprojx   # Keil 工程（双击打开）
    ├── 08-10_02_PWM_BreathingLED.uvoptx    # 调试器已选 CMSIS-DAP
    └── startup_stm32f407xx.s
```

## 2. 硬件连接（课程板）

| 信号 | 引脚 | 配置 |
| --- | --- | --- |
| K1 按键 | PE0 | 上拉输入，下降沿 EXTI0；按下为低电平 |
| L7 LED | PF6 | TIM10_CH1 复用（AF3）输出 PWM，低电平点亮 |
| 下载调试 | SWD | 板载 CMSIS-DAP，Keil 已选 CMSIS-DAP Debugger |

## 3. 关键配置与计算

| 项目 | 配置 | 计算 |
| --- | --- | --- |
| 时钟 | HSE 8 MHz → PLL（M=4, N=168, P=2） | SYSCLK = 168 MHz，HCLK=168 MHz，PCLK1=42 MHz，PCLK2=84 MHz |
| TIM6 | 输入 84 MHz，PSC=83，ARR=999 | T = (83+1)×(999+1)/84 MHz = 1 ms（1 ms 应用节拍） |
| TIM10 | 输入 168 MHz，PSC=20，ARR=799 | PWM 频率 = 168 MHz / [(20+1)×(799+1)] = **10 kHz** |
| PWM 有效占空比 | 低电平有效，CCR1/800 | CCR1=0/200/400/800 → 0%/25%/50%/100% |

三种模式：

| 模式 | 行为 | 参数 |
| --- | --- | --- |
| 0 常亮 | CCR1 = 800 | 上电默认 |
| 1 闪烁 | 每 500 ms 在 CCR1=0 与 800 之间切换 | 完整周期约 1 s |
| 2 呼吸 | 每 5 ms 更新 CCR1，步长 4，范围 0~800 | 完整周期约 2 s |

## 4. 任务 4：4 s 呼吸版本

打开 `Core/Src/main.c`，把 `#define BREATH_STEP_MS  5U` 改为 `10U`（PWM 频率和 CCR1 范围都不动），
重新编译下载即可。变亮、变暗各约 2 s，完整周期约 4 s。

## 5. 任务 1：固定占空比测试

`main.c` 中把 `#define PWM_FIXED_DUTY_TEST 0` 改为 `1`，重新编译下载。
程序会停止三种灯效，每 1 s 依次把 CCR1 设为 0 → 200 → 400 → 800，可观察熄灭、两档中间亮度、持续点亮。
测试完改回 `0` 恢复综合程序。

## 6. 编译与下载

1. 双击 `MDK-ARM/08-10_02_PWM_BreathingLED.uvprojx` 打开 Keil；
2. 确认 Target 器件为 **STM32F407ZETx**（Keil 需已安装 `Keil.STM32F4xx_DFP` 包）；
3. 按 F7 编译（0 Error），按 F8 下载；
4. 下载前在 Options → Debug 中选择 **CMSIS-DAP Debugger**，接口 SWD（工程已配置好）。

编译输出在 `MDK-ARM/08-10_02_PWM_BreathingLED/` 下，已同时生成 `.hex` 可直接烧录。

## 7. 程序职责（对应实验要求）

| 部分 | 职责 |
| --- | --- |
| EXTI0 中断及 `HAL_GPIO_EXTI_Callback` | 捕获 PE0 候选边沿，仅置 `key_edge` 标志 |
| TIM6 周期回调 `HAL_TIM_PeriodElapsedCallback` | `app_ms++`，提供 1 ms 应用节拍 |
| 主循环 `App_Update` | 取事件、20 ms 消抖、切换模式、按时间条件更新 CCR1 |
| TIM10 硬件 | 按 PSC/ARR 参数持续输出 10 kHz PWM |

按键消抖状态机：`KEY_IDLE`（等候选边沿）→ `KEY_DEBOUNCE`（连续 20 次低电平确认按下，异常即放弃）
→ 确认后切一次模式并进入 `KEY_LOCKED`（按住不重复切换）→ 连续 20 次高电平确认释放 → 回到 `KEY_IDLE`。
事件标志用短临界区（保存 PRIMASK → 关中断 → 取走并清零 → 恢复）交接，回调里没有阻塞延时。
