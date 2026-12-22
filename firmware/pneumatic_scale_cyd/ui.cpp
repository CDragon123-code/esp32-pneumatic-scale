#include "ui.h"

#include <esp_heap_caps.h>
#include <math.h>

namespace {

// 配色（RGB565）
const uint16_t COL_BG = 0x0000;
const uint16_t COL_BAR = 0x18C3;
const uint16_t COL_FRAME = 0x39E7;
const uint16_t COL_DIM = 0x7BEF;
const uint16_t COL_TEXT = 0xFFFF;
const uint16_t COL_GREEN = 0x07E0;
const uint16_t COL_AMBER = 0xFD20;
const uint16_t COL_RED = 0xF800;
const uint16_t COL_BLUE = 0x04DF;
const uint16_t COL_CYAN = 0x07FF;
const uint16_t COL_OFF = 0x2104;

// 主菜单: 2 列 x 2 行 (4 个大卡片) + 顶部状态栏
const int MT_X[2] = {8, 164};
const int MT_Y[2] = {52, 140};
const int MT_W = 148;
const int MT_H = 82;

// 预设页
const int PRE_Y[2] = {38, 112};
const int PRE_H = 64;
const int TILE_X[3] = {8, 111, 214};
const int TILE_W = 98;

// 参数页
const int CFG_Y[4] = {34, 76, 118, 160};
const int CFG_H = 34;      // 校准页行高沿用
const int SET_ROW_H = 36;  // 参数调整页行高

// 称重页按键
const int W_BTN_Y = 186;
const int W_BTN_H = 46;
const int W_BTN1_X = 8;
const int W_BTN1_W = 138;
const int W_BTN2_X = 152;
const int W_BTN2_W = 76;
const int W_BTN3_X = 234;
const int W_BTN3_W = 78;

// 校准页
const int CAL_BTN_Y = 158;
const int CAL_BTN_H = 44;
const int CAL_W_ROW_Y = 118;

// 传感器页
const int SEN_BTN_Y = 168;
const int SEN_BTN_H = 44;

const char* stateText(ScaleState s) {
  switch (s) {
    case ST_READY: return "READY";
    case ST_COARSE: return "COARSE";
    case ST_FINE: return "FINE";
    case ST_SETTLE: return "SETTLE";
    case ST_DONE: return "DONE";
    case ST_OVER: return "OVER";
  }
  return "?";
}

uint16_t stateColor(ScaleState s) {
  switch (s) {
    case ST_READY: return COL_TEXT;
    case ST_COARSE: return COL_BLUE;
    case ST_FINE: return COL_AMBER;
    case ST_SETTLE: return COL_CYAN;
    case ST_DONE: return COL_GREEN;
    case ST_OVER: return COL_RED;
  }
  return COL_TEXT;
}

uint16_t valueColor(ScaleState s) {
  switch (s) {
    case ST_COARSE: return COL_BLUE;
    case ST_FINE: return COL_AMBER;
    case ST_SETTLE: return COL_CYAN;
    case ST_DONE: return COL_GREEN;
    case ST_OVER: return COL_RED;
    default: return COL_TEXT;
  }
}

bool active(ScaleState s) { return s == ST_COARSE || s == ST_FINE || s == ST_SETTLE; }

void fmtWeight(char* buf, size_t n, float v) {
  if (fabsf(v - roundf(v)) < 0.005f) snprintf(buf, n, "%.0f", v);
  else if (fabsf(v * 10.0f - roundf(v * 10.0f)) < 0.05f) snprintf(buf, n, "%.1f", v);
  else snprintf(buf, n, "%.2f", v);
}

// 屏幕键盘字符布局: 4 行 x 10 列
char kbChar(uint8_t r, uint8_t c, bool shift) {
  static const char* rows[4] = {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._@"};
  if (r > 3 || c > 9) return 0;
  char ch = rows[r][c];
  if (shift && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
  return ch;
}

}  // namespace

void Ui::begin() {
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);

  // 8 位色深 76.8 KB; 16 位需 153.6 KB 连续堆会失败
  spr.setColorDepth(8);
  spriteOk = (spr.createSprite(320, 240) != nullptr);
  spr.setTextWrap(false);

  if (!spriteOk) {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_RED, TFT_BLACK);
    tft.setTextFont(2);
    tft.drawString("sprite alloc failed", 10, 10);
  }

  Serial.printf("[UI] sprite %s, largest block %u B\n", spriteOk ? "ok" : "FAILED",
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}

void Ui::render(const AppState& a) {
  if (!spriteOk) return;

  // 必须用 fillSprite 清 sprite 缓冲; 基类 fillScreen 非虚函数, 会画到屏幕而不是缓冲
  spr.fillSprite(COL_BG);
  spr.drawRect(0, 0, 320, 240, COL_FRAME);

  switch (a.page) {
    case PG_MENU: drawMenu(a); break;
    case PG_WEIGH: drawWeigh(a); break;
    case PG_PRESETS: drawPresets(a); break;
    case PG_CALIB: drawCalib(a); break;
    case PG_SETTINGS: drawSettingsHub(a); break;
    case PG_PARAMS: drawSettings(a); break;
    case PG_STATS: drawStats(a); break;
    case PG_SENSOR: drawSensor(a); break;
    case PG_SYSTEM: drawSystem(a); break;
    case PG_CALW: drawCalW(a); break;
    case PG_PRESETW: drawCalW(a); break;
    case PG_WIFI: drawWifi(a); break;
    case PG_KB: drawKb(a); break;
  }

  // 底部临时提示（操作反馈）
  if (a.toast[0] && (int32_t)(a.toastUntil - millis()) > 0) {
    spr.fillRoundRect(74, 202, 172, 28, 8, COL_BAR);
    spr.drawRoundRect(74, 202, 172, 28, 8, COL_GREEN);
    spr.setTextFont(2);
    spr.setTextDatum(MC_DATUM);
    spr.setTextColor(COL_TEXT);
    spr.drawString(a.toast, 160, 216);
  }

  spr.pushSprite(0, 0);
}

// ---------------- 公共顶栏 ----------------
void Ui::chrome(const AppState& a, const char* title) {
  spr.fillRect(1, 1, 318, 28, COL_BAR);
  spr.setTextDatum(MC_DATUM);

  if (a.page != PG_MENU) {
    bool p = (a.pressed == AC_BACK);
    // 放大到 76x26, 并加左箭头, 便于触摸点中
    spr.fillRoundRect(4, 2, 76, 26, 7, p ? COL_BLUE : COL_OFF);
    spr.drawRoundRect(4, 2, 76, 26, 7, p ? COL_BLUE : COL_FRAME);

    uint16_t ac = p ? TFT_BLACK : COL_TEXT;
    spr.fillTriangle(14, 15, 24, 7, 24, 23, ac);

    spr.setTextFont(2);
    spr.setTextDatum(ML_DATUM);
    spr.setTextColor(ac);
    spr.drawString("BACK", 30, 15);

    spr.setTextDatum(MC_DATUM);
    spr.setTextColor(COL_TEXT);
    // WEIGH 页右侧放状态徽标, 不再重复显示页名
    if (a.page != PG_WEIGH) spr.drawString(title, 196, 15);
  } else {
    spr.setTextFont(4);
    spr.setTextColor(COL_TEXT);
    spr.drawString(title, 160, 15);
  }
}

// ---------------- 主菜单 ----------------
void Ui::drawMenu(const AppState& a) {
  // 顶部状态栏: 左侧标题 + 右上角时间 / 温度 / 供电(电压+百分比)
  spr.fillRoundRect(4, 4, 312, 40, 8, COL_BAR);
  spr.drawRoundRect(4, 4, 312, 40, 8, COL_FRAME);

  spr.setTextFont(2);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString("PNEUMATIC SCALE", 10, 19);

  spr.setTextFont(1);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(FW_VERSION_STR, 10, 34);

  // 右上角第 1 行: 时间 (HH:MM:SS)
  spr.setTextFont(2);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_CYAN);
  spr.drawString(a.clockStr, 310, 17);

  // 右上角第 2 行: 温度 + 电量百分比
  char tb[8];
  if (a.tempValid) snprintf(tb, sizeof(tb), "%dC", (int)lroundf(a.tempC));
  else snprintf(tb, sizeof(tb), "--C");
  char sb[32];
  if (a.battUsb) snprintf(sb, sizeof(sb), "T %s  USB %u%%", tb, (unsigned)a.battPct);
  else snprintf(sb, sizeof(sb), "T %s  BAT %u%%", tb, (unsigned)a.battPct);
  spr.setTextFont(1);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(sb, 310, 33);

  static const char* labels[4] = {"WEIGH", "PRESETS", "CALIB", "SETTINGS"};
  for (int i = 0; i < 4; i++) {
    drawTileH(MT_X[i % 2], MT_Y[i / 2], MT_W, MT_H, labels[i], (uint8_t)i);
  }

  spr.setTextFont(1);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("tap a card to open", 160, 231);
}

void Ui::drawTileH(int x, int y, int w, int h, const char* label, uint8_t icon) {
  spr.fillRoundRect(x, y, w, h, 12, COL_BAR);
  spr.drawRoundRect(x, y, w, h, 12, COL_FRAME);

  int cx = x + w / 2;
  int cy = y + 27;
  uint16_t ic = icon == 0 ? COL_CYAN : icon == 1 ? COL_BLUE : icon == 2 ? COL_AMBER : COL_GREEN;

  switch (icon) {
    case 0:  // WEIGH 表盘
      spr.drawCircle(cx, cy, 13, ic);
      spr.drawCircle(cx, cy, 12, ic);
      spr.drawLine(cx, cy, cx + 8, cy - 8, ic);
      spr.fillCircle(cx, cy, 2, ic);
      break;
    case 1:  // PRESETS 列表
      for (int i = 0; i < 3; i++) {
        int ly = cy - 9 + i * 9;
        spr.drawFastHLine(cx - 13, ly, 18, ic);
        spr.fillCircle(cx + 12, ly, 3, ic);
      }
      break;
    case 2:  // CALIB 十字
      spr.drawCircle(cx, cy, 12, ic);
      spr.drawFastHLine(cx - 16, cy, 32, ic);
      spr.drawFastVLine(cx, cy - 16, 32, ic);
      break;
    default:  // SETTINGS 滑块
      for (int i = 0; i < 3; i++) {
        int ly = cy - 9 + i * 9;
        spr.drawFastHLine(cx - 13, ly, 26, ic);
        int kx = cx + (i == 0 ? -6 : (i == 1 ? 5 : 0));
        spr.fillCircle(kx, ly, 3, ic);
      }
      break;
  }

  spr.setTextFont(4);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString(label, cx, y + 55);

  static const char* subs[4] = {"weigh & dose", "quick targets", "zero & span", "params & system"};
  spr.setTextFont(1);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(subs[icon & 3], cx, y + 72);
}

// ---------------- 称重页 ----------------
void Ui::drawWeigh(const AppState& a) {
  chrome(a, "WEIGH");

  spr.fillRoundRect(88, 4, 96, 22, 6, stateColor(a.st));
  spr.setTextFont(2);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(TFT_BLACK);
  spr.drawString(stateText(a.st), 136, 15);

  char buf[20];
  snprintf(buf, sizeof(buf), "B%03u", a.stats.done);
  spr.setTextColor(COL_TEXT);
  spr.setTextDatum(MR_DATUM);
  spr.drawString(buf, 314, 15);

  // 点胶输出指示
  if (a.dispense) spr.fillCircle(266, 15, 5, COL_GREEN);

  spr.setTextFont(7);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(valueColor(a.st));
  spr.drawFloat(a.displayWeight, 2, 250, 78);

  spr.setTextFont(4);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("g", 258, 84);

  // 数据来源/稳定性标记
  if (!a.sensorOk) {
    spr.setTextFont(1);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_AMBER);
    spr.drawString("SIM", 296, 98);
  } else if (a.scale <= 0) {
    spr.setTextFont(1);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_RED);
    spr.drawString("UNCAL", 284, 98);
  } else {
    spr.setTextFont(1);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(a.stable ? COL_GREEN : COL_DIM);
    spr.drawString(a.stable ? "STABLE" : "WAIT", 278, 98);
  }

  const int bx = 10, by = 116, bw = 300, bh = 14;
  float span = a.cfg.target * 1.2f;
  if (span > SCALE_CAPACITY) span = SCALE_CAPACITY;  // 量程上限 200 g
  if (span < 1.0f) span = 1.0f;
  spr.fillRect(bx, by, bw, bh, COL_BAR);
  spr.drawRect(bx, by, bw, bh, COL_FRAME);
  float ratio = a.weight / span;
  if (ratio < 0) ratio = 0;
  if (ratio > 1) ratio = 1;
  int fw = (int)(ratio * (bw - 2));
  if (fw > 0) {
    spr.fillRect(bx + 1, by + 1, fw, bh - 2, (a.st == ST_READY) ? COL_DIM : valueColor(a.st));
  }
  int xt = bx + 1 + (int)(a.cfg.target / span * (bw - 2));
  spr.drawFastVLine(xt, by - 4, bh + 8, COL_TEXT);

  spr.setTextFont(2);
  spr.setTextColor(COL_DIM);
  snprintf(buf, sizeof(buf), "TGT %.2f g", a.cfg.target);
  spr.setTextDatum(TL_DATUM);
  spr.drawString(buf, 10, 136);
  snprintf(buf, sizeof(buf), "TOL %.2f g", a.cfg.tol);
  spr.setTextDatum(TR_DATUM);
  spr.drawString(buf, 310, 136);

  if (a.sensorOk && a.weight > SCALE_CAPACITY) {
    // 超量程保护提示, 优先级最高
    snprintf(buf, sizeof(buf), "OVERLOAD %.1f g, remove load", a.weight);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_RED);
    spr.drawString(buf, 10, 158);
  } else if (a.st == ST_COARSE || a.st == ST_FINE) {
    snprintf(buf, sizeof(buf), "FEED %.1f g/s", a.rate);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_TEXT);
    spr.drawString(buf, 10, 158);

    float togo = a.cfg.target - a.weight;
    if (togo < 0) snprintf(buf, sizeof(buf), "OVER %.2f g", -togo);
    else snprintf(buf, sizeof(buf), "TO GO %.2f g", togo);
    spr.setTextDatum(TR_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString(buf, 310, 158);
  } else if (a.st == ST_SETTLE) {
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_CYAN);
    spr.drawString("settling, judging...", 10, 158);
  } else if (a.sensorOk && a.scale <= 0) {
    snprintf(buf, sizeof(buf), "raw %ld  -> calibrate in CALIB", (long)a.raw);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_AMBER);
    spr.drawString(buf, 10, 158);
  } else if (a.autoMode) {
    const char* msg = "AUTO: place bottle";
    uint16_t col = COL_GREEN;
    switch (a.autoState) {
      case AUTO_WAIT_BOTTLE: msg = "AUTO: place bottle"; break;
      case AUTO_TARE_SETTLE: msg = "AUTO: taring..."; col = COL_AMBER; break;
      case AUTO_FILLING: msg = "AUTO: filling..."; col = COL_CYAN; break;
      case AUTO_WAIT_UNLOAD: msg = "AUTO: remove bottle"; col = COL_AMBER; break;
      case AUTO_ZERO_WAIT: msg = "AUTO: zeroing..."; col = COL_DIM; break;
      default: break;
    }
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(col);
    spr.drawString(msg, 10, 158);
  } else {
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString(a.sensorOk ? "tap START to feed, TARE to zero"
                              : "no sensor, simulated data",
                    10, 158);
  }

  bool run = active(a.st);
  drawKey(W_BTN1_X, W_BTN_Y, W_BTN1_W, W_BTN_H, run ? "STOP" : "START",
          a.pressed == AC_START_STOP);
  drawKey(W_BTN2_X, W_BTN_Y, W_BTN2_W, W_BTN_H, "TARE", a.pressed == AC_TARE);
  drawKey(W_BTN3_X, W_BTN_Y, W_BTN3_W, W_BTN_H, a.autoMode ? "AUTO ON" : "AUTO OFF",
          a.pressed == AC_AUTO_TOGGLE, 2, a.autoMode);
}

void Ui::drawKey(int x, int y, int w, int h, const char* label, bool pressed, uint8_t font,
                 bool active) {
  if (pressed) {
    spr.fillRoundRect(x, y, w, h, 10, COL_BLUE);
    spr.setTextColor(TFT_BLACK);
  } else if (active) {
    spr.fillRoundRect(x, y, w, h, 10, COL_GREEN);
    spr.drawRoundRect(x, y, w, h, 10, COL_GREEN);
    spr.setTextColor(TFT_BLACK);
  } else {
    spr.fillRoundRect(x, y, w, h, 10, COL_BAR);
    spr.drawRoundRect(x, y, w, h, 10, COL_FRAME);
    spr.setTextColor(COL_TEXT);
  }
  spr.setTextFont(font);
  spr.setTextDatum(MC_DATUM);
  spr.drawString(label, x + w / 2, y + h / 2);
}

void Ui::drawRow(const char* label, const char* value, int y, uint16_t color) {
  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(label, 10, y);
  spr.setTextDatum(TR_DATUM);
  spr.setTextColor(color);
  spr.drawString(value, 310, y);
}

// ---------------- 预设页 ----------------
void Ui::drawPresets(const AppState& a) {
  chrome(a, "PRESETS");

  char buf[16];
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 3; c++) {
      int i = r * 3 + c;
      int x = TILE_X[c], y = PRE_Y[r];
      bool cur = !a.presetEditMode && fabsf(a.cfg.target - a.presets[i]) < 0.01f;

      spr.fillRoundRect(x, y, TILE_W, PRE_H, 10, COL_BAR);
      uint16_t frame = a.presetEditMode ? COL_AMBER : (cur ? COL_GREEN : COL_FRAME);
      spr.drawRoundRect(x, y, TILE_W, PRE_H, 10, frame);

      spr.setTextFont(1);
      spr.setTextDatum(TL_DATUM);
      spr.setTextColor(COL_DIM);
      snprintf(buf, sizeof(buf), "%d", i + 1);
      spr.drawString(buf, x + 6, y + 5);
      spr.setTextDatum(TR_DATUM);
      spr.drawString("g", x + TILE_W - 6, y + 5);

      fmtWeight(buf, sizeof(buf), a.presets[i]);
      spr.setTextDatum(MC_DATUM);
      spr.setTextColor(cur ? COL_GREEN : COL_TEXT);
      spr.setTextFont(4);
      if (spr.textWidth(buf) > TILE_W - 8) spr.setTextFont(2);  // 长小数降字号避免溢出
      spr.drawString(buf, x + TILE_W / 2, y + PRE_H / 2 + 4);

      if (cur) {
        spr.setTextFont(1);
        spr.setTextColor(COL_GREEN);
        spr.drawString("ACTIVE", x + TILE_W / 2, y + PRE_H - 10);
      } else if (a.presetEditMode) {
        spr.setTextFont(1);
        spr.setTextColor(COL_AMBER);
        spr.drawString("EDIT", x + TILE_W / 2, y + PRE_H - 10);
      }
    }
  }

  drawKey(10, 190, 100, 36, a.presetEditMode ? "DONE" : "EDIT",
          a.pressed == AC_PRESETS_EDIT || a.presetEditMode);

  spr.setTextFont(1);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(a.presetEditMode ? COL_AMBER : COL_DIM);
  spr.drawString(a.presetEditMode ? "tap a preset to edit" : "tap a preset to set target", 216, 208);
}

// ---------------- 校准页 ----------------
void Ui::drawCalib(const AppState& a) {
  chrome(a, "CALIB");

  char buf[32];
  bool cal = a.sensorOk && a.scale > 0;

  // 大字实时重量 (g): 放砝码后可直接看读数
  if (!a.sensorOk) {
    spr.setTextFont(6);
    spr.setTextDatum(MR_DATUM);
    spr.setTextColor(COL_RED);
    spr.drawString("NO DATA", 300, 56);
  } else if (a.scale <= 0) {
    spr.setTextFont(6);
    spr.setTextDatum(MR_DATUM);
    spr.setTextColor(COL_AMBER);
    spr.drawString("UNCAL", 300, 56);
  } else {
    spr.setTextFont(7);
    spr.setTextDatum(MR_DATUM);
    spr.setTextColor(COL_TEXT);
    spr.drawFloat(a.deepWeight, 2, 214, 56);
    spr.setTextFont(4);
    spr.setTextDatum(ML_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString("g", 222, 62);
  }

  // 左侧: 实时重量标签 + 稳定状态
  spr.setTextFont(1);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("LIVE WEIGHT", 10, 34);

  const char* stTxt;
  uint16_t stCol;
  if (!a.sensorOk) {
    stTxt = "NO SENSOR";
    stCol = COL_RED;
  } else if (a.scale <= 0) {
    stTxt = "NO SCALE";
    stCol = COL_AMBER;
  } else if (a.settled) {
    stTxt = "SETTLED";
    stCol = COL_GREEN;
  } else {
    stTxt = "WAIT";
    stCol = COL_DIM;
  }
  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(stCol);
  spr.drawString(stTxt, 10, 52);

  // 与标定砝码的差值 (未标定时显示原始差值 counts)
  float delta = a.filt - (float)a.offset;
  float diff = a.deepWeight - a.calWeight;
  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(cal ? "DIFF vs CAL W" : "RAW DELTA", 10, 92);

  spr.setTextFont(4);
  spr.setTextDatum(TR_DATUM);
  if (cal) {
    bool inTol = fabsf(diff) <= a.cfg.tol;
    snprintf(buf, sizeof(buf), "%+.2f g", diff);
    spr.setTextColor(inTol ? COL_GREEN : COL_AMBER);
  } else {
    snprintf(buf, sizeof(buf), "%.0f cnt", delta);
    spr.setTextColor(COL_TEXT);
  }
  spr.drawString(buf, 310, 84);

  // 标定砝码重量
  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("CAL W g", 10, CAL_W_ROW_Y + 9);

  spr.setTextFont(4);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_TEXT);
  snprintf(buf, sizeof(buf), "%.2f", a.calWeight);
  spr.drawString(buf, 196, CAL_W_ROW_Y + 17);

  drawKey(204, CAL_W_ROW_Y, 102, CFG_H, "SET", a.pressed == AC_CALW_SET);

  // 四键: ZERO / AUTO / SPAN / CLEAR, 每键 69 宽间隔 8
  drawKey(10, CAL_BTN_Y, 69, CAL_BTN_H, "ZERO", a.pressed == AC_ZERO);
  drawKey(87, CAL_BTN_Y, 69, CAL_BTN_H, "AUTO",
          a.autoCalState != 0 || a.pressed == AC_AUTO_CAL);
  drawKey(164, CAL_BTN_Y, 69, CAL_BTN_H, "SPAN", a.pressed == AC_SPAN);
  drawKey(241, CAL_BTN_Y, 69, CAL_BTN_H, "CLEAR", a.pressed == AC_CAL_RESET);

  // 底部一行: 原始/零点/系数/漂移备查
  snprintf(buf, sizeof(buf), "RAW %ld  OFF %ld  S %.1f  D %.3f", (long)a.raw, (long)a.offset,
           a.scale, a.driftG);
  spr.setTextFont(1);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString(buf, 10, 204);

  // 操作提示: 自动校准进行中优先显示其状态
  if (a.autoCalState != 0) {
    spr.setTextFont(2);
    spr.setTextDatum(TL_DATUM);
    if (a.autoCalState == 3) {
      uint32_t elapsed = millis() - a.autoCalStart;
      uint32_t leftMs = elapsed < AUTO_CAL_MS ? AUTO_CAL_MS - elapsed : 0;
      snprintf(buf, sizeof(buf), "AUTO avg %.1f s", leftMs / 1000.0f);
      spr.setTextColor(COL_CYAN);
    } else if (a.autoCalState == 2) {
      uint32_t elapsed = (millis() - a.autoCalStart) / 1000;
      snprintf(buf, sizeof(buf), "AUTO settle %lu s", (unsigned long)elapsed);
      spr.setTextColor(COL_AMBER);
    } else {
      snprintf(buf, sizeof(buf), "AUTO: place %.2f g", a.calWeight);
      spr.setTextColor(COL_AMBER);
    }
    spr.drawString(buf, 10, 218);
    return;
  }

  // 操作提示: 负数说明零点是在有负载时采的, 需重做 ZERO
  const char* hint;
  uint16_t hcol;
  if (delta < -200.0f) {
    hint = "redo ZERO, unload first";
    hcol = COL_RED;
  } else if (cal) {
    if (a.weight < a.calWeight * 0.5f) {
      snprintf(buf, sizeof(buf), "place %.2f g weight", a.calWeight);
      hint = buf;
      hcol = COL_DIM;
    } else if (!a.settled) {
      hint = "settling, wait stable";
      hcol = COL_AMBER;
    } else if (fabsf(diff) <= a.cfg.tol) {
      hint = "SPAN ready";
      hcol = COL_GREEN;
    } else {
      snprintf(buf, sizeof(buf), "adjust to %.2f g", a.calWeight);
      hint = buf;
      hcol = COL_AMBER;
    }
  } else if (delta >= 200.0f) {
    if (!a.settled) {
      hint = "settling, wait stable";
      hcol = COL_AMBER;
    } else {
      hint = "SPAN ready";
      hcol = COL_GREEN;
    }
  } else {
    hint = "load cal weight";
    hcol = COL_DIM;
  }

  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(hcol);
  spr.drawString(hint, 10, 218);
}

// ---------------- 砝码重量输入 ----------------
void Ui::drawCalW(const AppState& a) {
  bool presetPage = (a.page == PG_PRESETW);
  if (presetPage) {
    char title[16];
    snprintf(title, sizeof(title), "PRESET %u g", (unsigned)(a.presetIdx + 1));
    chrome(a, title);
  } else {
    chrome(a, "CAL WEIGHT");
  }

  const char* ibuf = presetPage ? a.presetBuf : a.calBuf;

  // 输入框
  spr.fillRoundRect(10, 34, 300, 40, 8, COL_BAR);
  spr.drawRoundRect(10, 34, 300, 40, 8, COL_FRAME);
  spr.setTextFont(7);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString(ibuf[0] ? ibuf : "0", 262, 54);
  spr.setTextFont(4);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("g", 268, 58);

  // 数字键盘 3x4
  static const char* keys[12] = {"1", "2", "3", "4", "5", "6",
                                 "7", "8", "9", ".", "0", "DEL"};
  for (int i = 0; i < 12; i++) {
    int r = i / 3, c = i % 3;
    Action act;
    if (i < 9) act = (Action)(AC_K1 + i);
    else if (i == 9) act = AC_KDOT;
    else if (i == 10) act = AC_K0;
    else act = AC_KDEL;
    drawKey(10 + c * 65, 88 + r * 38, 60, 34, keys[i], a.pressed == act);
  }

  drawKey(215, 88, 95, 76, "OK", a.pressed == AC_KOK, 4);
  drawKey(215, 172, 95, 64, "CANCEL", a.pressed == AC_KCANCEL, 2);
}

// ---------------- SETTINGS 二级菜单（5 个子菜单按钮） ----------------
void Ui::drawSettingsHub(const AppState& a) {
  chrome(a, "SETTINGS");

  static const char* labels[5] = {"PARAMETERS", "STATS", "SENSOR", "SYSTEM", "WIFI"};
  static const Action acts[5] = {AC_OPEN_PARAMS, AC_OPEN_STATS, AC_OPEN_SENSOR, AC_OPEN_SYSTEM,
                                 AC_OPEN_WIFI};
  for (int i = 0; i < 5; i++) {
    int y = 34 + i * 40;
    drawKey(10, y, 300, 36, labels[i], a.pressed == acts[i]);
  }
}

// ---------------- 参数页 ----------------
void Ui::drawSettings(const AppState& a) {
  chrome(a, "PARAMETERS");

  static const char* names[4] = {"TGT g", "TOL g", "FINE g", "SETTLE ms"};
  char vals[4][16];
  snprintf(vals[0], 16, "%.2f", a.cfg.target);
  snprintf(vals[1], 16, "%.2f", a.cfg.tol);
  snprintf(vals[2], 16, "%.1f", a.cfg.coarseOff);
  snprintf(vals[3], 16, "%+d", (int)a.cfg.settleMs);

  for (int i = 0; i < 4; i++) {
    int y = CFG_Y[i];

    spr.fillRoundRect(6, y, 308, SET_ROW_H, 6, COL_BAR);
    spr.drawRoundRect(6, y, 308, SET_ROW_H, 6, COL_FRAME);

    spr.setTextFont(1);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString(names[i], 12, y + 13);

    spr.setTextFont(4);
    spr.setTextDatum(MR_DATUM);
    spr.setTextColor(COL_TEXT);
    spr.drawString(vals[i], 196, y + 18);

    drawKey(204, y, 48, SET_ROW_H, "-", a.pressed == (Action)(AC_TGT_DEC + i * 2), 2);
    drawKey(258, y, 48, SET_ROW_H, "+", a.pressed == (Action)(AC_TGT_DEC + i * 2 + 1), 2);
  }

  drawKey(10, 204, 140, 32, "DEFAULTS", a.pressed == AC_DEFAULTS);

  spr.setTextFont(1);
  spr.setTextDatum(TR_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("auto-saved to NVS", 312, 216);
}

// ---------------- 统计页 ----------------
void Ui::drawStats(const AppState& a) {
  chrome(a, "STATS");

  char buf[24];
  const Stats& s = a.stats;

  spr.setTextFont(2);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("BATCH DONE", 10, 46);
  spr.drawString("PASS / OVER", 10, 84);
  spr.drawString("AVG WEIGHT", 10, 122);

  spr.setTextFont(4);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_TEXT);
  snprintf(buf, sizeof(buf), "%u", s.done);
  spr.drawString(buf, 310, 52);

  snprintf(buf, sizeof(buf), "%u / %u", s.pass, s.over);
  spr.setTextColor(s.over ? COL_AMBER : COL_TEXT);
  spr.drawString(buf, 310, 90);

  float avg = s.done ? s.sum / s.done : 0.0f;
  snprintf(buf, sizeof(buf), "%.2f g", avg);
  spr.setTextColor(COL_TEXT);
  spr.drawString(buf, 310, 128);

  spr.setTextFont(1);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("PASS RATE", 10, 160);

  spr.fillRect(10, 172, 300, 14, COL_BAR);
  spr.drawRect(10, 172, 300, 14, COL_FRAME);
  float pr = s.done ? (float)s.pass / s.done : 0.0f;
  int pw = (int)(pr * 298);
  if (pw > 0) spr.fillRect(11, 173, pw, 12, COL_GREEN);

  snprintf(buf, sizeof(buf), "%u%%", (unsigned)(pr * 100 + 0.5f));
  spr.setTextFont(2);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString(buf, 306, 179);

  drawKey(10, 196, 140, 38, "RESET", a.pressed == AC_STATS_RESET);

  if (s.last > 0) {
    spr.setTextFont(2);
    spr.setTextDatum(TR_DATUM);
    spr.setTextColor(COL_DIM);
    snprintf(buf, sizeof(buf), "last %.2f g", s.last);
    spr.drawString(buf, 310, 206);
  }
}

// ---------------- 传感器页 ----------------
void Ui::drawSensor(const AppState& a) {
  chrome(a, "SENSOR");

  char buf[32];
  if (a.sensorOk) snprintf(buf, sizeof(buf), "OK %u/s", a.rateHz);
  else snprintf(buf, sizeof(buf), "NO DATA");
  drawRow("STATUS", buf, 34, a.sensorOk ? COL_GREEN : COL_RED);

  snprintf(buf, sizeof(buf), "%ld", (long)a.raw);
  drawRow("RAW", buf, 55, COL_TEXT);

  snprintf(buf, sizeof(buf), "%.0f", a.filt);
  drawRow("FILTERED", buf, 76, COL_TEXT);

  if (a.sensorOk) snprintf(buf, sizeof(buf), "%.2f g", a.weight);
  else snprintf(buf, sizeof(buf), "--");
  drawRow("WEIGHT", buf, 97, a.sensorOk ? COL_TEXT : COL_DIM);

  snprintf(buf, sizeof(buf), "%.3f g", a.noiseG);
  drawRow("NOISE PP", buf, 118, a.stable ? COL_GREEN : COL_TEXT);

  drawRow("STABLE", a.stable ? "YES" : "NO", 139, a.stable ? COL_GREEN : COL_AMBER);

  drawKey(10, SEN_BTN_Y, 140, SEN_BTN_H, "ZERO", a.pressed == AC_ZERO);
  drawKey(160, SEN_BTN_Y, 140, SEN_BTN_H, "OUT 3s", a.pressed == AC_OUT_TEST);

  // 输出状态指示
  spr.fillCircle(310, SEN_BTN_Y + 22, 6, a.dispense ? COL_GREEN : COL_OFF);
  spr.setTextFont(1);
  spr.setTextDatum(TL_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("DT=35 SCK=27 OUT=22  cell 200g", 10, 222);
}

// ---------------- 系统页 / 称量数据记录 ----------------
void Ui::drawSystem(const AppState& a) {
  char buf[24];

  // 称量数据记录视图: 最新 1024 条(存 LittleFS), 可上下滚动,
  // 显示断开瞬间重量、断开 5 s 后最终重量、差值与本次 FEED 平均流量
  if (a.sysLogView) {
    int n = (int)a.logCount;
    int sc = (int)a.logScroll;

    char title[28];
    if (n == 0) snprintf(title, sizeof(title), "DATA LOG 0/0");
    else {
      int last = sc + (int)a.logShown;
      if (last > n) last = n;
      snprintf(title, sizeof(title), "DATA LOG %d-%d/%d", sc + 1, last, n);
    }
    chrome(a, title);

    spr.setTextFont(1);
    spr.setTextColor(COL_DIM);
    spr.setTextDatum(TL_DATUM);
    spr.drawString("#", 6, 35);
    spr.drawString("ST", 36, 35);
    spr.setTextDatum(TR_DATUM);
    spr.drawString("CUT g", 104, 35);
    spr.drawString("FINAL g", 162, 35);
    spr.drawString("DIFF g", 220, 35);
    spr.drawString("AVG g/s", 310, 35);

    if (n == 0) {
      spr.setTextFont(2);
      spr.setTextDatum(MC_DATUM);
      spr.setTextColor(COL_DIM);
      spr.drawString("no batch records yet", 160, 110);
    } else {
      for (int row = 0; row < (int)a.logShown && row < LOG_ROWS; row++) {
        const BatchRecord& r = a.logs[row];
        int y = 52 + row * 19;

        const char* stTxt;
        uint16_t stCol;
        switch (r.result & 3) {
          case 1: stTxt = "OV"; stCol = COL_RED; break;
          case 2: stTxt = "ST"; stCol = COL_AMBER; break;
          case 3: stTxt = "TO"; stCol = COL_AMBER; break;
          default: stTxt = "OK"; stCol = COL_GREEN; break;
        }

        spr.setTextFont(2);
        spr.setTextDatum(TL_DATUM);
        spr.setTextColor(COL_DIM);
        snprintf(buf, sizeof(buf), "#%u", (unsigned)r.seq);
        spr.drawString(buf, 6, y);
        spr.setTextColor(stCol);
        spr.drawString(stTxt, 36, y);

        spr.setTextDatum(TR_DATUM);
        spr.setTextColor(COL_TEXT);
        snprintf(buf, sizeof(buf), "%.2f", r.cutWeight);
        spr.drawString(buf, 104, y);

        if (r.finalDone) {
          snprintf(buf, sizeof(buf), "%.2f", r.finalWeight);
          spr.setTextColor(COL_TEXT);
        } else if (a.pendingSeq != 0 && r.seq == a.pendingSeq) {
          snprintf(buf, sizeof(buf), "...");
          spr.setTextColor(COL_AMBER);
        } else {
          snprintf(buf, sizeof(buf), "--");
          spr.setTextColor(COL_DIM);
        }
        spr.drawString(buf, 162, y);

        if (r.finalDone) {
          float d = r.finalWeight - r.cutWeight;
          snprintf(buf, sizeof(buf), "%+.2f", d);
          spr.setTextColor(fabsf(d) <= a.cfg.tol ? COL_DIM : COL_AMBER);
        } else {
          snprintf(buf, sizeof(buf), "--");
          spr.setTextColor(COL_DIM);
        }
        spr.drawString(buf, 220, y);

        // 本次 FEED 平均流量 g/s: 有流量数据用青色, 旧记录(0.00)用暗灰
        snprintf(buf, sizeof(buf), "%.2f", r.flowAvg);
        spr.setTextColor(r.flowAvg > 0.0f ? COL_CYAN : COL_DIM);
        spr.drawString(buf, 310, y);
      }
    }

    // 底部: 返回 / 上滚(较新) / 下滚(较早) / 清空
    drawKey(6, 208, 70, 28, "<<INFO", a.pressed == AC_SYS_TOGGLE, 2);
    drawKey(80, 208, 68, 28, "UP", a.pressed == AC_SYS_UP, 2);
    drawKey(152, 208, 70, 28, "DOWN", a.pressed == AC_SYS_DOWN, 2);
    drawKey(226, 208, 88, 28, a.logClearArmedUntil && (int32_t)(a.logClearArmedUntil - millis()) > 0
                                        ? "SURE?"
                                        : "CLEAR",
            a.pressed == AC_LOG_CLEAR, 2);
    return;
  }

  chrome(a, "SYSTEM");

  uint32_t up = (millis() - a.bootMs) / 1000;
  char uptime[16];
  snprintf(uptime, sizeof(uptime), "%02u:%02u:%02u", (unsigned)(up / 3600),
           (unsigned)(up / 60 % 60), (unsigned)(up % 60));

  char mac[20];
  uint64_t m = ESP.getEfuseMac();
  snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X", (uint8_t)(m >> 40),
           (uint8_t)(m >> 32), (uint8_t)(m >> 24), (uint8_t)(m >> 16), (uint8_t)(m >> 8),
           (uint8_t)m);

  char flash[16];
  snprintf(flash, sizeof(flash), "%u KB", (unsigned)(ESP.getFlashChipSize() / 1024));

  char heap[16];
  snprintf(heap, sizeof(heap), "%u KB", (unsigned)(ESP.getFreeHeap() / 1024));

  static const char* names[11] = {"FIRMWARE", "BOARD",     "CHIP",  "MAC",        "FLASH",
                                  "FREE HEAP", "UPTIME",   "TOUCH", "SENSOR",     "LOAD CELL",
                                  "OTA IP"};
  const char* vals[11] = {FW_VERSION_STR,
                          "ESP32-2432S028R",
                          ESP.getChipModel(),
                          mac,
                          flash,
                          heap,
                          uptime,
                          a.touchOk ? "XPT2046 OK" : "FAIL",
                          a.sensorOk ? "HX711 OK" : "NO DATA",
                          "200 g / 0.03%",
                          a.wifiOk ? a.ip : "NO WIFI"};

  for (int i = 0; i < 11; i++) {
    int y = 30 + i * 16;
    spr.setTextFont(2);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString(names[i], 10, y);

    spr.setTextDatum(TR_DATUM);
    if (i == 10) spr.setTextColor(a.wifiOk ? COL_GREEN : COL_DIM);
    else spr.setTextColor(COL_TEXT);
    spr.drawString(vals[i], 310, y);
  }

  drawKey(206, 208, 104, 28, "LOG >>", a.pressed == AC_SYS_TOGGLE, 2);
}

// ---------------- WiFi 页 ----------------
void Ui::drawWifi(const AppState& a) {
  chrome(a, "WIFI");

  const char* st;
  uint16_t sc;
  switch (a.wifiState) {
    case 1: st = "CONNECTING..."; sc = COL_AMBER; break;
    case 2: st = "CONNECTED"; sc = COL_GREEN; break;
    case 3: st = "FAILED"; sc = COL_RED; break;
    default: st = "DISCONNECTED"; sc = COL_DIM; break;
  }
  drawRow("STATUS", st, 32, sc);
  drawRow("SSID", a.wifiSsid[0] ? a.wifiSsid : "-", 52, COL_TEXT);
  drawRow("IP", a.wifiOk ? a.ip : "-", 72, a.wifiOk ? COL_GREEN : COL_DIM);

  if (a.wifiNetCount == 0) {
    spr.setTextFont(2);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(a.wifiScanning ? COL_AMBER : COL_DIM);
    spr.drawString(a.wifiScanning ? "scanning..." : "no networks, tap SCAN", 10, 100);
  } else {
    for (int i = 0; i < a.wifiNetCount && i < 5; i++) {
      int y = 96 + i * 20;
      bool act = (a.pressed == (Action)(AC_WIFI_NET0 + i));
      if (act) spr.fillRoundRect(6, y - 2, 308, 19, 4, COL_BLUE);

      char ssid[24];
      snprintf(ssid, sizeof(ssid), "%.22s", a.wifiNets[i].ssid);
      spr.setTextFont(2);
      spr.setTextDatum(TL_DATUM);
      spr.setTextColor(act ? TFT_BLACK : COL_TEXT);
      spr.drawString(ssid, 10, y);

      char rbuf[8];
      snprintf(rbuf, sizeof(rbuf), "%d", a.wifiNets[i].rssi);
      spr.setTextDatum(TR_DATUM);
      spr.setTextColor(act ? TFT_BLACK : COL_DIM);
      spr.drawString(rbuf, 310, y);
    }
  }

  drawKey(10, 196, 92, 38, "SCAN", a.pressed == AC_WIFI_SCAN, 2);
  drawKey(108, 196, 96, 38, "MANUAL", a.pressed == AC_WIFI_MANUAL, 2);
  drawKey(210, 196, 100, 38, "FORGET", a.pressed == AC_WIFI_FORGET, 2);
}

// ---------------- 文本键盘页 ----------------
void Ui::drawKb(const AppState& a) {
  chrome(a, a.kbMode == 0 ? "WIFI SSID" : "WIFI PASS");

  // 输入框（显示尾部最多 34 字符）
  spr.fillRoundRect(6, 32, 308, 30, 6, COL_BAR);
  spr.drawRoundRect(6, 32, 308, 30, 6, COL_FRAME);

  char show[40];
  if (a.kbLen > 34) snprintf(show, sizeof(show), "%s", a.kbBuf + (a.kbLen - 34));
  else snprintf(show, sizeof(show), "%s", a.kbBuf);

  spr.setTextFont(2);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString(show, 12, 47);
  int tw = spr.textWidth(show);
  spr.drawFastVLine(14 + tw, 37, 20, COL_GREEN);

  // 字符键 4 行 x 10 列
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 10; c++) {
      char ch = kbChar((uint8_t)r, (uint8_t)c, a.kbShift);
      char label[2] = {ch, 0};
      bool act = (a.pressed == (Action)(AC_KEY_BASE + (uint8_t)ch));
      drawKey(10 + c * 30, 66 + r * 34, 28, 32, label, act, 4);
    }
  }

  drawKey(6, 202, 74, 32, a.kbShift ? "SHIFT*" : "SHIFT", a.pressed == AC_KB_SHIFT, 2);
  drawKey(84, 202, 74, 32, "DEL", a.pressed == AC_KB_DEL, 2);
  drawKey(162, 202, 72, 32, "CANCEL", a.pressed == AC_KB_CANCEL, 2);
  drawKey(238, 202, 76, 32, "OK", a.pressed == AC_KB_OK, 2);
}

// ---------------- 命中测试 ----------------
Action Ui::hitTest(const AppState& a, int16_t x, int16_t y) const {
  const Page p = a.page;
  if (p != PG_MENU && x >= 4 && x <= 80 && y >= 2 && y <= 28) return AC_BACK;

  switch (p) {
    case PG_MENU:
      for (int i = 0; i < 4; i++) {
        int c = i % 2, r = i / 2;
        if (x >= MT_X[c] && x <= MT_X[c] + MT_W && y >= MT_Y[r] && y <= MT_Y[r] + MT_H) {
          return (Action)(AC_OPEN_WEIGH + i);
        }
      }
      break;

    case PG_WEIGH:
      if (y >= W_BTN_Y && y <= W_BTN_Y + W_BTN_H) {
        if (x >= W_BTN1_X && x <= W_BTN1_X + W_BTN1_W) return AC_START_STOP;
        if (x >= W_BTN2_X && x <= W_BTN2_X + W_BTN2_W) return AC_TARE;
        if (x >= W_BTN3_X && x <= W_BTN3_X + W_BTN3_W) return AC_AUTO_TOGGLE;
      }
      break;

    case PG_PRESETS:
      for (int r = 0; r < 2; r++)
        for (int c = 0; c < 3; c++)
          if (x >= TILE_X[c] && x <= TILE_X[c] + TILE_W && y >= PRE_Y[r] && y <= PRE_Y[r] + PRE_H)
            return (Action)(AC_PRESET_0 + r * 3 + c);
      if (x >= 10 && x <= 110 && y >= 190 && y <= 226) return AC_PRESETS_EDIT;
      break;

    case PG_CALIB:
      if (y >= CAL_BTN_Y && y <= CAL_BTN_Y + CAL_BTN_H) {
        if (x >= 10 && x <= 79) return AC_ZERO;
        if (x >= 87 && x <= 156) return AC_AUTO_CAL;
        if (x >= 164 && x <= 233) return AC_SPAN;
        if (x >= 241 && x <= 310) return AC_CAL_RESET;
      }
      if (y >= CAL_W_ROW_Y && y <= CAL_W_ROW_Y + CFG_H) {
        if (x >= 204 && x <= 306) return AC_CALW_SET;
      }
      break;

    case PG_SETTINGS: {
      static const Action hubActs[5] = {AC_OPEN_PARAMS, AC_OPEN_STATS, AC_OPEN_SENSOR,
                                        AC_OPEN_SYSTEM, AC_OPEN_WIFI};
      for (int i = 0; i < 5; i++) {
        int y0 = 34 + i * 40;
        if (x >= 10 && x <= 310 && y >= y0 && y <= y0 + 36) return hubActs[i];
      }
      break;
    }

    case PG_PARAMS:
      for (int i = 0; i < 4; i++) {
        int ry = CFG_Y[i];
        if (y >= ry && y <= ry + SET_ROW_H) {
          if (x >= 204 && x <= 252) return (Action)(AC_TGT_DEC + i * 2);
          if (x >= 258 && x <= 306) return (Action)(AC_TGT_DEC + i * 2 + 1);
        }
      }
      if (x >= 10 && x <= 150 && y >= 204 && y <= 236) return AC_DEFAULTS;
      break;

    case PG_STATS:
      if (x >= 10 && x <= 150 && y >= 196 && y <= 234) return AC_STATS_RESET;
      break;

    case PG_SENSOR:
      if (x >= 10 && x <= 150 && y >= SEN_BTN_Y && y <= SEN_BTN_Y + SEN_BTN_H) return AC_ZERO;
      if (x >= 160 && x <= 300 && y >= SEN_BTN_Y && y <= SEN_BTN_Y + SEN_BTN_H) return AC_OUT_TEST;
      break;

    case PG_SYSTEM:
      if (a.sysLogView) {
        if (y >= 208 && y <= 236) {
          if (x >= 6 && x <= 76) return AC_SYS_TOGGLE;
          if (x >= 80 && x <= 148) return AC_SYS_UP;
          if (x >= 152 && x <= 222) return AC_SYS_DOWN;
          if (x >= 226 && x <= 314) return AC_LOG_CLEAR;
        }
      } else if (x >= 206 && x <= 310 && y >= 208 && y <= 236) {
        return AC_SYS_TOGGLE;
      }
      break;

    case PG_CALW:
    case PG_PRESETW:
      for (int i = 0; i < 12; i++) {
        int r = i / 3, c = i % 3;
        int kx = 10 + c * 65, ky = 88 + r * 38;
        if (x >= kx && x <= kx + 60 && y >= ky && y <= ky + 34) {
          if (i < 9) return (Action)(AC_K1 + i);
          if (i == 9) return AC_KDOT;
          if (i == 10) return AC_K0;
          return AC_KDEL;
        }
      }
      if (x >= 215 && x <= 310 && y >= 88 && y <= 164) return AC_KOK;
      if (x >= 215 && x <= 310 && y >= 172 && y <= 236) return AC_KCANCEL;
      break;

    case PG_WIFI:
      for (int i = 0; i < a.wifiNetCount && i < 5; i++) {
        int ry = 96 + i * 20;
        if (x >= 6 && x <= 314 && y >= ry - 2 && y <= ry + 17)
          return (Action)(AC_WIFI_NET0 + i);
      }
      if (y >= 196 && y <= 234) {
        if (x >= 10 && x <= 102) return AC_WIFI_SCAN;
        if (x >= 108 && x <= 204) return AC_WIFI_MANUAL;
        if (x >= 210 && x <= 310) return AC_WIFI_FORGET;
      }
      break;

    case PG_KB:
      for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 10; c++) {
          int kx = 10 + c * 30, ky = 66 + r * 34;
          if (x >= kx && x <= kx + 28 && y >= ky && y <= ky + 32) {
            char ch = kbChar((uint8_t)r, (uint8_t)c, a.kbShift);
            if (ch != 0) return (Action)(AC_KEY_BASE + (uint8_t)ch);
          }
        }
      }
      if (y >= 202 && y <= 234) {
        if (x >= 6 && x <= 80) return AC_KB_SHIFT;
        if (x >= 84 && x <= 158) return AC_KB_DEL;
        if (x >= 162 && x <= 234) return AC_KB_CANCEL;
        if (x >= 238 && x <= 314) return AC_KB_OK;
      }
      break;

    default: break;
  }
  return AC_NONE;
}
