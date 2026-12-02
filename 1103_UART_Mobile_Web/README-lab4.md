# 实验四 · 环境监测（DHT11 + 网页）

工程路径：`D:\STM32Labs\Spark_DHT11_Web`（由 `Downloads\ILI9341` 复制而来，原工程未改动）

---

## 一、怎么跑起来

### 1. 固件（已经烧进板子）

Keil 打开 `MDK-ARM\ILI9341.uvprojx` → Build（0 error / 0 warning）→ Download。

命令行烧录（本机验证过）：

```powershell
Start-Process "C:\keil\core\UV4\UV4.exe" -ArgumentList '-f','ILI9341.uvprojx','-j0','-o','flash.log' -Wait
```

### 2. 上位机

双击 `host\start-host.bat`，或：

```powershell
cd D:\STM32Labs\Spark_DHT11_Web\host
python app.py --port COM7 --http 8765
```

电脑浏览器打开 <http://127.0.0.1:8765>；手机连同一 Wi-Fi 后打开 `http://电脑IP:8765`
（脚本启动时会把可用 IP 打印出来）。

> 上位机只用 Python 标准库（直接调 Win32 API 读串口），**不需要安装 pyserial**。

---

## 二、代码结构

| 文件 | 作用 |
| --- | --- |
| `Core/Src/app.c` | 软件时钟、数码管 1 kHz 扫描、按键调时、LCD 页面、文本协议收发、DHT11 采样调度 |
| `Core/Src/dht11.c` | PC13 单总线驱动，DWT 周期计数器做 µs 级延时 |
| `Core/Src/usart.c` | USART1 115200 8N1，中断接收 256 字节环形缓冲，`uart_sendf()` |
| `Core/Src/tim.c` | TIM6 1 Hz（时基）、TIM7 1 kHz（数码管位扫描） |
| `Core/Src/main.c` | HAL 初始化 → 各外设 → `app_init()` / `app_loop()` |
| `host/app.py` | 串口 → 缓存 → HTTP 服务（8765），`/api/state`、`/api/calibrate` |
| `host/web/index.html` | 网页（深色，大字温湿度 + 双曲线趋势 + 校时按钮） |

时钟：HSE 8 MHz → SYSCLK 168 MHz，APB1 定时器 84 MHz
（TIM6：PSC 8399 / ARR 9999 = 1 Hz；TIM7：PSC 83 / ARR 999 = 1 kHz）

| 引脚 | 用途 |
| --- | --- |
| PA9 / PA10 | USART1 TX / RX → 板载 USB 串口 |
| PC13 | DHT11 数据线（代码里切换输出/输入） |
| PE0 / PE1 / PE2 | 时 / 分 / 秒 调整（低有效，内部上拉） |
| FSMC NE3 | 6 位数码管（bit_sel<<8 \| 段码） |
| FSMC NE4 | ILI9341（A6 选命令/数据） |

---

## 三、串口协议

上行（开发板 → 电脑，`\r\n` 结尾）

```
BOOT SparkF407 DHT11-WEB 115200
ENV 2025-12-01 14:49:20 T=20.7C H=59.0%
ERR DHT11 TIMEOUT            # 采样失败，旧值保留，只在上电/故障翻转时报一次
ACK TIME OK 2026-12-01 14:49:19
ACK TIME NG BAD_FIELD        # 日期时间非法（如 2 月 30 日、25 点）
```

下行（电脑 → 开发板，7 字节，无帧头）

```
[年-2000, 月, 日, 时, 分, 秒, xor(前 6 字节)]
```

发送前用 `0xFF 0xFF 0xFF` 填充，帮助接收端恢复组包边界（开发板空闲时会丢弃 0xFF）。

---

## 四、验收点对照

| 编号 | 现象 |
| --- | --- |
| T1 | LCD 显示日期时间、温湿度，数码管走秒，PE0/1/2 可调时 |
| T2 | 串口助手（COM7 115200）每秒一行 `ENV ...` |
| T3 | 本机浏览器 `127.0.0.1:8765` 显示大数字与曲线 |
| T4 | 手机访问 `电脑IP:8765` |
| T5 | 点「使用上位机时间校准开发板」，数码管/LCD 与电脑一致，页面出现「开发板已确认校时成功：…」 |
| T6 | 非法时间被拒：`ACK TIME NG BAD_FIELD`，板子时间不变 |
| T7 | 拔掉 DHT11 数据线 → 保留旧读数，页面显示采集异常 |
| T8 | 关掉串口（拔 USB）> 7 秒 → 页面提示「数据超过 7 秒未更新」 |
| T9 | 重新插上 USB → 上位机 2 秒内自动重连，恢复刷新 |
| T10 | 关掉上位机窗口 → 网页无法访问（服务已停止） |

---

## 五、说明

- 没有 RTC：复位后回到 `2025-12-01 00:00:00`，不跨日断电保持（与实验要求一致）。
- 历史样本只在内存里，最多 180 条，不落盘。
- 页面每秒取一次缓存，不会重复打开串口、不会重复采样。
- `.ioc` 已按代码补齐 USART1 / TIM6 / TIM7 / PC13 / PE0-2（未用 CubeMX 重新生成，代码是自己的）。
