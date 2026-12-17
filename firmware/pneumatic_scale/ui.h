#pragma once

#include <TFT_eSPI.h>

// 整机状态
enum ScaleState : uint8_t {
  ST_READY = 0,   // 就绪
  ST_COARSE,      // 粗加料（大流量）
  ST_FINE,        // 精加料（小流量）
  ST_DONE,        // 本批达标
  ST_OVER,        // 超差
  ST_TARE,        // 去皮中
};

// UI 每帧需要的数据
struct UiModel {
  float weight;      // 当前重量 g
  float target;      // 目标重量 g
  float tol;         // 容差 g
  float rate;        // 当前加料速度 g/s
  uint16_t batch;    // 已完成批次
  ScaleState state;  // 状态
  bool valve1;       // 粗加阀
  bool valve2;       // 精加阀
};

// 240x135 单页界面，整帧绘制在 16 位 sprite 上再推送，避免闪烁
class Ui {
 public:
  void begin();
  void render(const UiModel& m);

 private:
  void drawTopBar(const UiModel& m);
  void drawWeight(const UiModel& m);
  void drawBar(const UiModel& m);
  void drawInfo(const UiModel& m);
  void drawBottom(const UiModel& m);
  void drawValve(int x, int y, bool on, const char* label);

  TFT_eSPI tft;
  TFT_eSprite spr = TFT_eSprite(&tft);
};
