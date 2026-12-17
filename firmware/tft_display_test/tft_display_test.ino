/*
 * TTGO T-Display 1.14" 点屏自检
 * 屏幕: ST7789V 135x240, 驱动: TFT_eSPI
 * 内容: 色条 + 芯片信息 + 动画计时, 用来验证 SPI 接线、颜色顺序、屏幕偏移
 */
#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite spr = TFT_eSprite(&tft);

uint32_t frame = 0;
uint32_t lastMs = 0;
uint32_t fps = 0;

void drawStatic() {
  tft.fillScreen(TFT_BLACK);

  // 顶部四条色带: 红 绿 蓝 白, 用于检查 RGB/BGR 顺序与颜色是否正常
  const uint16_t colors[4] = {TFT_RED, TFT_GREEN, TFT_BLUE, TFT_WHITE};
  int barW = tft.width() / 4;
  for (int i = 0; i < 4; i++) {
    tft.fillRect(i * barW, 0, barW, 20, colors[i]);
  }

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(TL_DATUM);

  tft.drawString("TTGO T-Display 1.14", 4, 28, 2);
  tft.drawString("ST7789 135x240", 4, 46, 2);

  char buf[48];
  snprintf(buf, sizeof(buf), "%dx%d rot%d", tft.width(), tft.height(), 1);
  tft.drawString(buf, 4, 64, 2);

  uint64_t mac = ESP.getEfuseMac();
  snprintf(buf, sizeof(buf), "MAC %04X%08X", (uint16_t)(mac >> 32), (uint32_t)mac);
  tft.drawString(buf, 4, 82, 2);

  // 底部 16 级灰阶, 检查对比度与位深
  for (int i = 0; i < 16; i++) {
    uint8_t v = i * 17;
    tft.fillRect(i * tft.width() / 16, tft.height() - 24, tft.width() / 16 + 1, 24,
                 tft.color565(v, v, v));
  }
  tft.drawRect(0, 0, tft.width(), tft.height(), TFT_DARKGREY);
}

void setup() {
  Serial.begin(115200);
  delay(300);

  tft.init();
  tft.setRotation(1);          // 横屏 240x135
  tft.fillScreen(TFT_BLACK);
  drawStatic();

  // 串口回显, 用于在电脑端确认固件已正常运行
  Serial.printf("TFT_eSPI OK: %dx%d, rotation=%d\n", tft.width(), tft.height(), tft.getRotation());
  Serial.printf("chip=%s cores=%d flash=%u MB\n", ESP.getChipModel(), ESP.getChipCores(),
                ESP.getFlashChipSize() / (1024 * 1024));
  Serial.println("display test running");

  spr.setColorDepth(8);
  spr.createSprite(70, 18);
  spr.fillSprite(TFT_BLACK);

  lastMs = millis();
}

void loop() {
  // 每秒刷新一次运行状态, 画面有变化即说明主循环正常
  frame++;
  if (millis() - lastMs >= 1000) {
    fps = frame;
    frame = 0;
    lastMs = millis();

    char buf[32];
    spr.fillSprite(TFT_BLACK);
    spr.setTextColor(TFT_YELLOW, TFT_BLACK);
    spr.drawString(String(fps) + " loop/s", 2, 2, 2);
    spr.pushSprite(tft.width() - 72, 104);

    // 右下角小方块颜色轮转
    static uint8_t c = 0;
    tft.fillRect(tft.width() - 16, tft.height() - 44, 12, 12,
                 c++ % 2 ? TFT_ORANGE : TFT_PURPLE);
  }
  delay(1);
}
