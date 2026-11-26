<div align="center">

# 🌤️ STM32 FreeRTOS Weather Clock

**基于 STM32F407、FreeRTOS 与 ESP32 AT 固件的桌面天气时钟**

时间日期 · 室内温湿度 · 实时天气 · 自动校时 · 离线运行 · 故障恢复

![MCU](https://img.shields.io/badge/MCU-STM32F407VET6-03234B?style=flat-square&logo=stmicroelectronics&logoColor=white)
![RTOS](https://img.shields.io/badge/RTOS-FreeRTOS-2F8D46?style=flat-square&logo=freertos&logoColor=white)
![Display](https://img.shields.io/badge/Display-ST7789_240×320-5B5BD6?style=flat-square)
![Wireless](https://img.shields.io/badge/Wireless-ESP32_AT-E7352C?style=flat-square&logo=espressif&logoColor=white)
[![License](https://img.shields.io/badge/License-MIT-yellow?style=flat-square)](LICENSE)

<br>

<img src="./resources/design/%E4%B8%BB%E9%A1%B5.png" width="360" alt="天气时钟主页">

</div>

---

## 📖 项目简介 | Introduction

这是一个运行在 **STM32F407VET6** 上的联网天气时钟项目。

设备使用 ST7789 彩屏显示 RTC 时间、日期、室内温湿度和室外天气；ESP32 通过串口 AT 指令负责 WiFi、SNTP 校时与 HTTP 天气请求，AHT20 负责本地温湿度采集。

项目基于 FreeRTOS 拆分本地业务、网络通信、屏幕刷新和日志输出。即使 WiFi 或天气服务暂时不可用，本地时钟、传感器和主界面仍可正常运行，并会在后台自动重连和恢复。

---

## ✨ 功能特性 | Features

| 功能 | 说明 |
|------|------|
| 🕒 **RTC 时间显示** | 显示时、分、日期和星期，秒通过冒号闪烁表现 |
| 🌐 **SNTP 自动校时** | 联网后自动同步东八区时间，之后每天校时一次 |
| 🌡️ **室内环境采集** | AHT20 每 3 秒采集一次温度和湿度 |
| ☀️ **实时天气** | 通过心知天气 API 获取室外温度与天气代码 |
| 🎨 **天气图标映射** | 支持晴、多云、阴、雨、雪、雷雨、夜间等图标 |
| 📶 **WiFi 状态显示** | 显示当前 SSID，断网时显示 `offline` |
| 📴 **离线启动** | 不等待网络即可进入主界面，本地功能不受影响 |
| 🔄 **自动重连** | WiFi 断开后每 10 秒尝试重新连接 |
| 🧯 **故障恢复** | 连续通信失败后重新初始化 ESP32；AHT20 异常后自动重试 |
| 🧵 **并发安全日志** | 多任务日志整体入队，由独立任务通过 USART2 DMA 输出 |
| 🖥️ **单任务显示所有权** | 所有屏幕操作统一交给 UI 任务，避免并发访问 SPI |
| 🛡️ **有界等待** | UART、SPI、DMA 和网络操作均设置超时，避免永久阻塞 |

---

## 🖼️ 界面预览 | Preview

<div align="center">

<img src="./resources/design/%E6%AC%A2%E8%BF%8E%E9%A1%B5.png" width="260" alt="欢迎页">
&nbsp;&nbsp;&nbsp;
<img src="./resources/design/%E4%B8%BB%E9%A1%B5.png" width="260" alt="主页">

</div>

主界面为 240×320 竖屏布局：

- 顶部：WiFi 状态、时间、日期与星期
- 左下：AHT20 室内温度与湿度
- 右下：城市、室外温度与天气图标

---

## 🏗️ 软件架构 | Architecture

```mermaid
flowchart LR
    BOOT[上电与 HAL 初始化] --> RTOS[FreeRTOS 调度器]

    RTOS --> LOCAL[defaultTask<br/>本地业务]
    RTOS --> NET[netTask<br/>网络业务]
    RTOS --> UI[ui Task<br/>屏幕所有者]
    RTOS --> LOG[log Task<br/>日志输出]

    LOCAL --> RTC[RTC 时间]
    LOCAL --> AHT[AHT20 温湿度]
    LOCAL --> UIQ[UI 消息队列]
    UIQ --> UI
    UI --> LCD[ST7789 / SPI2 DMA]

    NET --> ESP[ESP32 AT]
    ESP --> WIFI[WiFi / SNTP / HTTP]
    WIFI --> NETQ[网络事件队列]
    NETQ --> LOCAL

    LOCAL --> LOGQ[日志队列]
    NET --> LOGQ
    LOGQ --> LOG
    LOG --> UART[USART2 DMA]
```

### 任务职责

| 任务 | 优先级 | 主要职责 |
|------|--------|----------|
| `ui` | Above Normal | 初始化 ST7789，串行执行所有绘图请求 |
| `defaultTask` | Normal | 主页面、本地 RTC、AHT20 和网络事件处理 |
| `netTask` | Below Normal | ESP32、WiFi、SNTP、HTTP 和故障恢复 |
| `log` | Idle + 1 | 消费日志队列，通过 USART2 DMA 输出 |

网络请求即使等待数秒，也只会阻塞低优先级网络任务，不会拖慢本地时间刷新和传感器采集。

---

## ⏱️ 周期与恢复策略 | Scheduling

| 项目 | 正常周期 | 失败处理 |
|------|----------|----------|
| RTC 页面刷新 | 1 秒 | 本地 RTC 持续运行 |
| AHT20 采集 | 3 秒 | 30 秒后重试，连续失败后重新初始化 |
| WiFi 状态查询 | 5 秒 | 连续 3 次失败后重启 ESP32 通信 |
| WiFi 重连 | 10 秒 | 连续 3 次失败后重新初始化 ESP32 |
| 天气更新 | 1 分钟 | 15 秒后重试 |
| SNTP 校时 | 1 天 | 10 秒后重试 |

RTC 使用备份寄存器记录初始化状态，MCU 热重启时不会重新把时间清零。

---

## 🔌 硬件组成 | Hardware

| 模块 | 型号 / 说明 |
|------|-------------|
| 主控 | STM32F407VET6，Cortex-M4，168 MHz |
| 显示屏 | ST7789，2.4 英寸，240×320，RGB565 |
| 无线模块 | ESP32，运行 ESP-AT 固件 |
| 温湿度传感器 | AHT20，I2C 地址 `0x38` |
| 调试串口 | USART2，115200，8N1 |
| 主时钟 | HSE 8 MHz，经 PLL 倍频至 168 MHz |
| RTC 时钟 | LSE 32.768 kHz，可由 VBAT 维持 |

### 引脚连接

| 功能 | STM32 引脚 | 外设 |
|------|------------|------|
| LCD RST | PB0 | GPIO |
| LCD DC | PB1 | GPIO |
| LCD CS | PB12 | GPIO |
| LCD SCK | PB13 | SPI2_SCK |
| LCD MOSI | PB15 | SPI2_MOSI |
| ESP32 TX / RX | PA9 / PA10 | USART1，115200 |
| 调试串口 TX / RX | PA2 / PA3 | USART2，115200 |
| AHT20 SCL / SDA | PB6 / PB7 | I2C1 |

---

## 📁 项目结构 | Project Structure

```text
Weather_Clock(FreeRTOS)/
├── app/                           # 应用层
│   ├── app_config.h               # WiFi、城市和天气 URL 配置
│   ├── app_secrets.example.h      # API Key 示例配置
│   ├── app_secrets.h              # 本地 API Key，不提交到仓库
│   ├── app_loop.c/.h              # 本地任务与网络任务调度
│   ├── weather.c/.h               # 心知天气响应解析
│   ├── wifi.c/.h                  # WiFi 业务封装
│   ├── ui.c/.h                    # UI 消息队列与显示任务
│   ├── page/                      # 欢迎页、主页与局部重绘
│   ├── font/                      # 中英文字库及页面图片数组
│   └── image/                     # 天气图标 RGB565 数组
├── driver/                        # 设备驱动层
│   ├── aht20/                     # 温湿度传感器驱动
│   ├── console/                   # 并发日志与 USART2 DMA
│   ├── esp_at/                    # ESP32 AT 指令驱动
│   ├── rtc/                       # RTC 日期时间封装
│   └── st7789/                    # LCD、字体和图片绘制
├── Core/                          # CubeMX 生成的初始化与中断代码
├── Drivers/                       # STM32 HAL 与 CMSIS
├── Middlewares/                   # FreeRTOS 与 CMSIS-RTOS2
├── resources/                     # 页面设计图和图标原图
├── spec/                          # 天气解析器主机端回归测试
├── MDK-ARM/                       # Keil 工程及构建输出
├── Weather_Clock.ioc              # STM32CubeMX 工程配置
└── README.md
```

---

## ⚙️ 配置项目 | Configuration

### 1. 配置 WiFi

编辑 `app/app_config.h`：

```c
#define APP_WIFI_SSID           "YOUR_WIFI_NAME"
#define APP_WIFI_PASSWORD       "YOUR_WIFI_PASSWORD"
```

### 2. 配置天气 API Key

真实 API Key 使用独立本地文件保存，不应提交到 GitHub。

```powershell
Copy-Item .\app\app_secrets.example.h .\app\app_secrets.h
```

然后编辑 `app/app_secrets.h`：

```c
#define APP_WEATHER_API_KEY     "YOUR_SENIVERSE_API_KEY"
```

`app/app_secrets.h` 已加入 `.gitignore`。API Key 可在[心知天气](https://www.seniverse.com/)申请。

### 3. 修改城市

在 `app/app_config.h` 中同时调整：

- `APP_WEATHER_CITY`：页面显示的城市名称
- `APP_WEATHER_URL` 中的 `location`：天气接口查询位置

> `app/app_config.h` 和 `app/page/page.c` 使用 UTF-8 BOM 以兼容 ARMCC 5 的中文字符串，请勿随意改变文件编码。

---

## 🚀 编译与烧录 | Build & Flash

### 开发环境

- Keil MDK 5
- ARM Compiler 5.06 update 7
- STM32CubeMX
- ST-Link

### 编译步骤

1. 打开 `MDK-ARM/Weather_Clock.uvprojx`
2. 选择 `Weather_Clock` Target
3. 确认已经创建 `app/app_secrets.h`
4. 执行 `Project → Clean Targets`
5. 执行 `Project → Rebuild all target files`
6. 使用 ST-Link 下载到开发板
7. USART2 连接串口助手，波特率设置为 `115200`

最近一次完整构建结果：

```text
Program Size: Code=38652 RO-data=153024 RW-data=256 ZI-data=41560
0 Error(s), 0 Warning(s)
```

---

## 🧪 测试 | Tests

天气解析器测试位于 `spec/weather_parser_test.c`，覆盖：

- 标准响应解析
- JSON 空白字符
- 缺少字段
- 非法、非有限及越界温度
- 越界天气代码
- 解析失败时保持旧数据不变
- 空指针输入

使用 MinGW GCC 运行：

```powershell
gcc -std=c11 -Wall -Wextra -Werror -Iapp `
    spec\weather_parser_test.c app\weather.c `
    -o spec\weather_parser_test.exe

.\spec\weather_parser_test.exe
```

预期输出：

```text
weather parser tests passed
```

项目也已完成开发板上的联网、断网重连和基本故障恢复测试。

---

## 🧰 运行日志 | Serial Log

日志通过 USART2 输出，典型内容如下：

```text
[SYS] Build date: ...
[AHT20] ready
[NET] ESP32 ready
[WIFI] connected, channel 6, RSSI -45
[SNTP] 2026-11-26 14:30:00
[WEATHER] Shaoguan, Sunny, 24.0 C
```

日志队列满时会丢弃新日志，确保调试输出不会阻塞业务任务。

---

## ❓ 常见问题 | FAQ

### 编译提示找不到 `app_secrets.h`

复制 `app/app_secrets.example.h` 为 `app/app_secrets.h`，然后填写天气 API Key。

### WiFi 断开后页面是否会卡住？

不会。页面会显示 `offline`，RTC 和 AHT20 继续工作，网络任务在后台自动重连。

### 室外温度一直显示 `--`

检查 USART2 日志：

- `[WEATHER] request failed`：ESP32、WiFi 或 HTTP 请求失败
- `[WEATHER] invalid response`：接口响应格式或配置异常
- `[WIFI] connection failed`：SSID、密码或网络环境异常

### 下载后白屏，但调试运行正常

先在 Keil 中执行 `Clean Targets`，再执行完整 `Rebuild`。同时确认 MicroLIB 设置没有被意外改变。

### RTC 每次上电都从零开始

确认 LSE 32.768 kHz 晶振和 VBAT 供电正常。首次联网后设备会通过 SNTP 重新校时。

---

## 🧩 设计说明 | Notes

- 天气解析器是面向当前心知天气响应的轻量实现，不是完整 JSON 库。
- ESP32 AT 固件需要支持 `AT+CWSTATE`、`AT+CIPSNTPCFG` 和 `AT+HTTPCLIENT`。
- 字库和 RGB565 图片数组会占用较多 Flash，但能避免运行时文件系统和图片解码开销。
- `resources/` 保存原始设计图与图片，不参与固件编译。

---

## 🤝 参与改进 | Contributing

欢迎提交 Issue 或 Pull Request，例如：

- 增加更多天气图标
- 优化 ESP32 DMA 接收
- 补充更多天气代码与图标映射
- 扩展状态机和驱动层测试
- 适配其他 STM32 或显示屏

---

## 📄 开源许可 | License

本项目基于 [MIT License](LICENSE) 开源。

---

<div align="center">

**Made with a little embedded patience.**

</div>
