<h1 align="center">ESP32-2432S028 气动称量器</h1>

<p align="center">
  <img src="https://img.shields.io/badge/Board-ESP32--2432S028R%20(CYD)-0E766A?style=flat-square" alt="ESP32-2432S028R (CYD)">
  <img src="https://img.shields.io/badge/Display-ILI9341%20320x240-145C82?style=flat-square" alt="ILI9341 320x240">
  <img src="https://img.shields.io/badge/Sensor-HX711%20200g-263B74?style=flat-square" alt="HX711 200g">
  <img src="https://img.shields.io/badge/Accuracy-0.03%25%20FS-F7D06A?style=flat-square" alt="0.03% FS">
  <img src="https://img.shields.io/badge/UI-TFT__eSPI-0E766A?style=flat-square" alt="TFT_eSPI">
  <img src="https://img.shields.io/badge/OTA-WiFi-145C82?style=flat-square" alt="WiFi OTA">
  <img src="https://img.shields.io/badge/Version-v0.20.0-263B74?style=flat-square" alt="v0.20.0">
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b>
</p>

<p align="center">
  基于 ESP32-2432S028（CYD，2.8 寸 320×240 电阻触摸屏）的气动点胶称量控制器：HX711 闭环称重 + 光耦隔离脚踏控制 + WiFi OTA / 遥测，支持校准、预设、统计、称量记录（含 FEED 流量）与 AUTO 自动循环。
</p>

<p align="center">
  <a href="docs/开发日志.md">开发日志</a>
  |
  <a href="hx711_cyd_wiring_diagram.html">接线图</a>
  |
  <a href="docs/点胶控制接线方案.md">点胶接线方案</a>
  |
  <a href="docs/测试分析报告_2026-12-18.md">测试分析报告</a>
  |
  <a href="https://github.com/CDragon123-code/esp32-pneumatic-scale/releases/latest">下载固件</a>
  |
  <a href="#快速开始">快速开始</a>
</p>

<p align="center">
  <img src="docs/images/main_menu.png" alt="ESP32 气动称量器主菜单" width="480">
</p>

## 为什么做这个项目

气动点胶机的出胶量受气压、胶水黏度、管路余压影响，单靠时间控制很难稳定。本项目把「称重传感器 + 点胶机脚踏信号」做成一个闭环控制器：

1. 在触摸屏上选择目标重量（或直接调整参数）。
2. 按下 START，ESP32 通过 PC817C 光耦模拟踩下点胶机脚踏，开始出胶。
3. HX711 实时读取电子秤重量，接近目标自动从粗加切到精加，达到目标后进入稳定判定并松开脚踏。
4. 断开瞬间与断开 5 s 后的重量都会记录到 LittleFS，方便事后复盘提前关断补偿与余胶影响。

## Preview 界面预览

| 主菜单 | 称重 / 点胶 | 预设重量 |
| --- | --- | --- |
| <img src="docs/images/main_menu.png" width="240"> | <img src="docs/images/weigh.png" width="240"> | <img src="docs/images/presets.png" width="240"> |
| 四卡片主菜单 + 时间 / 温度 / 电量状态栏 | 实时重量、进度条、START / STOP、TARE、AUTO ON / OFF | 6 个自定义预设重量（1~200 g） |

| 校准 | 设置（二级菜单） | 参数调整 |
| --- | --- | --- |
| <img src="docs/images/calib.png" width="240"> | <img src="docs/images/settings.png" width="240"> | <img src="docs/images/parameters.png" width="240"> |
| ZERO / SPAN / AUTO / CLEAR，实时差值提示 | PARAMETERS / STATS / SENSOR / SYSTEM / WIFI | TGT / TOL / FINE / SETTLE（正=延时断开，负=提前关断） |

| 统计 | 传感器诊断 | 系统信息 |
| --- | --- | --- |
| <img src="docs/images/stats.png" width="240"> | <img src="docs/images/sensor.png" width="240"> | <img src="docs/images/system.png" width="240"> |
| 批次总数、合格 / 超差、均值、合格率 | 原始值、滤波值、噪声峰峰值、稳定状态 | 固件版本、板卡、空闲堆、TOUCH / HX711 状态 |

| 称量记录 | WiFi 设置 |
| --- | --- |
| <img src="docs/images/datalog.png" width="240"> | <img src="docs/images/wifi.png" width="240"> |
| 断开瞬间重量 / 断开 5 s 后最终重量 / 差值 / 平均流量（AVG g/s） | 扫描 / 手动输入 SSID + 密码 / 忘记网络 |

> 界面截图采集自 v0.18.0 / v0.19.1；v0.20.0 起 WEIGH 页新增 AUTO ON / OFF 按钮、PARAMETERS 页 SETTLE 显示带符号数值，最新界面以设备为准。`system.png`、`wifi.png` 中的本机 IP / MAC / 附近 WiFi 名称已打码。

## Features 功能

- **闭环称重控制**：HX711 量程 200 g，目标精度 0.03% FS（≈0.06 g）；5 点中值 + 8 点滑动平均（0.8 s 主值）+ 快速 EMA + 40 点慢速均值 + 200 点深度均值，带稳定判定、蠕变判据、零点跟踪与显示回差。
- **点胶状态机**：`COARSE → FINE → SETTLE → DONE / OVER`，支持手动 STOP、去皮 TARE、200 g 过载保护、未标定禁止启动、连续出胶 60 s 超时保护。`SETTLE ms` 支持有符号设置（-3000 ~ +3000 ms，步进 100）：正值达标后延时断开，负值按当前流量预测提前关断（`提前量 = max(rate, 0) × |SETTLE| / 1000`）。
- **AUTO 自动循环**：WEIGH 页开启 `AUTO ON` 后，放瓶 → 运行时自动去皮 → 归零稳定后自动启动灌装 → DONE/OVER 后等待取瓶（提前取走时用取下前慢速值兜底）→ 空载运行时归零 → 等待下一瓶。手动 START/STOP、TARE、离开 WEIGH 页、超时或传感器丢失会自动退出 AUTO。
- **校准**：ZERO 空载零点、SPAN 已知砝码标定（负差值保护）、AUTO 自动校准（等待蠕变收敛后 15 s 平均采样）。
- **预设与参数**：6 个可编辑预设重量，参数 TGT / TOL / FINE / SETTLE（-3000 ~ +3000 ms）直接在屏幕调整并保存到 NVS。
- **多页面触摸 UI**：TFT_eSPI + 8 位 sprite 整帧渲染（320×240，20 fps），XPT2046 电阻触摸，支持屏幕数字键盘与文本键盘。
- **称量记录**：LittleFS 环形文件保存最近 1024 条记录（目标、断开值、最终值、差值、出胶时长、结果、FEED 平均 / 峰值流量 g/s），DATA LOG 支持滑动 / 翻页 / 清空，页面显示平均流量列（`AVG g/s`）。
- **WiFi / OTA**：屏幕扫描或手动输入 WiFi 凭据（存 NVS），连上后启用 ArduinoOTA 与 SNTP 时间同步。
- **TCP 8888 遥测**：待机 1 Hz、出胶阶段 10 Hz 推送 `[SCALE]` 行（v0.20.0 起末尾附带 `auto` 状态字段）；发送 `LOGCSV` 可按从旧到新导出全部称量记录 CSV。
- **响应优化**：触摸按下瞬间执行动作；断开记录改为「先刷屏、后落盘」，STOP 后界面约 0.1 s 回到 START 状态。

## 开发板与硬件接线

### 接线框架图

<p align="center">
  <img src="docs/images/wiring_framework_zh.svg" alt="接线框架图：ESP32-2432S028 + HX711 + PC817C 光耦 + 点胶机" width="920">
</p>

调整后的当前接线要点：

- **称重链路**：HX711 `VCC` → 3.3 V、`GND` → GND、`SCK` → GPIO27、`DT` → GPIO35（输入专用脚）；称重传感器 E+ / E- / A+ / A- → HX711 通道 A。
- **点胶输出**：GPIO22（高电平导通）→ PC817C `IN (+)`，ESP32 `GND` → `GND_IN (−)`；输出侧 `OUT` → 点胶机脚踏 5V 信号、`GND` → 脚踏 0V，`VCC` 悬空不接；**ESP32 的 GND 与点胶机 GND 严禁相连**。
- **板载部分**：ILI9341 屏幕（HSPI）、XPT2046 触摸（VSPI）与背光 GPIO21 均集成在开发板上，无需外部接线。
- **接线调整说明**：HX711 的 `DT` 已由原 GPIO22 改插到 GPIO35（输入专用），GPIO22 改作点胶输出。

> 更详细的逐针脚接线图见 [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html)。

### ESP32-2432S028（CYD）开发板

ESP32-2432S028 是一块集成 2.8 寸 240×320 电阻触摸 TFT 的 ESP32 开发板（俗称 CYD）。板载资源与参数（参考 [DFRobot 社区开发板资料](https://mc.dfrobot.com.cn/article-315250.html)，并结合本项目实机核对）：

| 项目 | 参数 |
| --- | --- |
| 主控 | ESP32-WROOM-32 / ESP32-D0WD-V3，双核 240 MHz，集成 WiFi + 蓝牙 |
| 存储 | 520 KB SRAM、448 KB ROM、4 MB Flash（本机无 PSRAM） |
| 显示 | 2.8 寸 240×320 TFT 液晶（ILI9341），本固件横屏使用为 320×240 |
| 触摸 | 电阻式触摸（XPT2046） |
| 板载外设 | 背光控制（IO21）、扬声器功放驱动（IO26）、光敏电路（IO34）、RGB LED（IO17 / IO4 / IO16）、TF 卡槽（IO5 / IO23 / IO18 / IO19） |
| 接口 | Type-C + Micro USB、BOOT / RST 按键、2 组 4P 1.25 mm 扩展 IO 接口 |

<p align="center">
  <img src="docs/images/board_esp32-2432s028_pinout.png" alt="ESP32-2432S028 开发板引脚与板载资源图" width="640">
</p>

> 不同批次 CYD 的引脚丝印 / 标注可能略有差异，本项目实际使用的引脚以 [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html) 与下方引脚分配表为准（例如 IO21 在本机实测为背光脚，IO22 / IO27 用作点胶输出与 HX711 时钟）。

### 实物参考

| 正面（上电运行主菜单） | 背面（ESP32-2432S028R 主板） |
| --- | --- |
| <img src="docs/images/board_front.jpg" width="260"> | <img src="docs/images/board_back.jpg" width="260"> |
| ESP32-2432S028 + HX711 模块 + 称重传感器 + 光耦隔离模块 | 主板背面丝印 `ESP32-2432S028R`，ESP32-WROOM-32 模组与 Type-C / Micro USB 接口 |

### HX711 称重模块

| 模块参数与引脚说明 | 传感器与 HX711 接线示意 |
| --- | --- |
| <img src="docs/images/hx711_features.png" width="360"> | <img src="docs/images/hx711_wiring.png" width="360"> |
| 工作电压 2.6~5.5 V DC，可选 10 Hz / 80 Hz 输出速率，抑制 50/60 Hz 工频干扰 | 称重传感器 → HX711 模块 → MCU，本项目使用通道 A（E+ / E- / A+ / A-） |

> 注意：HX711 通用供电范围为 2.6~5.5 V，接线示意图中可能出现 5 V 标注；**本项目 HX711 的 VCC 接 3.3 V**（避免 DOUT 输出 5 V 电平导致 ESP32 无法识别），本固件按 10 Hz 数据速率使用。传感器线色请以实物为准，常见对应关系为红 E+ / 黑 E- / 白 A- / 绿 A+。

### 引脚分配

| 模块 | 型号 / 连接 |
| --- | --- |
| 主控板 | ESP32-2432S028R（CYD），ESP32-D0WD-V3，4 MB Flash，240 MHz |
| 屏幕 | ILI9341 240×320（横屏 320×240），HSPI 40 MHz：MOSI 13 / SCLK 14 / CS 15 / DC 2 / BL 21，RST 接 EN |
| 触摸 | XPT2046 电阻触摸（VSPI）：CLK 25 / MISO 39 / MOSI 32 / CS 33 / IRQ 36 |
| 称重 | HX711：DT GPIO35 / SCK GPIO27，VCC 接 **3.3 V**（禁止 5 V），量程 200 g、精度 0.03% FS |
| 点胶输出 | GPIO22 → PC817C 光耦隔离模块 → 点胶机脚踏接口（高电平导通；ESP32 GND 与点胶机 GND 不共地） |
| 背光 | GPIO21（拉低熄灭，必须保留） |

更详细的接线说明见 [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html) 与 [点胶控制接线方案.md](docs/点胶控制接线方案.md)。

## 快速开始

### 预编译固件

前往 [Releases](https://github.com/CDragon123-code/esp32-pneumatic-scale/releases/latest) 下载 `pneumatic_scale_cyd_v0.20.0.bin`（应用固件）：

- **已有 OTA 固件**：在设备上连好 WiFi，用 `espota.py` 推送（见下文 OTA 升级）。
- **首次 USB 烧录**：CYD 无自动下载电路，需手动进入下载模式：按住 BOOT → 点 RST → 松开 BOOT，再用 `esptool --before no_reset` 写入（bootloader `0x1000` / partitions `0x8000` / boot_app0 `0xe000` / app `0x10000`）。

### 从源码编译

依赖环境：

- arduino-cli 1.6.0，ESP32 内核 `esp32:esp32` 2.0.17
- `TFT_eSPI` 2.5.43（`User_Setup_Select.h` 中选择 `User_Setups/Setup_CYD_2432S028.h`）
- `XPT2046_Touchscreen` 1.4

```powershell
$cli = "$env:USERPROFILE\.local\bin\arduino-cli.exe"
$fqbn = "esp32:esp32:esp32:FlashMode=dio,FlashFreq=80,CPUFreq=240,PartitionScheme=default,UploadSpeed=921600"
& $cli compile --fqbn $fqbn --output-dir build firmware\pneumatic_scale_cyd
```

当前版本编译占用：Flash 932,033 字节（71%），静态 RAM 53,752 字节（16%）。

### OTA 无线升级

设备连上 WiFi 后（WIFI 页可见本机 IP），ArduinoOTA 默认：

| 项目 | 默认值 |
| --- | --- |
| 主机名 | `pneumatic-scale` |
| 端口 | `3232` |
| 密码 | `scale1234`（见 `firmware/pneumatic_scale_cyd/wifi_config.h`，建议自行修改） |

```powershell
python "$env:LOCALAPPDATA\Arduino15\packages\esp32\hardware\esp32\2.0.17\tools\espota.py" `
  -i <设备IP> -p 3232 -a scale1234 -f build\pneumatic_scale_cyd.ino.bin
```

### 遥测与记录导出

连接设备 TCP `8888` 可持续接收 `[SCALE]` 称重遥测行；向同一连接发送 `LOGCSV` 会从旧到新输出全部称量记录 CSV（以 `[CSVEND] n` 结束）。

## 仓库结构

```text
firmware/
  pneumatic_scale_cyd/      # 主固件：ESP32-2432S028R (CYD)，当前 v0.20.0
  pneumatic_scale/          # 早期 T-Display 1.14" 版本（冻结在 v0.1.1）
  tft_display_test/         # 点屏测试固件
docs/
  开发日志.md               # 完整开发记录 / 版本历史 / 实测数据台账
  点胶控制接线方案.md       # 点胶机脚踏接口与光耦方案对比
  测试分析报告_2026-12-18.md # 灌装精度测试分析（16 条记录、8G/10G 针管）
  images/                   # 界面截图（脱敏）、接线框架图（中/英）、开发板引脚图、实物图、HX711 资料图
hx711_cyd_wiring_diagram.html  # HX711 + 点胶光耦接线图
README.md                     # English README
README.zh-CN.md               # 简体中文 README
qrcode.jpg                    # 作者二维码
.gitignore
```

> 大型硬件 / 机械文件（STL、CAD、数据表 PDF）与编译产物不包含在本仓库中。

## 隐私与安全

- WiFi 凭据不写死在代码里：通过屏幕 WIFI 页输入并保存在设备 NVS（命名空间 `wifi`）。
- OTA 默认密码在 `firmware/pneumatic_scale_cyd/wifi_config.h` 中公开，部署到实际环境前请修改。
- 公开的界面截图中，本机 IP、MAC 与附近 WiFi 名称已打码；[开发日志](docs/开发日志.md) 保留了开发调试时的内网 IP / MAC 记录仅用于追溯，请勿将其用于生产环境配置。

## 状态

- 当前版本：**v0.20.0**（见 [Releases](https://github.com/CDragon123-code/esp32-pneumatic-scale/releases)），完整版本历史与实测数据见 [docs/开发日志.md](docs/开发日志.md)；灌装精度测试与改进方向见 [docs/测试分析报告_2026-12-18.md](docs/测试分析报告_2026-12-18.md)。
- 已完成实机验证：HX711 标定与稳定性复测、点胶闭环启停、手动 STOP 响应、LittleFS 称量记录（含 FEED 平均 / 峰值流量）、WiFi 连接 / OTA 升级 / TCP 遥测。v0.20.0 AUTO 自动循环已通过编译并 OTA 上线（遥测带 `auto` 字段），自动放瓶 / 取瓶完整流程待实机确认。
- 使用提示：200 g / 0.03% FS 建议使用 ≥50 g 砝码标定；放上砝码后等待 1~2 分钟蠕变稳定再做 SPAN；断开后保持负载 ≥6 s 以便记录最终稳定重量。

---

## About the Author

<p align="center">
  <img src="qrcode.jpg" alt="AICDragon" width="200">
</p>

<p align="center"><b>🐉 AICDragon</b> — AI Tools & Real-World Practice</p>
<p align="center">Open-source AI agent automation · local LLM · hands-on guides</p>
<p align="center">Weekly deep-dives on AI in action. Find me as <b>AICDragon</b> across all platforms.</p>
