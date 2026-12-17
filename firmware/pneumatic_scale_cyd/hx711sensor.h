#pragma once

#include <Arduino.h>

// HX711 非阻塞驱动 + 数字滤波
// 通道 A / 增益 128
// 处理链: 原始帧 -> 5 点中值(去尖峰) -> 8 点滑动平均(控制主值)
//         -> 40 点慢速滑动平均(约 4 s)
//         -> 200 点深度滑动平均(稳定后静态显示/标定, 约 18 s)
//         -> 40 个约 1 s 块(最近 18 s 与之前 18 s 均值差, 检测分钟级蠕变是否收敛)
// 同时保留一路快速 EMA 值, 供后续加料闭环做快速响应
class Hx711 {
 public:
  void begin(uint8_t dtPin, uint8_t sckPin);
  void poll();

  bool present() const { return present_; }       // 近 1.5 s 内有数据
  bool calibrated() const { return scale_ > 0; }  // 是否已标定
  int32_t raw() const { return raw_; }            // 最新一帧原始值
  float ema() const { return avg_; }              // 8 点滑动平均(控制/快速显示)
  float slow() const { return slow_; }            // 40 点慢速平均
  float deep() const { return deep_; }            // 200 点深度平均(静态显示/标定采样)
  float fast() const { return fast_; }            // 快速滤波值(控制/测速用)
  uint16_t rateHz() const { return rate_; }
  float noisePp() const { return noisePp_; }      // 稳定窗口内滤波值的峰峰值(counts)
  float driftPp() const { return driftPp_; }      // 最近 18 s 与之前 18 s 平均之差(counts)
  bool stable() const { return avgCount_ >= AVG_N && stabCount_ >= STAB_N && noisePp_ <= stablePp_; }
  // 已稳定且相邻两个 18 s 窗口均值差小于门限: 加载后的慢速蠕变已基本收敛
  bool settled() const {
    return avgCount_ >= AVG_N && driftCount_ >= DRIFT_BLOCK_N && stable() &&
           driftPp_ <= settledPp_;
  }
  void setStablePp(float pp) { stablePp_ = pp; }
  void setSettledPp(float pp) { settledPp_ = pp; }

  // 标定零点采集: 必须已 settled, 用 18 s 深度平均
  void setZero() {
    float base = deepCount_ >= DEEP_N ? deep_ : (slowCount_ >= SLOW_N ? slow_ : avg_);
    offset_ = (int32_t)(base + 0.5f);
  }
  // 现场去皮 TARE: 及时响应, 用 0.8 s 稳定主值
  void setZeroTare() { offset_ = (int32_t)(avg_ + 0.5f); }
  void setOffset(int32_t v) { offset_ = v; }
  int32_t offset() const { return offset_; }
  void setScale(float s) { scale_ = s; }
  float scale() const { return scale_; }

  float grams() const { return scale_ > 0 ? (avg_ - offset_) / scale_ : 0.0f; }
  float gramsSlow() const { return scale_ > 0 ? (slow_ - offset_) / scale_ : 0.0f; }
  float gramsDeep() const { return scale_ > 0 ? (deep_ - offset_) / scale_ : 0.0f; }
  float gramsFast() const { return scale_ > 0 ? (fast_ - offset_) / scale_ : 0.0f; }

  // 零点附近慢速自动归零(电子秤零点跟踪), 主循环每 500 ms 调用一次
  void trackZero();

 private:
  static const uint8_t MED_N = 5;          // 中值窗口
  static const uint8_t AVG_N = 8;          // 滑动平均窗口(控制主值, ~0.8 s)
  static const uint8_t STAB_N = 8;         // 稳定度窗口
  static const uint8_t SLOW_N = 40;        // 慢速滑动平均窗口(~4 s @10 Hz)
  static const uint8_t DEEP_N = 200;       // 深度滑动平均窗口(~18 s @10 Hz)
  static const uint8_t DRIFT_BLOCK_LEN = 10;  // 块平均长度(~1 s @10 Hz)
  static const uint8_t DRIFT_BLOCK_N = 40;    // 漂移观察块数(前后各 20 块, 约 36 s)

  int32_t readFrame();

  uint8_t dt_ = 0;
  uint8_t sck_ = 0;

  int32_t raw_ = 0;
  float fast_ = 0;
  bool fastInit_ = false;
  uint8_t skip_ = 0;  // 上电前几帧不稳定, 丢弃

  float medBuf_[MED_N] = {0};
  uint8_t medIdx_ = 0;
  uint8_t medCount_ = 0;

  float avgBuf_[AVG_N] = {0};
  uint8_t avgIdx_ = 0;
  uint8_t avgCount_ = 0;
  float avg_ = 0;

  float slowBuf_[SLOW_N] = {0};
  uint8_t slowIdx_ = 0;
  uint8_t slowCount_ = 0;
  float slow_ = 0;

  float deepBuf_[DEEP_N] = {0};
  uint8_t deepIdx_ = 0;
  uint8_t deepCount_ = 0;
  float deep_ = 0;

  float blockSum_ = 0;
  uint8_t blockCnt_ = 0;
  float driftBuf_[DRIFT_BLOCK_N] = {0};
  uint8_t driftIdx_ = 0;
  uint8_t driftCount_ = 0;
  float driftPp_ = 0;

  float stabBuf_[STAB_N] = {0};
  uint8_t stabIdx_ = 0;
  uint8_t stabCount_ = 0;
  float noisePp_ = 0;
  float stablePp_ = 65.0f;   // 默认约 0.01 g @ 6500 counts/g, 由主程序按系数设置
  float settledPp_ = 13.0f;  // 默认约 0.002 g, 相邻 18 s 平均值允许漂移

  int32_t offset_ = 0;
  float scale_ = 0;

  bool present_ = false;
  uint32_t lastSeenMs_ = 0;
  uint32_t rateSecMs_ = 0;
  uint16_t rateCnt_ = 0;
  uint16_t rate_ = 0;
};
