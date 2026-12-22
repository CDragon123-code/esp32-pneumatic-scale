#pragma once

#include <TFT_eSPI.h>

#include "app.h"

// CYD 320x240 多页面界面（整帧绘制到 8 位 sprite 再推送）
class Ui {
 public:
  void begin();
  void render(const AppState& a);

  // 根据当前页面做触摸命中测试
  Action hitTest(const AppState& a, int16_t x, int16_t y) const;

 private:
  void chrome(const AppState& a, const char* title);
  void drawMenu(const AppState& a);
  void drawWeigh(const AppState& a);
  void drawPresets(const AppState& a);
  void drawCalib(const AppState& a);
  void drawSettingsHub(const AppState& a);
  void drawSettings(const AppState& a);
  void drawStats(const AppState& a);
  void drawSensor(const AppState& a);
  void drawSystem(const AppState& a);
  void drawCalW(const AppState& a);
  void drawWifi(const AppState& a);
  void drawKb(const AppState& a);

  void drawTileH(int x, int y, int w, int h, const char* label, uint8_t icon);
  void drawKey(int x, int y, int w, int h, const char* label, bool pressed, uint8_t font = 4,
               bool active = false);
  void drawRow(const char* label, const char* value, int y, uint16_t color);

  TFT_eSPI tft;
  TFT_eSprite spr = TFT_eSprite(&tft);
  bool spriteOk = false;
};
