#include "hx711sensor.h"

#include <math.h>

void Hx711::begin(uint8_t dtPin, uint8_t sckPin) {
  dt_ = dtPin;
  sck_ = sckPin;
  pinMode(dt_, INPUT);
  pinMode(sck_, OUTPUT);
  digitalWrite(sck_, LOW);
  rateSecMs_ = millis();
}

// 读取一帧: 24 位数据 + 1 个脉冲选择下次通道 A/增益 128
int32_t Hx711::readFrame() {
  int32_t v = 0;
  for (int i = 0; i < 24; i++) {
    digitalWrite(sck_, HIGH);
    delayMicroseconds(1);
    v = (v << 1) | (digitalRead(dt_) == HIGH ? 1 : 0);
    digitalWrite(sck_, LOW);
    delayMicroseconds(1);
  }
  // 第 25 个脉冲
  digitalWrite(sck_, HIGH);
  delayMicroseconds(1);
  digitalWrite(sck_, LOW);
  delayMicroseconds(1);

  if (v & 0x800000) v |= 0xFF000000;  // 符号扩展
  return v;
}

void Hx711::poll() {
  uint32_t now = millis();

  if (digitalRead(dt_) != LOW) {
    if (present_ && now - lastSeenMs_ > 1500) present_ = false;
    return;
  }

  int32_t v = readFrame();
  lastSeenMs_ = now;
  raw_ = v;

  rateCnt_++;
  if (now - rateSecMs_ >= 1000) {
    rate_ = rateCnt_;
    rateCnt_ = 0;
    rateSecMs_ = now;
  }

  if (skip_ < 3) {  // 上电初帧不可靠
    skip_++;
    if (skip_ < 3) return;
  }

  // 1) 5 点中值滤波: 去掉单帧尖峰(继电器动作、电源干扰等)
  medBuf_[medIdx_] = (float)v;
  medIdx_ = (medIdx_ + 1) % MED_N;
  if (medCount_ < MED_N) medCount_++;
  float tmp[MED_N];
  for (uint8_t i = 0; i < medCount_; i++) tmp[i] = medBuf_[i];
  for (uint8_t i = 1; i < medCount_; i++) {
    float key = tmp[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && tmp[j] > key) {
      tmp[j + 1] = tmp[j];
      j--;
    }
    tmp[j + 1] = key;
  }
  float med = tmp[medCount_ / 2];

  // 2) 快速 EMA, 时间常数约 0.14 s, 给控制/测速用
  if (!fastInit_) {
    fast_ = med;
    fastInit_ = true;
  } else {
    fast_ += (med - fast_) * 0.5f;
  }

  // 3) 8 点滑动平均: 控制主值, 10 Hz 下窗口 0.8 s
  avgBuf_[avgIdx_] = med;
  avgIdx_ = (avgIdx_ + 1) % AVG_N;
  if (avgCount_ < AVG_N) avgCount_++;
  float sum = 0;
  for (uint8_t i = 0; i < avgCount_; i++) sum += avgBuf_[i];
  avg_ = sum / avgCount_;

  // 4) 40 点滑动平均: 静态显示用, 10 Hz 下窗口约 4 s
  slowBuf_[slowIdx_] = med;
  slowIdx_ = (slowIdx_ + 1) % SLOW_N;
  if (slowCount_ < SLOW_N) slowCount_++;
  float ssum = 0;
  for (uint8_t i = 0; i < slowCount_; i++) ssum += slowBuf_[i];
  slow_ = ssum / slowCount_;

  // 5) 200 点深度滑动平均: SETTLED 后静态显示与标定采样, 窗口约 18 s
  deepBuf_[deepIdx_] = med;
  deepIdx_ = (deepIdx_ + 1) % DEEP_N;
  if (deepCount_ < DEEP_N) deepCount_++;
  float dsum = 0;
  for (uint8_t i = 0; i < deepCount_; i++) dsum += deepBuf_[i];
  deep_ = dsum / deepCount_;

  // 6) 约 1 s 块平均: 比较最近 20 块与之前 20 块均值(约 36 s 窗口),
  //    检测分钟级慢速蠕变/温漂; 单块噪声经 20 块平均后 ~0.0003 g, 不误触发
  blockSum_ += med;
  blockCnt_++;
  if (blockCnt_ >= DRIFT_BLOCK_LEN) {
    float blockAvg = blockSum_ / (float)blockCnt_;
    blockSum_ = 0;
    blockCnt_ = 0;
    driftBuf_[driftIdx_] = blockAvg;
    if (driftCount_ < DRIFT_BLOCK_N) driftCount_++;
    if (driftCount_ >= DRIFT_BLOCK_N) {
      // driftIdx_ 指向最新块, 前后各 20 块
      float recent = 0;
      float prev = 0;
      for (uint8_t i = 0; i < 20; i++) {
        recent += driftBuf_[(driftIdx_ + DRIFT_BLOCK_N - i) % DRIFT_BLOCK_N];
        prev += driftBuf_[(driftIdx_ + DRIFT_BLOCK_N - 20 - i) % DRIFT_BLOCK_N];
      }
      driftPp_ = fabsf(recent - prev) / 20.0f;
    }
    driftIdx_ = (driftIdx_ + 1) % DRIFT_BLOCK_N;
  }

  // 6) 稳定度: 最近 8 次主值的峰峰值, 越小越稳
  stabBuf_[stabIdx_] = avg_;
  stabIdx_ = (stabIdx_ + 1) % STAB_N;
  if (stabCount_ < STAB_N) stabCount_++;
  float mn = stabBuf_[0];
  float mx = stabBuf_[0];
  for (uint8_t i = 1; i < stabCount_; i++) {
    if (stabBuf_[i] < mn) mn = stabBuf_[i];
    if (stabBuf_[i] > mx) mx = stabBuf_[i];
  }
  noisePp_ = mx - mn;
  present_ = true;  // 滤波链已产生有效值后才算就绪, 避免开机首帧假读数
}

void Hx711::trackZero() {
  if (!calibrated() || avgCount_ < AVG_N || slowCount_ < SLOW_N) return;
  // 零区跟踪范围 ±0.1 g, 且必须已经稳定
  if (fabsf(grams()) > 0.10f) return;
  if (!stable()) return;

  float diff = slow_ - (float)offset_;
  // 慢速窗口也必须在零区: 去皮/取瓶后慢速 4 s 窗口仍残留旧重量, 避免把零点拉偏
  if (fabsf(diff) > 0.10f * scale_) return;
  if (fabsf(diff) < 1.0f) return;

  float step = diff * 0.2f;
  if (step > 10.0f) step = 10.0f;
  if (step < -10.0f) step = -10.0f;
  offset_ += (int32_t)step;
}
