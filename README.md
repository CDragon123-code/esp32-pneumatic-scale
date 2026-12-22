<h1 align="center">ESP32-2432S028 Pneumatic Scale</h1>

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
  <b>English</b> | <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  A touchscreen pneumatic glue-dispensing weighing controller built on ESP32-2432S028 (CYD, 2.8" 320×240 resistive touch LCD): HX711 closed-loop weighing, optocoupler-isolated pedal control, WiFi OTA / telemetry, with calibration, presets, stats, batch logs (including FEED flow rate) and an AUTO bottle cycle.
</p>

<p align="center">
  <a href="docs/开发日志.md">Development log</a>
  |
  <a href="hx711_cyd_wiring_diagram.html">Wiring diagram</a>
  |
  <a href="docs/点胶控制接线方案.md">Dispense wiring notes</a>
  |
  <a href="docs/测试分析报告_2026-12-18.md">Test report</a>
  |
  <a href="https://github.com/CDragon123-code/esp32-pneumatic-scale/releases/latest">Download firmware</a>
  |
  <a href="#quick-start">Quick start</a>
</p>

<p align="center">
  <img src="docs/images/main_menu.png" alt="ESP32-2432S028 pneumatic scale main menu" width="480">
</p>

## Why This Project

The output of a pneumatic glue dispenser depends on air pressure, glue viscosity and residual line pressure, so open-loop time control is hard to keep consistent. This project turns a load cell and the dispenser's pedal input into a closed-loop controller:

1. Select a target weight on the touchscreen (or tune the parameters directly).
2. Press START: the ESP32 drives the dispenser pedal through a PC817C optocoupler to start dispensing.
3. The HX711 reads the scale in real time; the controller switches from coarse to fine feed as the weight approaches the target, then enters settle detection and releases the pedal once the target is reached.
4. Both the weight at cut-off and the weight 5 s after cut-off are stored in LittleFS, making it easy to review early cut-off compensation and residual glue effects.

## Preview

| Main Menu | Weigh / Dispense | Preset Weights |
| --- | --- | --- |
| <img src="docs/images/main_menu.png" width="240"> | <img src="docs/images/weigh.png" width="240"> | <img src="docs/images/presets.png" width="240"> |
| Four-card main menu + time / temperature / battery bar | Live weight, progress bar, START / STOP, TARE, AUTO ON / OFF | 6 editable preset weights (1–200 g) |

| Calibration | Settings (sub-menu) | Parameters |
| --- | --- | --- |
| <img src="docs/images/calib.png" width="240"> | <img src="docs/images/settings.png" width="240"> | <img src="docs/images/parameters.png" width="240"> |
| ZERO / SPAN / AUTO / CLEAR with live difference hints | PARAMETERS / STATS / SENSOR / SYSTEM / WIFI | TGT / TOL / FINE / SETTLE (signed: positive delay, negative early cut-off) |

| Stats | Sensor Diagnostics | System Info |
| --- | --- | --- |
| <img src="docs/images/stats.png" width="240"> | <img src="docs/images/sensor.png" width="240"> | <img src="docs/images/system.png" width="240"> |
| Batch count, pass / over, average weight, pass rate | Raw & filtered values, peak-to-peak noise, stable state | Firmware version, board, free heap, TOUCH / HX711 status |

| Data Log | WiFi Settings |
| --- | --- |
| <img src="docs/images/datalog.png" width="240"> | <img src="docs/images/wifi.png" width="240"> |
| Cut-off weight / final weight after 5 s / difference / average flow (AVG g/s) | Scan / manual SSID + password / forget network |

> Screenshots were captured from the v0.18.0 / v0.19.1 UI; since v0.20.0 the WEIGH page adds the AUTO ON/OFF button and PARAMETERS shows signed SETTLE ms — refer to the device UI for the latest layout. Local IP, MAC and nearby WiFi names in `system.png` and `wifi.png` have been masked.

## Features

- **Closed-loop weighing**: HX711 with 200 g capacity and 0.03% FS (≈0.06 g) target accuracy; 5-point median + 8-point moving average (0.8 s primary) + fast EMA + 40-point slow average + 200-point deep average, with stability detection, creep criterion, zero tracking and display hysteresis.
- **Dispensing state machine**: `COARSE → FINE → SETTLE → DONE / OVER`, supporting manual STOP, tare, 200 g overload protection, start lock when uncalibrated, and a 60 s continuous-dispense timeout. `SETTLE ms` is signed (-3000 ~ +3000 ms, step 100): positive delays cut-off after reaching target, negative predicts an early cut-off from current flow (`margin = max(rate, 0) × |SETTLE| / 1000`).
- **AUTO bottle cycle**: enable `AUTO ON` on the WEIGH page → place a bottle → runtime auto-tare → wait for zero settle → auto start filling → after DONE/OVER wait for bottle removal (falls back to the last slow weight if removed early) → runtime zero → wait for the next bottle. Manual START/STOP, TARE, leaving WEIGH, timeout or sensor loss exits AUTO.
- **Calibration**: ZERO at no load, SPAN with a known weight (negative-delta guard), AUTO auto-calibration (waits for creep convergence, then averages 15 s).
- **Presets & parameters**: 6 editable preset weights; TGT / TOL / FINE / SETTLE (-3000 ~ +3000 ms) adjustable on screen and stored in NVS.
- **Multi-page touch UI**: TFT_eSPI full-frame rendering via an 8-bit sprite (320×240, 20 fps), XPT2046 resistive touch, on-screen numeric and text keyboards.
- **Batch logs**: LittleFS ring file keeps the latest 1024 records (target, cut-off weight, final weight, difference, dispense time, result, average / peak FEED flow in g/s); DATA LOG supports swipe / paging / clear and shows the average flow column (`AVG g/s`).
- **WiFi / OTA**: scan or manually enter WiFi credentials on screen (stored in NVS); ArduinoOTA and SNTP time sync are enabled once connected.
- **TCP 8888 telemetry**: `[SCALE]` lines at 1 Hz idle and 10 Hz while dispensing (v0.20.0 appends an `auto` state field); send `LOGCSV` to export all batch records as CSV in oldest-to-newest order.
- **Responsive feedback**: touch actions execute on press; cut-off records are written to flash after the screen refresh, so the UI returns to START about 0.1 s after STOP.

## Board & Hardware Wiring

### Wiring Framework

<p align="center">
  <img src="docs/images/wiring_framework_en.svg" alt="Wiring framework: ESP32-2432S028 + HX711 + PC817C optocoupler + glue dispenser" width="920">
</p>

Current adjusted wiring at a glance:

- **Weighing**: HX711 `VCC` → 3.3 V, `GND` → GND, `SCK` → GPIO27, `DT` → GPIO35 (input-only); load cell E+ / E- / A+ / A- → HX711 channel A.
- **Dispense output**: GPIO22 (active high) → PC817C `IN (+)`, ESP32 `GND` → `GND_IN (−)`; output side `OUT` → dispenser pedal 5 V signal, `GND` → pedal 0 V, `VCC` left unconnected. **ESP32 GND and dispenser GND must never be tied together.**
- **Onboard**: ILI9341 display (HSPI), XPT2046 touch (VSPI) and backlight GPIO21 are built into the board — no external wiring needed.
- **Wiring adjustment**: HX711 `DT` was moved from GPIO22 to GPIO35 (input-only), and GPIO22 now drives the dispense optocoupler.

> Detailed pin-by-pin diagrams (HX711 and PC817C) are available in [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html).

### ESP32-2432S028 (CYD) Board

ESP32-2432S028 is an ESP32 development board with an integrated 2.8" 240×320 resistive touch TFT (commonly known as CYD). On-board resources and specifications (refer to the [DFRobot community board article](https://mc.dfrobot.com.cn/article-315250.html), verified on our hardware):

| Item | Specification |
| --- | --- |
| MCU | ESP32-WROOM-32 / ESP32-D0WD-V3, dual-core 240 MHz, WiFi + Bluetooth |
| Memory | 520 KB SRAM, 448 KB ROM, 4 MB Flash (no PSRAM on this unit) |
| Display | 2.8" 240×320 TFT LCD (ILI9341), used in landscape 320×240 by this firmware |
| Touch | Resistive touch (XPT2046) |
| On-board peripherals | Backlight (IO21), speaker amplifier (IO26), LDR light sensor (IO34), RGB LED (IO17 / IO4 / IO16), TF card slot (IO5 / IO23 / IO18 / IO19) |
| Interfaces | Type-C + Micro USB, BOOT / RST buttons, 2× 4P 1.25 mm expansion IO headers |

<p align="center">
  <img src="docs/images/board_esp32-2432s028_pinout.png" alt="ESP32-2432S028 board pinout and on-board resources" width="640">
</p>

> Pin silk-screen labels may vary slightly between CYD batches. The pins actually used by this project follow [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html) and the pin assignment table below (for example, IO21 is the backlight on our unit, while IO22 / IO27 are used for the dispense output and HX711 clock).

### Reference Photos

| Front (running main menu) | Back (ESP32-2432S028R board) |
| --- | --- |
| <img src="docs/images/board_front.jpg" width="260"> | <img src="docs/images/board_back.jpg" width="260"> |
| ESP32-2432S028 + HX711 module + load cell + optocoupler isolation module | Back silkscreen `ESP32-2432S028R`, ESP32-WROOM-32 module, Type-C / Micro USB ports |

### HX711 Weighing Module

| Module specifications & pinout | Load cell to HX711 wiring |
| --- | --- |
| <img src="docs/images/hx711_features.png" width="360"> | <img src="docs/images/hx711_wiring.png" width="360"> |
| Operating voltage 2.6–5.5 V DC, selectable 10 Hz / 80 Hz output rate, 50/60 Hz mains interference rejection | Load cell → HX711 module → MCU; channel A (E+ / E- / A+ / A-) is used in this project |

> Note: HX711 supports a 2.6–5.5 V supply, and generic wiring diagrams may show 5 V. **VCC of the HX711 is connected to 3.3 V in this project** (so DOUT stays at 3.3 V logic and can be read reliably by the ESP32), and the firmware uses the 10 Hz data rate. Wire colors vary by load cell; a common mapping is red E+ / black E- / white A- / green A+.

### Pin Assignment

| Module | Model / Connection |
| --- | --- |
| Board | ESP32-2432S028R (CYD), ESP32-D0WD-V3, 4 MB Flash, 240 MHz |
| Display | ILI9341 240×320 (landscape 320×240), HSPI 40 MHz: MOSI 13 / SCLK 14 / CS 15 / DC 2 / BL 21, RST tied to EN |
| Touch | XPT2046 resistive touch (VSPI): CLK 25 / MISO 39 / MOSI 32 / CS 33 / IRQ 36 |
| Weighing | HX711: DT GPIO35 / SCK GPIO27, VCC to **3.3 V** (do not use 5 V), 200 g capacity, 0.03% FS |
| Dispense output | GPIO22 → PC817C optocoupler isolation module → glue dispenser pedal input (active high; ESP32 GND and dispenser GND must stay isolated) |
| Backlight | GPIO21 (pull low to turn off; must be kept) |

See [hx711_cyd_wiring_diagram.html](hx711_cyd_wiring_diagram.html) and [docs/点胶控制接线方案.md](docs/点胶控制接线方案.md) for detailed wiring notes.

## Quick Start

### Prebuilt Firmware

Download `pneumatic_scale_cyd_v0.20.0.bin` (application firmware) from [Releases](https://github.com/CDragon123-code/esp32-pneumatic-scale/releases/latest):

- **Existing OTA firmware**: connect the device to WiFi and push with `espota.py` (see OTA Updates below).
- **First USB flash**: CYD has no auto-download circuit; enter download mode manually: hold BOOT → press RST → release BOOT, then write with `esptool --before no_reset` (bootloader `0x1000` / partitions `0x8000` / boot_app0 `0xe000` / app `0x10000`).

### Build from Source

Requirements:

- arduino-cli 1.6.0, ESP32 core `esp32:esp32` 2.0.17
- `TFT_eSPI` 2.5.43 (select `User_Setups/Setup_CYD_2432S028.h` in `User_Setup_Select.h`)
- `XPT2046_Touchscreen` 1.4

```powershell
$cli = "$env:USERPROFILE\.local\bin\arduino-cli.exe"
$fqbn = "esp32:esp32:esp32:FlashMode=dio,FlashFreq=80,CPUFreq=240,PartitionScheme=default,UploadSpeed=921600"
& $cli compile --fqbn $fqbn --output-dir build firmware\pneumatic_scale_cyd
```

Build footprint for the current version: 932,033 bytes flash (71%), 53,752 bytes static RAM (16%).

### OTA Updates

After the device joins WiFi (its IP is shown on the WIFI page), ArduinoOTA defaults to:

| Item | Default |
| --- | --- |
| Hostname | `pneumatic-scale` |
| Port | `3232` |
| Password | `scale1234` (defined in `firmware/pneumatic_scale_cyd/wifi_config.h`; change it for your own setup) |

```powershell
python "$env:LOCALAPPDATA\Arduino15\packages\esp32\hardware\esp32\2.0.17\tools\espota.py" `
  -i <device-ip> -p 3232 -a scale1234 -f build\pneumatic_scale_cyd.ino.bin
```

### Telemetry & Log Export

Connect to TCP `8888` to receive continuous `[SCALE]` telemetry lines; send `LOGCSV` on the same connection to export all batch records as CSV from oldest to newest (terminated by `[CSVEND] n`).

## Repository Structure

```text
firmware/
  pneumatic_scale_cyd/      # Main firmware: ESP32-2432S028R (CYD), current v0.20.0
  pneumatic_scale/          # Early T-Display 1.14" variant (frozen at v0.1.1)
  tft_display_test/         # Display test sketch
docs/
  开发日志.md               # Full development log / version history / test data
  点胶控制接线方案.md       # Dispense pedal interface & optocoupler options
  测试分析报告_2026-12-18.md # Dosing accuracy analysis (16 batches, 8G/10G needles)
  images/                   # UI screenshots (masked), wiring framework (EN/ZH), board pinout, photos, HX711 diagrams
hx711_cyd_wiring_diagram.html  # HX711 + optocoupler dispense wiring diagram
README.md                   # English README
README.zh-CN.md             # Simplified Chinese README
qrcode.jpg                  # Author QR code
.gitignore
```

> Large hardware / mechanical files (STL, CAD, datasheet PDF) and build outputs are not included in this repository.

## Privacy & Security

- WiFi credentials are never hard-coded: they are entered on the WIFI page and stored in the device NVS (namespace `wifi`).
- The default OTA password is public in `firmware/pneumatic_scale_cyd/wifi_config.h`; change it before deploying to a real environment.
- In the public UI screenshots, local IP, MAC and nearby WiFi names have been masked; [docs/开发日志.md](docs/开发日志.md) keeps the development-time LAN IP / MAC records for traceability only — do not reuse them as production configuration.

## Status

- Current version: **v0.20.0** (see [Releases](https://github.com/CDragon123-code/esp32-pneumatic-scale/releases)); see [docs/开发日志.md](docs/开发日志.md) for the full version history and measured data. Dosing accuracy test findings (16 batches, 8G/10G needles, pressure 0.4–0.6) are in [docs/测试分析报告_2026-12-18.md](docs/测试分析报告_2026-12-18.md).
- Hardware verified: HX711 calibration and stability re-tests, closed-loop dispensing start/stop, manual STOP response, LittleFS batch logs (including average / peak FEED flow), WiFi connection / OTA updates / TCP telemetry. v0.20.0 AUTO cycle has been OTA-deployed with telemetry reporting the `auto` field; full auto bottle-cycle flow awaits on-device confirmation.
- Usage tips: for 200 g / 0.03% FS, calibrate with a weight ≥50 g; wait 1–2 minutes after placing the weight for creep to settle before SPAN; keep the load on the scale for ≥6 s after cut-off so the final stable weight can be logged.

---

## About the Author

<p align="center">
  <img src="qrcode.jpg" alt="AICDragon" width="200">
</p>

<p align="center"><b>🐉 AICDragon</b> — AI Tools & Real-World Practice</p>
<p align="center">Open-source AI agent automation · local LLM · hands-on guides</p>
<p align="center">Weekly deep-dives on AI in action. Find me as <b>AICDragon</b> across all platforms.</p>
