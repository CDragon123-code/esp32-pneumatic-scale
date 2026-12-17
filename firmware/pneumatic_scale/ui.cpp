#include "ui.h"

namespace {

// 配色（RGB565）
const uint16_t COL_BG = 0x0000;     // 背景黑
const uint16_t COL_BAR = 0x18C3;    // 顶栏深灰
const uint16_t COL_FRAME = 0x39E7;  // 边框
const uint16_t COL_DIM = 0x7BEF;    // 次要文字
const uint16_t COL_TEXT = 0xFFFF;   // 主文字
const uint16_t COL_GREEN = 0x07E0;
const uint16_t COL_AMBER = 0xFD20;
const uint16_t COL_RED = 0xF800;
const uint16_t COL_BLUE = 0x04DF;
const uint16_t COL_OFF = 0x2104;    // 熄灭指示

const char* stateText(ScaleState s) {
  switch (s) {
    case ST_READY: return "READY";
    case ST_COARSE: return "COARSE";
    case ST_FINE: return "FINE";
    case ST_DONE: return "DONE";
    case ST_OVER: return "OVER";
    case ST_TARE: return "TARE";
  }
  return "?";
}

uint16_t stateColor(ScaleState s) {
  switch (s) {
    case ST_READY: return COL_TEXT;
    case ST_COARSE: return COL_BLUE;
    case ST_FINE: return COL_AMBER;
    case ST_DONE: return COL_GREEN;
    case ST_OVER: return COL_RED;
    case ST_TARE: return 0x07FF;
  }
  return COL_TEXT;
}

// 重量数字与进度条共用的状态色
uint16_t valueColor(ScaleState s) {
  switch (s) {
    case ST_COARSE: return COL_BLUE;
    case ST_FINE: return COL_AMBER;
    case ST_DONE: return COL_GREEN;
    case ST_OVER: return COL_RED;
    default: return COL_TEXT;
  }
}

}  // namespace

void Ui::begin() {
  tft.init();
  tft.setRotation(1);  // 横屏 240x135
  tft.fillScreen(TFT_BLACK);

  spr.setColorDepth(16);
  if (spr.createSprite(240, 135) == nullptr) {
    Serial.println("[UI] sprite alloc failed");
  }
  spr.setTextWrap(false);
}

void Ui::render(const UiModel& m) {
  spr.fillSprite(COL_BG);
  spr.drawRect(0, 0, 240, 135, COL_FRAME);

  drawTopBar(m);
  drawWeight(m);
  drawBar(m);
  drawInfo(m);
  drawBottom(m);

  spr.pushSprite(0, 0);
}

void Ui::drawTopBar(const UiModel& m) {
  spr.fillRect(1, 1, 238, 20, COL_BAR);

  // 状态徽标
  spr.fillRoundRect(6, 3, 74, 16, 4, stateColor(m.state));
  spr.setTextFont(2);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(TFT_BLACK);
  spr.drawString(stateText(m.state), 43, 11);

  // 气阀指示
  drawValve(96, 11, m.valve1, "1");
  drawValve(118, 11, m.valve2, "2");

  // 批次计数
  char buf[16];
  snprintf(buf, sizeof(buf), "BATCH %03u", m.batch);
  spr.setTextFont(2);
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(COL_TEXT);
  spr.drawString(buf, 233, 11);
}

void Ui::drawValve(int x, int y, bool on, const char* label) {
  spr.fillCircle(x, y, 7, on ? COL_GREEN : COL_OFF);
  spr.drawCircle(x, y, 7, COL_DIM);
  spr.setTextFont(1);
  spr.setTextDatum(MC_DATUM);
  spr.setTextColor(on ? TFT_BLACK : COL_DIM);
  spr.drawString(label, x, y);
}

void Ui::drawWeight(const UiModel& m) {
  spr.setTextFont(7);  // 7 段数码管字体，48px 高
  spr.setTextDatum(MR_DATUM);
  spr.setTextColor(valueColor(m.state));
  spr.drawFloat(m.weight, 2, 194, 52);

  spr.setTextFont(4);
  spr.setTextDatum(ML_DATUM);
  spr.setTextColor(COL_DIM);
  spr.drawString("g", 200, 56);
}

void Ui::drawBar(const UiModel& m) {
  const int x = 6, y = 84, w = 228, h = 10;
  // 满量程取目标值的 1.2 倍，保证超差时仍能看到溢出
  float span = m.target * 1.2f;
  if (span < 1.0f) span = 1.0f;

  spr.fillRect(x, y, w, h, COL_BAR);
  spr.drawRect(x, y, w, h, COL_FRAME);

  float ratio = m.weight / span;
  if (ratio < 0.0f) ratio = 0.0f;
  if (ratio > 1.0f) ratio = 1.0f;
  int fw = (int)(ratio * (w - 2));
  if (fw > 0) {
    uint16_t c = (m.state == ST_READY) ? COL_DIM : valueColor(m.state);
    spr.fillRect(x + 1, y + 1, fw, h - 2, c);
  }

  int inner = w - 2;
  // 容差不画在进度条上: ±0.5 g 在 120 g 量程内不足 1 像素, 会与目标刻度重叠
  // 目标刻度
  int xt = x + 1 + (int)(m.target / span * inner);
  spr.drawFastVLine(xt, y - 4, h + 8, COL_TEXT);
}

void Ui::drawInfo(const UiModel& m) {
  char buf[24];
  spr.setTextFont(2);
  spr.setTextColor(COL_DIM);

  snprintf(buf, sizeof(buf), "TGT %.2f g", m.target);
  spr.setTextDatum(TL_DATUM);
  spr.drawString(buf, 6, 97);

  snprintf(buf, sizeof(buf), "TOL %.2f g", m.tol);
  spr.setTextDatum(TR_DATUM);
  spr.drawString(buf, 233, 97);
}

void Ui::drawBottom(const UiModel& m) {
  char buf[24];
  if (m.state == ST_COARSE || m.state == ST_FINE) {
    // 加料中显示速度与剩余量
    snprintf(buf, sizeof(buf), "FEED %.1f g/s", m.rate);
    spr.setTextFont(2);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_TEXT);
    spr.drawString(buf, 6, 116);

    float togo = m.target - m.weight;
    if (togo < 0) snprintf(buf, sizeof(buf), "OVER %.2f g", -togo);
    else snprintf(buf, sizeof(buf), "TO GO %.2f g", togo);
    spr.setTextDatum(TR_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString(buf, 233, 116);
  } else {
    // 空闲状态显示按键提示
    spr.setTextFont(1);
    spr.setTextDatum(TL_DATUM);
    spr.setTextColor(COL_DIM);
    spr.drawString("IO0 RUN/STOP  IO35 TARE  HOLD=CLR", 6, 120);
  }
}
