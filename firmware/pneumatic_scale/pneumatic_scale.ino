/*
 * ESP32 气动称量器 —— 主界面
 * 屏幕: TTGO T-Display 1.14" (ST7789 135x240, TFT_eSPI)
 * 按键: IO0 启动/停止, IO35 去皮 / 长按清批次
 *
 * 当前阶段只做 UI 与状态机, 重量由模拟曲线产生;
 * 接好 HX711 后把 simulate() 换成真实读数即可。
 */
#include "ui.h"

// 固件版本, 与 docs/开发日志.md 的版本历史保持一致
#define FW_VERSION "v0.1.1"

// ---------------- 硬件 ----------------
static const uint8_t PIN_BTN_A = 0;   // 启动 / 停止
static const uint8_t PIN_BTN_B = 35;  // 去皮 / 长按清批次

// ---------------- 工艺参数 ----------------
static float target = 100.0f;  // 目标重量 g
static float tol = 0.50f;      // 容差 g

// ---------------- 运行时状态 ----------------
static float weight = 0.0f;    // 去皮后的净重 g
static float rate = 0.0f;      // 加料速度 g/s
static uint16_t batch = 0;     // 已完成批次
static ScaleState st = ST_READY;
static bool valve1 = false;    // 粗加阀
static bool valve2 = false;    // 精加阀

static uint32_t lastSim = 0;
static uint32_t lastRender = 0;

enum BtnEvent { EV_NONE, EV_SHORT, EV_LONG };

struct Button {
  uint8_t pin;
  bool stable;     // 消抖后电平, true = 松开
  bool raw;
  uint32_t changed;
  uint32_t pressedAt;
  bool longSent;
};

static Button btnA = {PIN_BTN_A, true, true, 0, 0, false};
static Button btnB = {PIN_BTN_B, true, true, 0, 0, false};

static Ui ui;
static UiModel model;

// 25ms 消抖, 800ms 判定长按
static BtnEvent poll(Button& b) {
  bool r = digitalRead(b.pin);
  uint32_t now = millis();
  if (r != b.raw) {
    b.raw = r;
    b.changed = now;
  }

  if (now - b.changed >= 25 && b.stable != b.raw) {
    b.stable = b.raw;
    if (!b.stable) {
      b.pressedAt = now;
      b.longSent = false;
    } else if (!b.longSent) {
      return EV_SHORT;
    }
  }

  if (!b.stable && !b.longSent && now - b.pressedAt >= 800) {
    b.longSent = true;
    return EV_LONG;
  }
  return EV_NONE;
}

static void closeValves() {
  valve1 = false;
  valve2 = false;
  rate = 0;
}

static void tare() {
  weight = 0;
  closeValves();
  st = ST_READY;
  Serial.println("[TARE] zero");
}

static void startBatch() {
  weight = 0;
  closeValves();
  st = ST_COARSE;
  valve1 = true;
  Serial.printf("[START] target %.2f g\n", target);
}

static void abortBatch() {
  closeValves();
  st = ST_READY;
  Serial.printf("[STOP] aborted at %.2f g\n", weight);
}

// 模拟称重与加料: 粗加 -> 精加 -> 达标判定
static void simulate(uint32_t dtMs) {
  float dt = dtMs / 1000.0f;

  if (st == ST_COARSE) {
    rate = 45.0f + random(-30, 30) / 10.0f;
    weight += rate * dt;
    if (weight >= target - 12.0f) {
      st = ST_FINE;
      valve1 = false;
      valve2 = true;
      Serial.println("[FEED] fine stage");
    }
  } else if (st == ST_FINE) {
    rate = 6.0f + random(-15, 15) / 10.0f;
    weight += rate * dt;
    if (weight >= target) {
      closeValves();
      if (weight > target + tol) {
        st = ST_OVER;
        Serial.printf("[ERROR] overshoot %.2f g\n", weight);
      } else {
        st = ST_DONE;
        batch++;
        Serial.printf("[DONE] %.2f g, batch %u\n", weight, batch);
      }
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  randomSeed(esp_random());

  pinMode(PIN_BTN_A, INPUT_PULLUP);
  pinMode(PIN_BTN_B, INPUT_PULLUP);

  ui.begin();

  Serial.println();
  Serial.printf("[BOOT] pneumatic scale %s\n", FW_VERSION);
  Serial.printf("target %.2f g, tol %.2f g\n", target, tol);
}

void loop() {
  uint32_t now = millis();
  uint32_t dt = now - lastSim;
  lastSim = now;

  BtnEvent ea = poll(btnA);
  BtnEvent eb = poll(btnB);

  if (ea == EV_SHORT) {
    if (st == ST_COARSE || st == ST_FINE) abortBatch();
    else startBatch();
  }
  if (eb == EV_SHORT) tare();
  if (eb == EV_LONG) {
    batch = 0;
    tare();
    Serial.println("[CLR] batch counter reset");
  }

  simulate(dt);

  if (now - lastRender >= 40) {  // 约 25 fps
    lastRender = now;

    // 静态状态下叠加 ±0.02 g 传感器噪声, 只影响显示不累积
    float shown = weight;
    if (st == ST_READY || st == ST_DONE || st == ST_OVER) {
      shown += random(-2, 3) / 100.0f;
    }

    model = {shown, target, tol, rate, batch, st, valve1, valve2};
    ui.render(model);
  }
}
