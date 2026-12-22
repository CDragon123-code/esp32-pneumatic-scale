/*
 * ESP32 气动称量器 —— CYD 版 (ESP32-2432S028R)
 * 屏幕: ILI9341 320x240 横屏 (TFT_eSPI, HSPI)
 * 触摸: XPT2046 (VSPI: CLK25 / MISO39 / MOSI32 / CS33)
 * 称重: HX711 (DT=GPIO35, SCK=GPIO27, VCC=3.3V)
 *
 * 界面结构: 主菜单 -> WEIGH / PRESETS / CALIB / SETTINGS / STATS / SENSOR / SYSTEM
 * 参数、预设、标定值均存 NVS; 无传感器时自动回落到模拟曲线便于调界面
 */
#include <ArduinoOTA.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <SPI.h>
#include <time.h>
#include <WiFi.h>
#include <XPT2046_Touchscreen.h>

#include "hx711sensor.h"
#include "ui.h"
#include "wifi_config.h"

// ---------------- 硬件 ----------------
static const uint8_t PIN_BTN_BOOT = 0;
static const uint8_t PIN_HX_DT = 35;    // Extended IO 排针 35（输入专用脚，HX711 DOUT）
static const uint8_t PIN_HX_SCK = 27;   // 温湿度座 27（P3-2）
static const uint8_t PIN_DISPENSE = 22; // Extended IO 排针 22（原 HX711 DT）, 驱动 PC817C 光耦模块, 高电平导通

// 连续出胶超时保护: 原 10 s 会误切慢流量/大目标工况, 提高到 60 s
// 若实测仍在约 20 s 停止且屏幕/日志无 DISPENSE TIMEOUT, 则要查点胶机自身定时/模式
static const uint32_t DISPENSE_TIMEOUT_MS = 60000;

static const int8_t TS_SCLK = 25;
static const int8_t TS_MISO = 39;
static const int8_t TS_MOSI = 32;
static const int8_t TS_CS = 33;

XPT2046_Touchscreen ts(TS_CS);
Hx711 scale;

// ---------------- 触摸坐标映射 ----------------
static const int16_t TS_RAW_MIN = 200;
static const int16_t TS_RAW_MAX = 3900;
static const bool TS_SWAP_XY = false;
static const bool TS_INVERT_X = false;
static const bool TS_INVERT_Y = false;

// ---------------- 运行状态 ----------------
static AppState app;
static Ui ui;
static Preferences prefs;

static uint32_t lastCycle = 0;
static uint32_t lastRender = 0;
static uint32_t lastRateMs = 0;
static uint32_t lastZeroTrack = 0;
static uint32_t lastAutoSample = 0;
static uint32_t lastHxLog = 0;
static uint32_t lastWifiCheck = 0;
static bool otaStarted = false;
static float lastWeight = 0.0f;

// WiFi 遥测: TCP 8888 每秒推送 [SCALE] 行, 方便没有 USB 串口时抓取稳定性数据
static WiFiServer telServer(8888);
static WiFiClient telClient;
static bool telStarted = false;
static uint32_t lastTelAccept = 0;
static char telCmd[32];
static uint8_t telCmdLen = 0;

static bool tsDown = false;
static int16_t swipeY = 0;
static Action tsAction = AC_NONE;
static uint32_t tsDownAt = 0;
static uint32_t lastRepeat = 0;
static bool longDone = false;
static uint32_t outTestUntil = 0;

static int16_t mapAxis(int16_t v, int16_t lo, int16_t hi, int16_t out) {
  v = constrain(v, lo, hi);
  return (int16_t)((long)(v - lo) * (out - 1) / (hi - lo));
}

// ---------------- NVS ----------------
static void loadConfig() {
  prefs.begin("scale", true);
  app.cfg.target = prefs.getFloat("target", app.cfg.target);
  app.cfg.tol = prefs.getFloat("tol", app.cfg.tol);
  app.cfg.coarseOff = prefs.getFloat("fine", app.cfg.coarseOff);
  app.cfg.settleMs = prefs.getShort("settle", app.cfg.settleMs);
  for (int i = 0; i < PRESET_COUNT; i++) {
    char key[4] = {'p', (char)('0' + i), 0, 0};
    app.presets[i] = prefs.getFloat(key, app.presets[i]);
  }
  app.offset = prefs.getLong("offset", 0);
  app.scale = prefs.getFloat("cal", 0.0f);
  app.calWeight = prefs.getFloat("calw", app.calWeight);
  prefs.end();

  scale.setOffset(app.offset);
  scale.setScale(app.scale);
}

static void saveConfig() {
  prefs.begin("scale", false);
  prefs.putFloat("target", app.cfg.target);
  prefs.putFloat("tol", app.cfg.tol);
  prefs.putFloat("fine", app.cfg.coarseOff);
  prefs.putShort("settle", app.cfg.settleMs);
  prefs.end();
}

static void saveCal() {
  prefs.begin("scale", false);
  prefs.putLong("offset", app.offset);
  prefs.putFloat("cal", app.scale);
  prefs.putFloat("calw", app.calWeight);
  prefs.end();
}

static void savePreset(uint8_t i) {
  if (i >= PRESET_COUNT) return;
  prefs.begin("scale", false);
  char key[4] = {'p', (char)('0' + i), 0, 0};
  prefs.putFloat(key, app.presets[i]);
  prefs.end();
}

// ---------------- 称重逻辑 ----------------
static void clampSettings() {
  if (app.cfg.target < 1.0f) app.cfg.target = 1.0f;
  if (app.cfg.target > SCALE_CAPACITY) app.cfg.target = SCALE_CAPACITY;
  if (app.cfg.tol < 0.01f) app.cfg.tol = 0.01f;
  if (app.cfg.tol > 10.0f) app.cfg.tol = 10.0f;
  if (app.cfg.coarseOff < 1.0f) app.cfg.coarseOff = 1.0f;
  if (app.cfg.coarseOff > app.cfg.target - 1.0f) app.cfg.coarseOff = app.cfg.target - 1.0f;
  if (app.cfg.settleMs < -3000) app.cfg.settleMs = -3000;
  if (app.cfg.settleMs > 3000) app.cfg.settleMs = 3000;
  if (app.calWeight < 1.0f) app.calWeight = 1.0f;
  if (app.calWeight > SCALE_CAPACITY) app.calWeight = SCALE_CAPACITY;

  // 旧版本存过 250/500/1000 g 的预设, 统一压到量程内
  for (int i = 0; i < PRESET_COUNT; i++) {
    if (app.presets[i] < 1.0f) app.presets[i] = 1.0f;
    if (app.presets[i] > SCALE_CAPACITY) app.presets[i] = SCALE_CAPACITY;
  }
}

// 屏幕底部短暂提示
static void showToast(const char* msg, uint32_t ms = 1500) {
  snprintf(app.toast, sizeof(app.toast), "%s", msg);
  app.toastUntil = millis() + ms;
}

// 点胶光耦输出
static void setDispense(bool on) {
  app.dispense = on;
  digitalWrite(PIN_DISPENSE, on ? HIGH : LOW);
  if (on) app.dispenseStart = millis();
  Serial.printf("[OUT] %s\n", on ? "ON" : "OFF");
}

// ---------------- 称量数据记录 (LittleFS 环形文件) ----------------
// 断开后等待余胶/惯性稳定再取最终重量
static const uint32_t FINAL_WEIGHT_DELAY_MS = 5000;
static const char* LOG_FILE = "/batch.bin";
static const size_t LOG_FILE_SIZE = (size_t)BATCH_LOG_N * sizeof(BatchRecord);
static bool logFsOk = false;
static uint16_t logHead = 0;    // 下一个写入槽位
static uint16_t nextLogSeq = 1;

// 断开记录延后落盘: 断开瞬间只记下数据并优先刷屏, 界面刷新后再写 LittleFS/NVS,
// 避免约 0.5 s 的 Flash 写入阻塞导致 STOP/DONE 后屏幕反馈延迟
struct CutLogJob {
  bool valid;
  uint8_t result;
  float target;
  float cutWeight;
  float flowAvg;
  float flowMax;
  uint32_t cutMs;
  uint32_t fillMs;
};
static CutLogJob cutJob = {false, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0};
static bool forceRender = false;  // 立即刷屏标记(动作反馈/落盘后刷新)

// 当前批次 FEED 流量统计: 在粗加/精加阶段跟随 500 ms 流量采样累积(与 WEIGH 页 FEED 显示一致)
static float flowSum = 0.0f;   // 采样值累计 g/s
static uint16_t flowN = 0;     // 采样点数
static float flowPeak = 0.0f;  // 峰值流量 g/s

// v0.18.x 及更早的 24 字节旧记录格式（无流量字段），仅用于旧文件迁移
struct BatchRecordLegacy {
  float target;
  float cutWeight;
  float finalWeight;
  uint32_t cutMs;
  uint32_t fillMs;
  uint16_t seq;
  uint8_t result;
  uint8_t finalDone;
};
static_assert(sizeof(BatchRecordLegacy) == 24, "legacy record must be 24 bytes");

// 元数据保存在 NVS 命名空间 "scale"：nCnt/nHead/nSeq（记录本体在 LittleFS）
static void saveLogMeta() {
  prefs.begin("scale", false);
  prefs.putUShort("nCnt", app.logCount);
  prefs.putUShort("nHead", logHead);
  prefs.putUShort("nSeq", nextLogSeq);
  prefs.end();
}

static bool writeLogSlot(uint16_t idx, const BatchRecord& r) {
  if (!logFsOk || idx >= BATCH_LOG_N) return false;
  File f = LittleFS.open(LOG_FILE, "r+");
  if (!f) return false;
  bool seekOk = f.seek((size_t)idx * sizeof(BatchRecord));
  size_t n = seekOk ? f.write((const uint8_t*)&r, sizeof(BatchRecord)) : 0;
  f.close();
  return n == sizeof(BatchRecord);
}

static bool readLogSlot(uint16_t idx, BatchRecord& r) {
  if (!logFsOk || idx >= BATCH_LOG_N) return false;
  File f = LittleFS.open(LOG_FILE, "r");
  if (!f) return false;
  bool seekOk = f.seek((size_t)idx * sizeof(BatchRecord));
  size_t n = seekOk ? f.read((uint8_t*)&r, sizeof(BatchRecord)) : 0;
  f.close();
  return n == sizeof(BatchRecord);
}

// 刷新当前页缓存（最新记录在前；一次打开文件读 8 条，避免多次 open/close 造成卡顿）
static void refreshLogView() {
  int n = (int)app.logCount;
  int maxScroll = n > LOG_ROWS ? n - LOG_ROWS : 0;
  if ((int)app.logScroll > maxScroll) app.logScroll = (uint16_t)maxScroll;
  int shown = n - (int)app.logScroll;
  if (shown > LOG_ROWS) shown = LOG_ROWS;
  if (shown < 0) shown = 0;
  app.logShown = (uint8_t)shown;
  if (shown == 0) return;

  File f = logFsOk ? LittleFS.open(LOG_FILE, "r") : File();
  for (int row = 0; row < shown; row++) {
    BatchRecord r;
    if (f) {
      uint16_t pos = (uint16_t)(app.logScroll + row);
      uint16_t idx = (uint16_t)((logHead + BATCH_LOG_N - 1 - pos) % BATCH_LOG_N);
      if (!f.seek((size_t)idx * sizeof(BatchRecord)) ||
          f.read((uint8_t*)&r, sizeof(BatchRecord)) != sizeof(BatchRecord)) {
        r = BatchRecord();
      }
    }
    app.logs[row] = r;
  }
  if (f) f.close();
}

// 从 v0.18.x 的 24 字节旧记录文件迁移到 32 字节新格式（保留最近 BATCH_LOG_N 条，旧记录流量字段置 0）
static bool migrateLegacyLogFile(uint16_t oldSlots, uint16_t oldCount, uint16_t oldHead) {
  File f = LittleFS.open(LOG_FILE, "r");
  if (!f) return false;
  if (oldCount > oldSlots) oldCount = oldSlots;
  if (oldHead >= oldSlots) oldHead = 0;
  uint16_t keep = oldCount > BATCH_LOG_N ? BATCH_LOG_N : oldCount;
  BatchRecord* tmp = keep ? (BatchRecord*)malloc((size_t)keep * sizeof(BatchRecord)) : nullptr;
  bool ok = (keep == 0) || (tmp != nullptr);
  for (uint16_t k = 0; ok && k < keep; k++) {
    uint16_t pos = (uint16_t)(oldCount - keep + k);  // 0=最旧
    uint16_t idx = (uint16_t)((oldHead + oldSlots - oldCount + pos) % oldSlots);
    BatchRecordLegacy lr;
    if (!f.seek((size_t)idx * sizeof(BatchRecordLegacy)) ||
        f.read((uint8_t*)&lr, sizeof(lr)) != sizeof(lr)) {
      ok = false;
      break;
    }
    BatchRecord r;
    r.target = lr.target;
    r.cutWeight = lr.cutWeight;
    r.finalWeight = lr.finalWeight;
    r.flowAvg = 0.0f;  // 旧记录没有流量数据
    r.flowMax = 0.0f;
    r.cutMs = lr.cutMs;
    r.fillMs = lr.fillMs;
    r.seq = lr.seq;
    r.result = lr.result;
    r.finalDone = lr.finalDone;
    tmp[k] = r;
  }
  f.close();

  if (ok) {
    File w = LittleFS.open(LOG_FILE, "w");
    if (w) {
      static uint8_t zero[256] = {0};
      size_t left = LOG_FILE_SIZE;
      while (left > 0) {
        size_t chunk = left > sizeof(zero) ? sizeof(zero) : left;
        if (w.write(zero, chunk) != chunk) {
          ok = false;
          break;
        }
        left -= chunk;
      }
      for (uint16_t k = 0; ok && k < keep; k++) {
        if (!w.seek((size_t)k * sizeof(BatchRecord)) ||
            w.write((const uint8_t*)&tmp[k], sizeof(BatchRecord)) != sizeof(BatchRecord)) {
          ok = false;
        }
      }
      w.close();
    } else {
      ok = false;
    }
  }
  if (tmp) free(tmp);

  if (ok) {
    app.logCount = keep;
    logHead = (uint16_t)(keep % BATCH_LOG_N);
    Serial.printf("[LOG] migrated legacy 24B -> 32B, %u records (old slots %u)\n", (unsigned)keep,
                  (unsigned)oldSlots);
  }
  return ok;
}

// 从旧容量文件迁移记录（保留最近 BATCH_LOG_N 条），例如 8192 → 1024
static bool migrateLogFile(uint16_t oldSlots, uint16_t oldCount, uint16_t oldHead) {
  File f = LittleFS.open(LOG_FILE, "r");
  if (!f) return false;
  if (oldCount > oldSlots) oldCount = oldSlots;
  if (oldHead >= oldSlots) oldHead = 0;
  uint16_t keep = oldCount > BATCH_LOG_N ? BATCH_LOG_N : oldCount;
  BatchRecord* tmp = keep ? (BatchRecord*)malloc((size_t)keep * sizeof(BatchRecord)) : nullptr;
  bool ok = (keep == 0) || (tmp != nullptr);
  for (uint16_t k = 0; ok && k < keep; k++) {
    uint16_t pos = (uint16_t)(oldCount - keep + k);  // 0=最旧
    uint16_t idx = (uint16_t)((oldHead + oldSlots - oldCount + pos) % oldSlots);
    if (!f.seek((size_t)idx * sizeof(BatchRecord)) ||
        f.read((uint8_t*)&tmp[k], sizeof(BatchRecord)) != sizeof(BatchRecord)) {
      ok = false;
    }
  }
  f.close();

  if (ok) {
    File w = LittleFS.open(LOG_FILE, "w");
    if (w) {
      static uint8_t zero[256] = {0};
      size_t left = LOG_FILE_SIZE;
      while (left > 0) {
        size_t chunk = left > sizeof(zero) ? sizeof(zero) : left;
        if (w.write(zero, chunk) != chunk) {
          ok = false;
          break;
        }
        left -= chunk;
      }
      for (uint16_t k = 0; ok && k < keep; k++) {
        if (!w.seek((size_t)k * sizeof(BatchRecord)) ||
            w.write((const uint8_t*)&tmp[k], sizeof(BatchRecord)) != sizeof(BatchRecord)) {
          ok = false;
        }
      }
      w.close();
    } else {
      ok = false;
    }
  }
  if (tmp) free(tmp);

  if (ok) {
    app.logCount = keep;
    logHead = (uint16_t)(keep % BATCH_LOG_N);
    Serial.printf("[LOG] migrated %u -> %u records (slots %u -> %u)\n", (unsigned)oldCount,
                  (unsigned)keep, (unsigned)oldSlots, (unsigned)BATCH_LOG_N);
  }
  return ok;
}

static void loadLogs() {
  app.pendingLog = -1;
  app.pendingSeq = 0;
  app.logScroll = 0;
  app.logCount = 0;
  app.logShown = 0;
  logHead = 0;
  nextLogSeq = 1;

  logFsOk = LittleFS.begin(true);
  if (!logFsOk) {
    Serial.println("[LOG] LittleFS mount FAILED");
    return;
  }

  // 一次性清理 v0.14.0 的 NVS 旧记录键，避免占用 NVS
  prefs.begin("scale", false);
  if (!prefs.isKey("nCnt")) {
    prefs.remove("lc");
    prefs.remove("lh");
    prefs.remove("ls");
    for (uint8_t i = 0; i < 64; i++) {
      char key[8];
      snprintf(key, sizeof(key), "l%u", (unsigned)i);
      prefs.remove(key);
    }
  }
  prefs.end();

  // 若存在旧记录文件先迁移保留最近记录:
  // 1) v0.18.x 及更早的 24 字节旧格式（1024 或 8192 槽）→ 32 字节新格式
  // 2) 同为新格式但槽数不同的文件（如 8192 → 1024）
  // 注意: 先按 24 字节判定, 因为 1024*24=24576 也能被 32 整除
  bool migrated = false;
  {
    File f = LittleFS.open(LOG_FILE, "r");
    if (f) {
      size_t fsize = f.size();
      f.close();
      if (fsize != LOG_FILE_SIZE && fsize > 0) {
        prefs.begin("scale", true);
        uint16_t oldCount = prefs.getUShort("nCnt", 0);
        uint16_t oldHead = prefs.getUShort("nHead", 0);
        uint16_t oldNext = prefs.getUShort("nSeq", 1);
        prefs.end();
        if (oldNext == 0) oldNext = 1;
        bool legacy = (fsize % sizeof(BatchRecordLegacy)) == 0;
        bool sameFmt = (fsize % sizeof(BatchRecord)) == 0;
        if (legacy || sameFmt) {
          bool ok;
          if (legacy) {
            uint16_t oldSlots = (uint16_t)(fsize / sizeof(BatchRecordLegacy));
            ok = migrateLegacyLogFile(oldSlots, oldCount, oldHead);
          } else {
            uint16_t oldSlots = (uint16_t)(fsize / sizeof(BatchRecord));
            ok = migrateLogFile(oldSlots, oldCount, oldHead);
          }
          if (ok) {
            nextLogSeq = oldNext;
            saveLogMeta();
            migrated = true;
          } else {
            Serial.println("[LOG] migration failed, file will be recreated");
          }
        }
      }
    }
  }

  bool created = false;
  if (!migrated) {
    File f = LittleFS.open(LOG_FILE, "r");
    bool sizeOk = f && (f.size() == LOG_FILE_SIZE);
    if (f) f.close();
    if (!sizeOk) {
      f = LittleFS.open(LOG_FILE, "w");
      if (!f) {
        logFsOk = false;
        Serial.println("[LOG] file create FAILED");
        return;
      }
      static uint8_t zero[256] = {0};
      size_t left = LOG_FILE_SIZE;
      while (left > 0) {
        size_t chunk = left > sizeof(zero) ? sizeof(zero) : left;
        if (f.write(zero, chunk) != chunk) break;
        left -= chunk;
      }
      f.close();
      if (left != 0) {
        logFsOk = false;
        Serial.println("[LOG] file init FAILED");
        return;
      }
      created = true;
      Serial.printf("[LOG] created %s %u bytes\n", LOG_FILE, (unsigned)LOG_FILE_SIZE);
    }
  }

  if (migrated) {
    // 元数据已在迁移时写入
  } else if (created) {
    app.logCount = 0;
    logHead = 0;
    nextLogSeq = 1;
    saveLogMeta();
  } else {
    prefs.begin("scale", true);
    app.logCount = prefs.getUShort("nCnt", 0);
    logHead = prefs.getUShort("nHead", 0);
    nextLogSeq = prefs.getUShort("nSeq", 1);
    prefs.end();
    if (app.logCount > BATCH_LOG_N) app.logCount = 0;
    if (logHead >= BATCH_LOG_N) logHead = 0;
    if (nextLogSeq == 0) nextLogSeq = 1;
  }
  refreshLogView();
  Serial.printf("[LOG] LittleFS ok, %u/%u records, next #%u\n", (unsigned)app.logCount,
                (unsigned)BATCH_LOG_N, (unsigned)nextLogSeq);
}

static void clearLogs() {
  app.logCount = 0;
  logHead = 0;
  nextLogSeq = 1;
  app.pendingLog = -1;
  app.pendingSeq = 0;
  app.logScroll = 0;
  app.logClearArmedUntil = 0;
  saveLogMeta();      // 只重置元数据，槽位随后续写入覆盖
  refreshLogView();
  Serial.println("[LOG] cleared");
}

// DATA LOG 滚动: delta>0 看更早记录, delta<0 回最新
static void scrollLogBy(int delta) {
  int maxScroll = app.logCount > LOG_ROWS ? (int)app.logCount - LOG_ROWS : 0;
  int s = (int)app.logScroll + delta;
  if (s < 0) s = 0;
  if (s > maxScroll) s = maxScroll;
  if ((int)app.logScroll != s) {
    app.logScroll = (uint16_t)s;
    refreshLogView();
  }
}

static void finalizePendingLog(float overrideFinal = -1e9f) {
  if (app.pendingLog < 0) return;
  uint16_t idx = (uint16_t)app.pendingLog;
  BatchRecord r;
  if (!readLogSlot(idx, r)) r = BatchRecord();
  if (overrideFinal > -1e8f) r.finalWeight = overrideFinal;
  else r.finalWeight = (app.sensorOk && app.scale > 0) ? app.slowWeight : app.weight;
  r.finalDone = 1;
  writeLogSlot(idx, r);
  app.pendingLog = -1;
  app.pendingSeq = 0;
  refreshLogView();
  static const char* rn[4] = {"DONE", "OVER", "STOP", "TIMEOUT"};
  char msg[240];
  snprintf(msg, sizeof(msg),
           "[LOG] #%u target %.2f cut %.2f final %.2f diff %+.2f fill %lu ms flow avg %.2f max %.2f g/s %s\n",
           (unsigned)r.seq, r.target, r.cutWeight, r.finalWeight, r.finalWeight - r.cutWeight,
           (unsigned long)r.fillMs, r.flowAvg, r.flowMax, rn[r.result & 3]);
  Serial.print(msg);
  if (telClient && telClient.connected()) telClient.print(msg);
}

// 光耦断开瞬间只取数排队, 不碰 Flash; 真正写入由主循环在刷屏之后调用 flushCutJob()
static void flushCutJob(void);

static void queueLogBatchCut(uint8_t result) {
  if (cutJob.valid) flushCutJob();  // 上一条还没落盘(极少见), 先写完保证顺序
  uint32_t nowMs = millis();
  cutJob.valid = true;
  cutJob.result = result;
  cutJob.target = app.cfg.target;
  cutJob.cutWeight = app.weight;
  cutJob.cutMs = nowMs;
  cutJob.fillMs = app.dispenseStart ? (uint32_t)(nowMs - app.dispenseStart) : 0;
  cutJob.flowAvg = flowN ? (flowSum / (float)flowN) : 0.0f;
  cutJob.flowMax = flowN ? flowPeak : 0.0f;
}

// 写 LittleFS/NVS(耗时几十~几百 ms) 并更新记录缓存; 完成后 5 s 再补记最终稳定值
static void flushCutJob() {
  if (!cutJob.valid) return;
  cutJob.valid = false;
  if (app.pendingLog >= 0) finalizePendingLog();
  BatchRecord r;
  r.target = cutJob.target;
  r.cutWeight = cutJob.cutWeight;
  r.finalWeight = cutJob.cutWeight;
  r.flowAvg = cutJob.flowAvg;
  r.flowMax = cutJob.flowMax;
  r.cutMs = cutJob.cutMs;
  r.fillMs = cutJob.fillMs;
  r.seq = nextLogSeq++;
  r.result = cutJob.result;
  r.finalDone = 0;

  uint16_t idx = logHead;
  logHead = (uint16_t)((logHead + 1) % BATCH_LOG_N);
  if (app.logCount < BATCH_LOG_N) app.logCount++;
  app.logScroll = 0;  // 新记录置顶
  app.pendingLog = (int16_t)idx;
  app.pendingSeq = r.seq;
  app.pendingLogAt = r.cutMs;
  writeLogSlot(idx, r);
  saveLogMeta();
  refreshLogView();
  if (app.page == PG_SYSTEM && app.sysLogView) forceRender = true;  // 正在看记录页时刷新列表
  static const char* rn[4] = {"DONE", "OVER", "STOP", "TIMEOUT"};
  Serial.printf("[LOG] cut #%u target %.2f cut %.2f fill %lu ms flow avg %.2f max %.2f g/s %s\n",
                (unsigned)r.seq, r.target, r.cutWeight, (unsigned long)r.fillMs, r.flowAvg,
                r.flowMax, rn[r.result & 3]);
}

// 通过 TCP 8888 导出 CSV（客户端发送 "LOGCSV\n"）: 从旧到新输出全部记录
static void exportLogCsv() {
  if (!telClient || !telClient.connected()) return;
  if (!logFsOk) {
    telClient.print("[CSVERR] no fs\n");
    return;
  }
  uint16_t n = app.logCount;
  if (n > BATCH_LOG_N) n = BATCH_LOG_N;
  telClient.print("[CSV] seq,result,target,cut,final,diff,cut_ms,fill_ms,final_done,flow_avg_gps,flow_max_gps\n");
  File f = LittleFS.open(LOG_FILE, "r");
  if (!f) {
    telClient.print("[CSVERR] open\n");
    return;
  }
  static const char* rn[4] = {"DONE", "OVER", "STOP", "TIMEOUT"};
  uint16_t start = (uint16_t)((logHead + BATCH_LOG_N - n) % BATCH_LOG_N);
  for (uint16_t k = 0; k < n; k++) {
    uint16_t idx = (uint16_t)((start + k) % BATCH_LOG_N);
    BatchRecord r;
    if (f.seek((size_t)idx * sizeof(BatchRecord)) &&
        f.read((uint8_t*)&r, sizeof(BatchRecord)) == sizeof(BatchRecord)) {
      char line[160];
      snprintf(line, sizeof(line), "%u,%s,%.2f,%.2f,%.2f,%+.2f,%lu,%lu,%u,%.2f,%.2f\n",
               (unsigned)r.seq, rn[r.result & 3], r.target, r.cutWeight, r.finalWeight,
               r.finalWeight - r.cutWeight, (unsigned long)r.cutMs, (unsigned long)r.fillMs,
               (unsigned)r.finalDone, r.flowAvg, r.flowMax);
      telClient.print(line);
    }
  }
  f.close();
  char end[32];
  snprintf(end, sizeof(end), "[CSVEND] %u\n", (unsigned)n);
  telClient.print(end);
  Serial.printf("[LOG] CSV export %u records\n", (unsigned)n);
}

static void tare() {
  if (app.sensorOk) {
    if (!scale.stable()) {
      showToast("WAIT STABLE");
      Serial.printf("[TARE] rejected, not stable, noise %.1f counts\n", scale.noisePp());
      return;
    }
    scale.setZeroTare();
    app.offset = scale.offset();
    saveCal();
    Serial.printf("[TARE] offset %ld\n", (long)app.offset);
  } else {
    app.weight = 0;
    Serial.println("[TARE] simulated zero");
  }
  app.st = ST_READY;
  app.valve1 = app.valve2 = false;
  app.rate = 0;
  setDispense(false);
  showToast(app.sensorOk ? "TARE OK" : "SIM ZERO");
}

static bool startBatch() {
  // 超量程时保护传感器, 禁止启动
  if (app.sensorOk && app.weight > SCALE_CAPACITY) {
    showToast("OVERLOAD, REMOVE LOAD");
    Serial.printf("[START] rejected, overload %.1f g\n", app.weight);
    return false;
  }
  // 接了传感器但未标定时不允许启动, 避免按原始值误判
  if (app.sensorOk && !scale.calibrated()) {
    showToast("CALIBRATE FIRST");
    Serial.println("[START] rejected, not calibrated");
    return false;
  }
  if (!app.sensorOk) app.weight = 0;  // 模拟模式从零开始
  flowSum = 0.0f;  // 重置本批次 FEED 流量统计
  flowN = 0;
  flowPeak = 0.0f;
  app.valve1 = true;
  app.valve2 = false;
  app.st = ST_COARSE;
  setDispense(true);  // 模拟踩下脚踏开关
  Serial.printf("[START] target %.2f g, fine at -%.1f g\n", app.cfg.target, app.cfg.coarseOff);
  return true;
}

static void abortBatch() {
  setDispense(false);  // 最先松开脚踏, 保证 STOP 立即生效
  app.valve1 = app.valve2 = false;
  app.rate = 0;
  app.st = ST_READY;
  uint32_t respMs = millis() - tsDownAt;  // 触摸检测到输出关断的固件响应耗时
  queueLogBatchCut(2);  // 手动 STOP: 先排队记下断开值, 刷屏后再落盘
  Serial.printf("[STOP] aborted at %.2f g, resp %lu ms\n", app.weight, (unsigned long)respMs);
}

static bool running() {
  return app.st == ST_COARSE || app.st == ST_FINE || app.st == ST_SETTLE;
}

static void toggleStartStop() {
  forceRender = true;  // 立即刷新 START/STOP 状态反馈
  if (app.autoMode) {
    // 手动 START/STOP 优先: 退出自动循环, 再按普通流程停止/启动
    app.autoMode = false;
    app.autoState = AUTO_OFF;
    app.autoContainerG = 0.0f;
    app.autoHoldStart = 0;
    Serial.println("[AUTO] disabled by manual START/STOP");
    showToast("AUTO OFF");
  }
  if (running()) abortBatch();
  else startBatch();
}

static void judge() {
  setDispense(false);  // 先松开脚踏, 再判定
  bool over = app.weight > app.cfg.target + app.cfg.tol;
  queueLogBatchCut(over ? 1 : 0);  // 先排队记录断开瞬间重量, 刷屏后再落盘
  app.stats.done++;
  app.stats.sum += app.weight;
  app.stats.last = app.weight;
  if (over) {
    app.st = ST_OVER;
    app.stats.over++;
    Serial.printf("[ERROR] overshoot %.2f g\n", app.weight);
  } else {
    app.st = ST_DONE;
    app.stats.pass++;
    Serial.printf("[DONE] %.2f g, pass %u / done %u\n", app.weight, app.stats.pass, app.stats.done);
  }
}

// 模拟加料（仅无传感器时）
static void simulateFeed(uint32_t dtMs) {
  float dt = dtMs / 1000.0f;
  if (app.st == ST_COARSE) {
    app.rate = 45.0f + random(-30, 30) / 10.0f;
    app.weight += app.rate * dt;
  } else if (app.st == ST_FINE) {
    app.rate = 6.0f + random(-15, 15) / 10.0f;
    app.weight += app.rate * dt;
  }
}

// 状态转移: 真实与模拟共用
static void updateCycle(uint32_t dtMs) {
  if (!app.sensorOk) simulateFeed(dtMs);

  if (app.st == ST_COARSE && app.weight >= app.cfg.target - app.cfg.coarseOff) {
    app.st = ST_FINE;
    app.valve1 = false;
    app.valve2 = true;
    Serial.println("[FEED] fine stage");
  }

  // 关断判定: settleMs>=0 达标后延时 settleMs 再关(延长); settleMs<0 按当前流量预测提前 |settleMs| ms 关断
  if (app.st == ST_COARSE || app.st == ST_FINE) {
    if (app.cfg.settleMs < 0) {
      float rateNow = app.rate > 0.0f ? app.rate : 0.0f;
      float marginG = rateNow * (-(int)app.cfg.settleMs) / 1000.0f;
      float maxMargin = app.cfg.target > 0.5f ? app.cfg.target - 0.5f : 0.0f;
      if (marginG > maxMargin) marginG = maxMargin;
      if (app.weight >= app.cfg.target - marginG) {
        app.valve1 = app.valve2 = false;
        if (!app.sensorOk) app.rate = 0;
        Serial.printf("[FEED] early cut -%d ms, rate %.2f g/s, margin %.2f g, w %.2f g\n",
                      (int)app.cfg.settleMs, rateNow, marginG, app.weight);
        judge();
      }
    } else if (app.weight >= app.cfg.target) {
      app.valve1 = app.valve2 = false;
      if (!app.sensorOk) app.rate = 0;
      app.st = ST_SETTLE;
      app.settleStart = millis();
    }
  }

  if (app.st == ST_SETTLE && millis() - app.settleStart >= (uint32_t)app.cfg.settleMs) judge();
}

// ---------------- 自动校准 ----------------
static void stopAutoCal() {
  app.autoCalState = 0;
  app.autoCalSum = 0.0f;
  app.autoCalN = 0;
}

static void armAutoCal() {
  app.autoCalState = 1;
  app.autoCalStart = millis();
  app.autoCalSettledAt = 0;
  app.autoCalSum = 0.0f;
  app.autoCalN = 0;
}

// 放稳砝码 -> 等蠕变收敛(5 s 分块漂移 <= 0.002 g 且连续保持) -> 10 s 慢速平均 -> 写入 scale
static void updateAutoCal(uint32_t now) {
  if (app.autoCalState == 0) return;
  if (!app.sensorOk) {
    stopAutoCal();
    showToast("AUTO CANCEL: NO DATA");
    Serial.println("[CAL] auto canceled, no sensor");
    return;
  }

  float win = app.calWeight * 0.10f;
  if (win < 0.2f) win = 0.2f;
  bool onTarget;
  if (app.scale > 0) onTarget = fabsf(app.weight - app.calWeight) <= win;
  else onTarget = (scale.ema() - scale.offset()) >= 2000.0f;

  if (app.autoCalState == 1) {
    if (onTarget && scale.stable()) {
      app.autoCalState = 2;
      app.autoCalStart = now;
      app.autoCalSettledAt = 0;
      app.autoCalSum = 0.0f;
      app.autoCalN = 0;
      showToast("AUTO SETTLING", 1500);
      Serial.printf("[CAL] auto settle start, w %.2f\n", app.weight);
    }
    return;
  }

  // 砝码被拿走或偏离则退回等待
  if (!onTarget) {
    app.autoCalState = 1;
    app.autoCalSettledAt = 0;
    app.autoCalSum = 0.0f;
    app.autoCalN = 0;
    showToast("AUTO: PLACE WEIGHT", 1500);
    Serial.println("[CAL] auto restart, load moved");
    return;
  }

  // 状态 2: 等加载后的蠕变/沉降收敛, 避免把偏高读数写进标定系数
  if (app.autoCalState == 2) {
    uint32_t elapsed = now - app.autoCalStart;
    bool flat = scale.settled();
    if (flat) {
      if (app.autoCalSettledAt == 0) app.autoCalSettledAt = now;
    } else {
      app.autoCalSettledAt = 0;
    }
    bool held = app.autoCalSettledAt != 0 && now - app.autoCalSettledAt >= AUTO_CAL_SETTLE_HOLD_MS;
    bool timeout = elapsed >= AUTO_CAL_MAX_SETTLE_MS;
    if (timeout) {
      // 长时间未收敛: 不写入不可靠系数, 中止本次自动校准
      stopAutoCal();
      showToast("SETTLE TIMEOUT", 2500);
      Serial.printf("[CAL] auto aborted, not settled after %lu ms, drift %.3f g\n",
                    (unsigned long)elapsed, app.driftG);
      return;
    }
    if (elapsed >= AUTO_CAL_SETTLE_MS && held) {
      app.autoCalState = 3;
      app.autoCalStart = now;
      app.autoCalSum = 0.0f;
      app.autoCalN = 0;
      lastAutoSample = now;
      showToast("AUTO SAMPLING", 1500);
      Serial.printf("[CAL] auto sampling, w %.2f, wait %lu ms, drift %.3f g\n", app.deepWeight,
                    (unsigned long)elapsed, app.driftG);
    }
    return;
  }

  // 状态 3: 连续平均 AUTO_CAL_MS, 使用深度平均值抑制噪声与慢漂移
  if (now - lastAutoSample >= AUTO_CAL_STEP_MS) {
    lastAutoSample = now;
    app.autoCalSum += scale.deep();
    app.autoCalN++;
  }
  if (now - app.autoCalStart >= AUTO_CAL_MS && app.autoCalN >= 10) {
    float avg = app.autoCalSum / (float)app.autoCalN;
    uint16_t n = app.autoCalN;
    float delta = avg - (float)scale.offset();
    stopAutoCal();
    if (delta < 20.0f || app.calWeight <= 0) {
      showToast("DELTA TOO SMALL");
      Serial.printf("[CAL] auto rejected, delta %.0f\n", delta);
      return;
    }
    float s = delta / app.calWeight;
    scale.setScale(s);
    app.scale = s;
    app.offset = scale.offset();
    saveCal();
    showToast("AUTO CAL OK");
    Serial.printf("[CAL] auto span %.2f counts/g, avg %.1f, n %u, w %.2f g\n", s, avg, n,
                  (avg - (float)scale.offset()) / s);
  }
}

// ---------------- WEIGH 自动循环 ----------------
// 运行时去皮/归零: 只改内存 offset, 不写 NVS, 避免自动循环频繁写 Flash;
// 重启后仍按上次手动标定/去皮的零点工作
static void autoZeroRuntime() {
  if (!app.sensorOk) return;
  scale.setZeroTare();
  app.offset = scale.offset();
  app.weight = scale.grams();
  app.displayWeight = app.weight;
  app.displayInit = true;
}

static bool autoEnable() {
  if (app.page != PG_WEIGH) return false;
  if (running()) {
    showToast("STOP FIRST");
    return false;
  }
  if (!app.sensorOk) {
    showToast("NO SENSOR");
    return false;
  }
  if (!scale.calibrated()) {
    showToast("CALIBRATE FIRST");
    return false;
  }
  if (!app.stable) {
    showToast("WAIT STABLE");
    return false;
  }
  if (app.weight > AUTO_PLACE_G) {
    showToast("REMOVE BOTTLE");
    return false;
  }
  autoZeroRuntime();  // 空载基线运行时归零
  app.st = ST_READY;  // 复位上一批 DONE/OVER 状态
  app.valve1 = app.valve2 = false;
  app.rate = 0;
  app.autoMode = true;
  app.autoState = AUTO_WAIT_BOTTLE;
  app.autoContainerG = 0.0f;
  app.autoLastFinalG = 0.0f;
  app.autoStateAt = millis();
  app.autoHoldStart = 0;
  showToast("AUTO ON");
  Serial.printf("[AUTO] enabled, empty zero offset %ld\n", (long)app.offset);
  forceRender = true;
  return true;
}

static void autoDisable(bool abortFill, const char* reason) {
  if (!app.autoMode) return;
  bool wasRunning = running();
  app.autoMode = false;
  app.autoState = AUTO_OFF;
  app.autoContainerG = 0.0f;
  app.autoHoldStart = 0;
  if (abortFill && wasRunning) abortBatch();
  if (reason && reason[0]) showToast(reason);
  Serial.printf("[AUTO] disabled (%s)\n", reason ? reason : "manual");
  forceRender = true;
}

static float autoRemoveThreshold() {
  float th = app.autoContainerG * 0.5f;
  if (th < AUTO_REMOVE_MIN_G) th = AUTO_REMOVE_MIN_G;
  if (th > 1.0f) th = 1.0f;
  return th;
}

static void updateAuto(uint32_t now) {
  if (!app.autoMode) return;
  if (app.page != PG_WEIGH) {
    autoDisable(true, "AUTO OFF");
    return;
  }
  if (!app.sensorOk || !scale.calibrated()) {
    autoDisable(true, "AUTO OFF NO SENSOR");
    return;
  }

  switch (app.autoState) {
    case AUTO_WAIT_BOTTLE: {
      // 空载已归零: 放上容器并稳定 AUTO_PLACE_HOLD_MS 后自动去皮
      bool present = app.st == ST_READY && app.stable && app.weight >= AUTO_PLACE_G &&
                     app.weight <= SCALE_CAPACITY;
      if (!present) {
        app.autoHoldStart = 0;
        break;
      }
      if (app.autoHoldStart == 0) {
        app.autoHoldStart = now;
        break;
      }
      if (now - app.autoHoldStart < AUTO_PLACE_HOLD_MS) break;
      app.autoContainerG = app.weight;
      autoZeroRuntime();
      app.autoState = AUTO_TARE_SETTLE;
      app.autoStateAt = now;
      app.autoHoldStart = 0;
      forceRender = true;
      Serial.printf("[AUTO] bottle %.2f g detected, tared, offset %ld\n", app.autoContainerG,
                    (long)app.offset);
      break;
    }

    case AUTO_TARE_SETTLE: {
      if (now - app.autoStateAt < AUTO_TARE_SETTLE_MS) break;
      if (app.weight < -0.30f) {
        // 去皮后容器又被取走: 不启动, 走空载归零流程
        app.autoState = AUTO_WAIT_UNLOAD;
        app.autoStateAt = now;
        app.autoHoldStart = 0;
        Serial.println("[AUTO] bottle removed before start");
        break;
      }
      if (!app.stable || fabsf(app.weight) > AUTO_ZERO_TOL_G) {
        if (now - app.autoStateAt > 3000) autoDisable(false, "AUTO TARE FAIL");
        break;
      }
      if (!startBatch()) {
        autoDisable(false, "AUTO START FAIL");
        break;
      }
      app.autoState = AUTO_FILLING;
      app.autoStateAt = now;
      app.autoHoldStart = 0;
      forceRender = true;
      Serial.println("[AUTO] tare ok, auto start fill");
      break;
    }

    case AUTO_FILLING: {
      if (app.st == ST_DONE || app.st == ST_OVER) {
        app.autoState = AUTO_WAIT_UNLOAD;
        app.autoStateAt = now;
        app.autoHoldStart = 0;
        app.autoLastFinalG = app.slowWeight;
        forceRender = true;
        Serial.printf("[AUTO] fill %s, wait remove bottle\n", app.st == ST_OVER ? "OVER" : "DONE");
      } else if (!running() && app.st == ST_READY) {
        autoDisable(false, "AUTO OFF");
      }
      break;
    }

    case AUTO_WAIT_UNLOAD: {
      // 取下前持续记录最新慢速值, 若提前取下则用它作为最终值兜底
      if (app.weight > 0.20f) app.autoLastFinalG = app.slowWeight;
      float th = autoRemoveThreshold();
      bool removed = app.stable && app.weight < -th;
      if (!removed) {
        app.autoHoldStart = 0;
        break;
      }
      if (app.autoHoldStart == 0) {
        app.autoHoldStart = now;
        break;
      }
      if (now - app.autoHoldStart < AUTO_REMOVE_HOLD_MS) break;

      // 若 5 s 最终值尚未采集, 先用取下前候选值补记, 再归零空载
      if (app.pendingLog >= 0) {
        if (app.autoLastFinalG > 0.05f) finalizePendingLog(app.autoLastFinalG);
        else finalizePendingLog();
      }
      autoZeroRuntime();
      app.st = ST_READY;  // 结束上一批 DONE/OVER 状态, 允许下一瓶进入 WAIT_BOTTLE
      app.valve1 = app.valve2 = false;
      app.rate = 0;
      app.autoContainerG = 0.0f;
      app.autoState = AUTO_ZERO_WAIT;
      app.autoStateAt = now;
      app.autoHoldStart = 0;
      forceRender = true;
      Serial.printf("[AUTO] bottle removed, empty zero offset %ld\n", (long)app.offset);
      break;
    }

    case AUTO_ZERO_WAIT: {
      if (now - app.autoStateAt >= AUTO_ZERO_SETTLE_MS) {
        app.autoState = AUTO_WAIT_BOTTLE;
        app.autoStateAt = now;
        app.autoHoldStart = 0;
        forceRender = true;
        Serial.println("[AUTO] ready for next bottle");
      }
      break;
    }

    default:
      break;
  }
}

// ---------------- 动作执行 ----------------
static void executeAction(Action a) {
  // 文本键盘字符键: AC_KEY_BASE + ASCII
  if (a >= AC_KEY_BASE && a < AC_KEY_BASE + 128) {
    kbAppend((char)(a - AC_KEY_BASE));
    return;
  }

  switch (a) {
    case AC_BACK:
      stopAutoCal();
      if (app.page == PG_CALW) app.page = PG_CALIB;
      else if (app.page == PG_PRESETW) {
        app.page = PG_PRESETS;
        app.presetEditMode = false;
      } else if (app.page == PG_KB) app.page = PG_WIFI;
      else if (app.page == PG_PARAMS || app.page == PG_STATS || app.page == PG_SENSOR ||
               app.page == PG_SYSTEM || app.page == PG_WIFI) app.page = PG_SETTINGS;
      else {
        app.presetEditMode = false;
        app.page = PG_MENU;
      }
      break;
    case AC_OPEN_WEIGH: app.page = PG_WEIGH; break;
    case AC_OPEN_PRESETS:
      app.presetEditMode = false;
      app.page = PG_PRESETS;
      break;
    case AC_OPEN_CALIB: app.page = PG_CALIB; break;
    case AC_OPEN_SETTINGS: app.page = PG_SETTINGS; break;
    case AC_OPEN_PARAMS: app.page = PG_PARAMS; break;
    case AC_OPEN_STATS: app.page = PG_STATS; break;
    case AC_OPEN_SENSOR: app.page = PG_SENSOR; break;
    case AC_OPEN_SYSTEM:
      app.sysLogView = false;
      app.logScroll = 0;
      refreshLogView();
      app.page = PG_SYSTEM;
      break;
    case AC_SYS_TOGGLE:
      if (app.page == PG_SYSTEM) {
        app.sysLogView = !app.sysLogView;
        app.logScroll = 0;
        app.logClearArmedUntil = 0;
        refreshLogView();
      }
      break;
    case AC_SYS_UP:
      if (app.page == PG_SYSTEM && app.sysLogView) scrollLogBy(-1);
      break;
    case AC_SYS_DOWN:
      if (app.page == PG_SYSTEM && app.sysLogView) scrollLogBy(1);
      break;
    case AC_LOG_CLEAR:
      if (app.page == PG_SYSTEM && app.sysLogView) {
        uint32_t now = millis();
        if (app.logClearArmedUntil == 0 || (int32_t)(now - app.logClearArmedUntil) > 0) {
          app.logClearArmedUntil = now + 3000;
          showToast("TAP CLEAR AGAIN");
          Serial.println("[LOG] clear armed");
        } else {
          clearLogs();
          showToast("LOGS CLEARED");
          Serial.println("[LOG] cleared");
        }
      }
      break;
    case AC_OPEN_WIFI:
      app.page = PG_WIFI;
      if (!app.wifiScanning && app.wifiNetCount == 0) startWifiScan();
      break;

    case AC_START_STOP: toggleStartStop(); break;
    case AC_TARE:
      if (app.autoMode) autoDisable(true, "AUTO OFF");
      tare();
      break;
    case AC_AUTO_TOGGLE:
      if (app.autoMode) autoDisable(true, "AUTO OFF");
      else autoEnable();
      break;

    case AC_PRESET_0:
    case AC_PRESET_1:
    case AC_PRESET_2:
    case AC_PRESET_3:
    case AC_PRESET_4:
    case AC_PRESET_5: {
      int i = a - AC_PRESET_0;
      if (app.presetEditMode) {
        app.presetIdx = (uint8_t)i;
        app.presetBuf[0] = 0;  // 打开键盘时清空, 避免旧值拼接
        app.page = PG_PRESETW;
        break;
      }
      app.cfg.target = app.presets[i];
      clampSettings();
      saveConfig();
      Serial.printf("[CFG] preset %d -> %.2f g\n", i + 1, app.cfg.target);
      break;
    }

    case AC_PRESETS_EDIT:
      if (app.page != PG_PRESETS) break;
      app.presetEditMode = !app.presetEditMode;
      showToast(app.presetEditMode ? "EDIT: TAP PRESET" : "EDIT OFF");
      Serial.printf("[CFG] preset edit %s\n", app.presetEditMode ? "on" : "off");
      break;

    case AC_TGT_DEC: app.cfg.target -= 1.0f; clampSettings(); saveConfig(); break;
    case AC_TGT_INC: app.cfg.target += 1.0f; clampSettings(); saveConfig(); break;
    case AC_TOL_DEC: app.cfg.tol -= 0.01f; clampSettings(); saveConfig(); break;
    case AC_TOL_INC: app.cfg.tol += 0.01f; clampSettings(); saveConfig(); break;
    case AC_OFF_DEC: app.cfg.coarseOff -= 1.0f; clampSettings(); saveConfig(); break;
    case AC_OFF_INC: app.cfg.coarseOff += 1.0f; clampSettings(); saveConfig(); break;
    case AC_SET_DEC: app.cfg.settleMs -= 100; clampSettings(); saveConfig(); break;
    case AC_SET_INC: app.cfg.settleMs += 100; clampSettings(); saveConfig(); break;

    case AC_DEFAULTS:
      app.cfg = Settings();
      saveConfig();
      Serial.println("[CFG] defaults restored");
      break;

    case AC_STATS_RESET:
      app.stats = Stats();
      Serial.println("[STATS] reset");
      break;

    case AC_ZERO:
      stopAutoCal();
      if (!app.sensorOk) {
        showToast("NO SENSOR DATA");
        Serial.println("[CAL] no sensor data");
        break;
      }
      if (!scale.settled()) {
        showToast("WAIT STABLE");
        Serial.printf("[CAL] zero rejected, not settled, drift %.1f counts\n", scale.driftPp());
        break;
      }
      scale.setZero();
      app.offset = scale.offset();
      saveCal();
      showToast("ZERO OK");
      Serial.printf("[CAL] zero offset %ld (slow avg)\n", (long)app.offset);
      if (app.page == PG_CALIB) {
        // 校准页点 ZERO 后自动进入等待: 放上砝码并稳定即自动平均标定
        armAutoCal();
        Serial.printf("[CAL] auto armed, place %.2f g\n", app.calWeight);
      }
      break;

    case AC_AUTO_CAL:
      if (app.autoCalState != 0) {
        stopAutoCal();
        showToast("AUTO CANCEL");
        Serial.println("[CAL] auto canceled by user");
        break;
      }
      if (!app.sensorOk) {
        showToast("NO SENSOR DATA");
        Serial.println("[CAL] auto no sensor data");
        break;
      }
      armAutoCal();
      showToast("AUTO: PLACE WEIGHT", 1800);
      Serial.printf("[CAL] auto armed, calw %.2f g\n", app.calWeight);
      break;

    case AC_SPAN: {
      stopAutoCal();
      if (!app.sensorOk) {
        showToast("NO SENSOR DATA");
        Serial.println("[CAL] no sensor data");
        break;
      }
      if (!scale.settled()) {
        showToast("WAIT STABLE");
        Serial.printf("[CAL] span rejected, not settled, drift %.1f counts\n", scale.driftPp());
        break;
      }
      float delta = scale.deep() - (float)scale.offset();
      if (delta < -100.0f) {
        // 零点采集时秤盘有负载, 或传感器方向反了
        showToast("REDO ZERO FIRST");
        Serial.printf("[CAL] span rejected, negative delta %.0f\n", delta);
        break;
      }
      if (delta < 20.0f || app.calWeight <= 0) {
        showToast("DELTA TOO SMALL");
        Serial.printf("[CAL] span rejected, delta %.0f\n", delta);
        break;
      }
      float s = delta / app.calWeight;
      scale.setScale(s);
      app.scale = s;
      saveCal();
      if (app.calWeight < 5.0f) showToast("SPAN OK, LOW ACC", 2500);
      else showToast("SPAN OK");
      Serial.printf("[CAL] span %.2f counts/g with %.2f g, delta %.0f counts\n", s, app.calWeight,
                    delta);
      break;
    }

    case AC_CAL_RESET:
      stopAutoCal();
      scale.setOffset(0);
      scale.setScale(0);
      app.offset = 0;
      app.scale = 0;
      saveCal();
      showToast("CAL CLEARED");
      Serial.println("[CAL] cleared");
      break;

    case AC_OUT_TEST:
      if (running()) {
        showToast("BUSY");
        break;
      }
      if (app.dispense) {
        setDispense(false);
        outTestUntil = 0;
        showToast("OUT OFF");
      } else {
        setDispense(true);
        outTestUntil = millis() + 3000;  // 3 s 后自动断开
        showToast("OUT 3s");
      }
      break;

    case AC_CALW_SET:
      app.calBuf[0] = 0;  // 每次打开清空, 避免与上次的值拼接
      app.page = PG_CALW;
      break;

    case AC_K0:
    case AC_K1:
    case AC_K2:
    case AC_K3:
    case AC_K4:
    case AC_K5:
    case AC_K6:
    case AC_K7:
    case AC_K8:
    case AC_K9: {
      char* ibuf = (app.page == PG_PRESETW) ? app.presetBuf : app.calBuf;
      int len = strlen(ibuf);
      if (len < 6) {
        ibuf[len] = (char)('0' + (a - AC_K0));
        ibuf[len + 1] = 0;
      }
      break;
    }

    case AC_KDOT: {
      char* ibuf = (app.page == PG_PRESETW) ? app.presetBuf : app.calBuf;
      int len = strlen(ibuf);
      if (len < 6 && strchr(ibuf, '.') == nullptr) {
        ibuf[len] = '.';
        ibuf[len + 1] = 0;
      }
      break;
    }

    case AC_KDEL: {
      char* ibuf = (app.page == PG_PRESETW) ? app.presetBuf : app.calBuf;
      int len = strlen(ibuf);
      if (len > 0) ibuf[len - 1] = 0;
      break;
    }

    case AC_KOK: {
      bool presetPage = (app.page == PG_PRESETW);
      const char* ibuf = presetPage ? app.presetBuf : app.calBuf;
      float v = atof(ibuf);
      if (v < 1.0f || v > SCALE_CAPACITY) {
        showToast("1 - 200 g ONLY");
        Serial.printf("[CFG] weight input rejected: %s\n", ibuf);
        break;
      }
      if (presetPage) {
        uint8_t idx = app.presetIdx;
        if (idx >= PRESET_COUNT) {
          app.page = PG_PRESETS;
          app.presetEditMode = false;
          break;
        }
        app.presets[idx] = v;
        clampSettings();
        savePreset(idx);
        app.presetEditMode = false;
        app.page = PG_PRESETS;
        showToast("PRESET SAVED");
        Serial.printf("[CFG] preset %u -> %.2f g\n", idx + 1, app.presets[idx]);
      } else {
        app.calWeight = v;
        clampSettings();
        saveCal();
        app.page = PG_CALIB;
        showToast("CAL W SET");
        Serial.printf("[CAL] calibration weight -> %.2f g\n", app.calWeight);
      }
      break;
    }

    case AC_KCANCEL:
      if (app.page == PG_PRESETW) {
        app.page = PG_PRESETS;
        app.presetEditMode = false;
      } else {
        app.page = PG_CALIB;
      }
      break;

    // ---- WiFi ----
    case AC_WIFI_SCAN:
      startWifiScan();
      showToast(app.wifiScanning ? "SCANNING..." : "SCAN BUSY");
      break;

    case AC_WIFI_MANUAL:
      app.kbMode = 0;
      app.kbLen = 0;
      app.kbBuf[0] = 0;
      app.kbShift = false;
      app.page = PG_KB;
      break;

    case AC_WIFI_FORGET:
      clearWifi();
      WiFi.disconnect(true);
      app.wifiState = 0;
      app.wifiOk = false;
      app.ip[0] = 0;
      app.wifiSsid[0] = 0;
      app.wifiPass[0] = 0;
      showToast("WIFI CLEARED");
      Serial.println("[WIFI] credentials cleared");
      break;

    case AC_WIFI_NET0:
    case AC_WIFI_NET1:
    case AC_WIFI_NET2:
    case AC_WIFI_NET3:
    case AC_WIFI_NET4: {
      int i = a - AC_WIFI_NET0;
      if (i < app.wifiNetCount) {
        snprintf(app.wifiSsid, sizeof(app.wifiSsid), "%s", app.wifiNets[i].ssid);
        app.kbMode = 1;
        app.kbLen = 0;
        app.kbBuf[0] = 0;
        app.kbShift = false;
        app.page = PG_KB;
      }
      break;
    }

    // ---- 文本键盘 ----
    case AC_KB_SHIFT:
      app.kbShift = !app.kbShift;
      break;

    case AC_KB_DEL:
      if (app.kbLen > 0) app.kbBuf[--app.kbLen] = 0;
      break;

    case AC_KB_CANCEL:
      app.kbLen = 0;
      app.kbBuf[0] = 0;
      app.page = PG_WIFI;
      break;

    case AC_KB_OK:
      if (app.kbMode == 0) {  // SSID 输入完成, 进入密码输入
        if (app.kbLen == 0) {
          showToast("SSID EMPTY");
          break;
        }
        snprintf(app.wifiSsid, sizeof(app.wifiSsid), "%s", app.kbBuf);
        app.kbMode = 1;
        app.kbLen = 0;
        app.kbBuf[0] = 0;
        app.kbShift = false;
      } else {  // 密码输入完成, 保存并连接
        snprintf(app.wifiPass, sizeof(app.wifiPass), "%s", app.kbBuf);
        saveWifi();
        app.kbLen = 0;
        app.kbBuf[0] = 0;
        app.page = PG_WIFI;
        startWifiConnect();
      }
      break;

    default: break;
  }
}

static bool repeatable(Action a) {
  return (a >= AC_TGT_DEC && a <= AC_SET_INC) || a == AC_SYS_UP || a == AC_SYS_DOWN;
}

// ---------------- 触摸 ----------------
static void pollTouch() {
  bool touched = ts.touched();

  if (touched) {
    TS_Point p = ts.getPoint();
    int16_t sx = mapAxis(TS_SWAP_XY ? p.y : p.x, TS_RAW_MIN, TS_RAW_MAX, 320);
    int16_t sy = mapAxis(TS_SWAP_XY ? p.x : p.y, TS_RAW_MIN, TS_RAW_MAX, 240);
    if (TS_INVERT_X) sx = 319 - sx;
    if (TS_INVERT_Y) sy = 239 - sy;

    uint32_t now = millis();

    if (!tsDown) {
      tsDown = true;
      tsDownAt = now;
      lastRepeat = now;
      longDone = false;
      swipeY = sy;
      tsAction = ui.hitTest(app, sx, sy);
      app.pressed = tsAction;
      executeAction(tsAction);
      Serial.printf("[TOUCH] %d,%d -> %d,%d act %u\n", p.x, p.y, sx, sy, (unsigned)tsAction);
    } else {
      // DATA LOG 列表区域上下滑动翻记录（手指上滑看更早记录）
      if (tsAction == AC_NONE && app.page == PG_SYSTEM && app.sysLogView) {
        int16_t dy = sy - swipeY;
        if (dy <= -24) {
          scrollLogBy(1);
          swipeY = sy;
        } else if (dy >= 24) {
          scrollLogBy(-1);
          swipeY = sy;
        }
      }
      if (repeatable(tsAction) && now - tsDownAt > 500 && now - lastRepeat > 120) {
        lastRepeat = now;
        executeAction(tsAction);
      }
      if (tsAction == AC_TARE && !longDone && now - tsDownAt > 800) {
        longDone = true;
        app.stats = Stats();
        Serial.println("[STATS] cleared by long TARE");
      }
    }
  } else if (tsDown) {
    tsDown = false;
    tsAction = AC_NONE;
    app.pressed = AC_NONE;
  }
}

static void pollBootBtn() {
  static bool stable = true;
  static bool raw = true;
  static uint32_t changed = 0;

  bool r = digitalRead(PIN_BTN_BOOT);
  uint32_t now = millis();
  if (r != raw) {
    raw = r;
    changed = now;
  }
  if (now - changed >= 25 && stable != raw) {
    stable = raw;
    if (!stable) toggleStartStop();
  }
}

// ---------------- OTA ----------------
// ---------------- WiFi / OTA 管理 ----------------
static uint32_t wifiConnectStart = 0;

static void loadWifi() {
  prefs.begin("wifi", true);
  String s = prefs.getString("ssid", "");
  String p = prefs.getString("pass", "");
  prefs.end();
  if (s.length() > 0) {
    snprintf(app.wifiSsid, sizeof(app.wifiSsid), "%s", s.c_str());
    snprintf(app.wifiPass, sizeof(app.wifiPass), "%s", p.c_str());
  }
}

static void saveWifi() {
  prefs.begin("wifi", false);
  prefs.putString("ssid", app.wifiSsid);
  prefs.putString("pass", app.wifiPass);
  prefs.end();
}

static void clearWifi() {
  prefs.begin("wifi", false);
  prefs.remove("ssid");
  prefs.remove("pass");
  prefs.end();
}

static void initOta() {
  if (otaStarted) return;
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() {
    setDispense(false);  // 升级期间强制断开点胶输出
    Serial.println("[OTA] update start");
  });
  ArduinoOTA.onEnd([]() { Serial.println("[OTA] update done"); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    static uint8_t lastPct = 255;
    uint8_t pct = total ? (uint8_t)(progress * 100 / total) : 0;
    if (lastPct == 255 || pct / 10 != lastPct / 10) {
      lastPct = pct;
      Serial.printf("[OTA] %u%%\n", pct);
    }
  });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("[OTA] error %u\n", e); });
  ArduinoOTA.begin();
  otaStarted = true;
  Serial.printf("[OTA] ready: %s.local, password %s\n", OTA_HOSTNAME, OTA_PASSWORD);
  // 首页时间: WiFi 连上后启动 SNTP（东八区）
  configTime(8 * 3600, 0, "ntp.aliyun.com", "pool.ntp.org", "time.cloudflare.com");
  Serial.println("[TIME] NTP config (UTC+8)");
}

static void startWifiConnect() {
  if (app.wifiSsid[0] == 0) return;
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(OTA_HOSTNAME);
  WiFi.disconnect();
  WiFi.begin(app.wifiSsid, app.wifiPass);
  app.wifiState = 1;
  app.wifiOk = false;
  app.ip[0] = 0;
  wifiConnectStart = millis();
  Serial.printf("[WIFI] connecting to %s\n", app.wifiSsid);
}

// 启动异步扫描(立即返回, 不再阻塞触控/称重); 结果在 loop 中由 pollWifiScan 轮询
static void startWifiScan() {
  if (app.wifiScanning) return;
  WiFi.mode(WIFI_STA);
  WiFi.scanDelete();
  int r = WiFi.scanNetworks(true);
  if (r == WIFI_SCAN_FAILED) {
    app.wifiScanning = false;
    Serial.println("[WIFI] scan start failed");
    return;
  }
  app.wifiScanning = true;
  app.wifiScanStart = millis();
  Serial.println("[WIFI] async scan started");
}

static void pollWifiScan() {
  if (!app.wifiScanning) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    if (millis() - app.wifiScanStart > 15000) {
      WiFi.scanDelete();
      app.wifiScanning = false;
      Serial.println("[WIFI] scan timeout");
    }
    return;
  }
  if (n == WIFI_SCAN_FAILED) {
    app.wifiScanning = false;
    Serial.println("[WIFI] scan failed");
    return;
  }
  app.wifiNetCount = 0;
  if (n <= 0) {
    WiFi.scanDelete();
    app.wifiScanning = false;
    Serial.println("[WIFI] scan found none");
    return;
  }
  // 去重并保留信号最强的前 5 个
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    int32_t rssi = WiFi.RSSI(i);
    bool dup = false;
    for (int j = 0; j < app.wifiNetCount; j++) {
      if (strcmp(app.wifiNets[j].ssid, s.c_str()) == 0) {
        dup = true;
        if (rssi > app.wifiNets[j].rssi) app.wifiNets[j].rssi = (int8_t)rssi;
        break;
      }
    }
    if (dup) continue;
    if (app.wifiNetCount < 5) {
      snprintf(app.wifiNets[app.wifiNetCount].ssid, 33, "%s", s.c_str());
      app.wifiNets[app.wifiNetCount].rssi = (int8_t)rssi;
      app.wifiNetCount++;
    } else {
      int wk = 0;
      for (int j = 1; j < 5; j++)
        if (app.wifiNets[j].rssi < app.wifiNets[wk].rssi) wk = j;
      if (rssi > app.wifiNets[wk].rssi) {
        snprintf(app.wifiNets[wk].ssid, 33, "%s", s.c_str());
        app.wifiNets[wk].rssi = (int8_t)rssi;
      }
    }
  }
  WiFi.scanDelete();
  app.wifiScanning = false;
  Serial.printf("[WIFI] scan found %d, kept %u\n", n, app.wifiNetCount);
}

static void kbAppend(char ch) {
  if (app.kbLen < sizeof(app.kbBuf) - 1) {
    app.kbBuf[app.kbLen++] = ch;
    app.kbBuf[app.kbLen] = 0;
  }
  if (ch >= 'A' && ch <= 'Z') app.kbShift = false;  // 大写只打一个字符
}

void setup() {
  Serial.setTxBufferSize(1024);  // 增大 TX 缓冲, 避免日志打印阻塞主循环
  Serial.begin(115200);
  delay(200);
  randomSeed(esp_random());

  pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
  pinMode(PIN_DISPENSE, OUTPUT);
  digitalWrite(PIN_DISPENSE, LOW);  // 上电默认松开脚踏

  loadConfig();
  clampSettings();
  loadLogs();

  ui.begin();

  SPI.begin(TS_SCLK, TS_MISO, TS_MOSI, TS_CS);
  app.touchOk = ts.begin(SPI);

  scale.begin(PIN_HX_DT, PIN_HX_SCK);

  app.bootMs = millis();

  Serial.println();
  Serial.printf("[BOOT] pneumatic scale CYD %s\n", FW_VERSION_STR);
  Serial.printf("target %.2f g, tol %.2f g, fine -%.1f g, settle %+d ms\n", app.cfg.target,
                app.cfg.tol, app.cfg.coarseOff, (int)app.cfg.settleMs);
  Serial.printf("touch %s, hx711 dt=%u sck=%u, offset %ld, scale %.2f, calw %.0f\n",
                app.touchOk ? "ok" : "FAILED", PIN_HX_DT, PIN_HX_SCK, (long)app.offset, app.scale,
                app.calWeight);
  Serial.printf("dispense output GPIO%u, timeout %lu ms\n", PIN_DISPENSE,
                (unsigned long)DISPENSE_TIMEOUT_MS);

  loadWifi();
  if (app.wifiSsid[0] != 0) {
    Serial.printf("[WIFI] stored ssid %s\n", app.wifiSsid);
    startWifiConnect();
  } else {
    Serial.println("[WIFI] not configured, open WIFI page on screen");
  }
}

void loop() {
  uint32_t now = millis();
  uint32_t dt = now - lastCycle;
  lastCycle = now;

  // 触摸优先轮询: 每轮 loop 立即检测, 降低 STOP 等按键的响应延迟
  // (触摸库内部有 3 ms 自节流, 不会重复读总线); 动作在按下瞬间执行
  pollTouch();

  // 自动循环只允许在 WEIGH 页运行: 离开页面立即关闭(正在出胶则中止)
  if (app.autoMode && app.page != PG_WEIGH) autoDisable(true, "AUTO OFF");

  // 首页状态栏: 时间(NTP) 每 500 ms 更新一次; 芯片温度每 2 s 读一次
  static uint32_t lastClockUpd = 0;
  if (now - lastClockUpd >= 500) {
    lastClockUpd = now;
    struct tm tmv;
    if (getLocalTime(&tmv, 0)) {
      snprintf(app.clockStr, sizeof(app.clockStr), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min,
               tmv.tm_sec);
    }
  }
  static uint32_t lastTempUpd = 0;
  if (now - lastTempUpd >= 2000) {
    lastTempUpd = now;
    float t = temperatureRead();  // ESP32 内部温度传感器(芯片温度)
    if (!isnan(t) && t > -20.0f && t < 125.0f) {
      app.tempC = t;
      app.tempValid = true;
    } else {
      app.tempValid = false;
    }
  }

  pollBootBtn();

  if (otaStarted) ArduinoOTA.handle();

  // WiFi 状态监控 + 异步扫描结果轮询
  if (now - lastWifiCheck >= 300) {
    lastWifiCheck = now;
    pollWifiScan();
    if (app.wifiState == 1) {
      if (WiFi.status() == WL_CONNECTED) {
        app.wifiState = 2;
        app.wifiOk = true;
        snprintf(app.ip, sizeof(app.ip), "%s", WiFi.localIP().toString().c_str());
        Serial.printf("[WIFI] connected, IP %s\n", app.ip);
        initOta();
        if (!telStarted) {
          telServer.begin();
          telServer.setNoDelay(true);
          telStarted = true;
          Serial.println("[NET] telemetry tcp 8888");
        }
      } else if (now - wifiConnectStart > 15000) {
        app.wifiState = 3;
        app.wifiOk = false;
        app.ip[0] = 0;
        Serial.println("[WIFI] connect timeout");
      }
    } else if (app.wifiState == 2 && WiFi.status() != WL_CONNECTED) {
      app.wifiState = 0;
      app.wifiOk = false;
      app.ip[0] = 0;
      Serial.println("[WIFI] disconnected");
    }
  }

  // 输出测试脉冲到时断开
  if (outTestUntil && (int32_t)(millis() - outTestUntil) > 0) {
    outTestUntil = 0;
    if (!running()) setDispense(false);
  }

  // 连续出胶超时保护
  if (app.dispense && millis() - app.dispenseStart > DISPENSE_TIMEOUT_MS) {
    bool wasRunning = running();
    setDispense(false);
    app.valve1 = app.valve2 = false;
    app.st = ST_READY;
    if (wasRunning) queueLogBatchCut(3);  // 超时保护断开也记入称量记录
    if (app.autoMode) autoDisable(false, nullptr);
    showToast("DISPENSE TIMEOUT");
    Serial.println("[SAFETY] dispense timeout");
  }

  // HX711 非阻塞轮询
  scale.poll();
  app.sensorOk = scale.present();
  if (app.sensorOk) {
    app.raw = scale.raw();
    app.filt = scale.ema();
    app.rateHz = scale.rateHz();
    app.scale = scale.scale();
    app.offset = scale.offset();
    app.weight = scale.calibrated() ? scale.grams() : 0.0f;
    app.slowWeight = scale.calibrated() ? scale.gramsSlow() : 0.0f;
    app.deepWeight = scale.calibrated() ? scale.gramsDeep() : 0.0f;
    app.fastWeight = scale.calibrated() ? scale.gramsFast() : app.weight;
    // 稳定/收敛判定门限按 counts/g 换算: 短窗 0.01 g, 5 s 块间 0.002 g
    if (app.scale > 0) {
      scale.setStablePp(STABLE_BAND_G * app.scale);
      scale.setSettledPp(SETTLED_BAND_G * app.scale);
    }
    app.noiseG = app.scale > 0 ? scale.noisePp() / app.scale : 0.0f;
    app.driftG = app.scale > 0 ? scale.driftPp() / app.scale : 0.0f;
    app.stable = scale.calibrated() && scale.stable();
    app.settled = scale.settled();

    // 电子秤式零点跟踪: 零点附近稳定时慢速跟随温漂, 不写 NVS
    if (now - lastZeroTrack >= 500) {
      lastZeroTrack = now;
      scale.trackZero();
      app.offset = scale.offset();
    }

    // 真实传感器用快速值差分算加料速度; 同一样本用于本批次 FEED 流量统计
    if (now - lastRateMs >= 500) {
      app.rate = (app.fastWeight - lastWeight) / ((now - lastRateMs) / 1000.0f);
      lastWeight = app.fastWeight;
      lastRateMs = now;
      // 仅统计粗加/精加阶段(与 WEIGH 页 FEED 显示一致), 写入批次记录时给出平均/峰值流量
      if (app.dispense && (app.st == ST_COARSE || app.st == ST_FINE)) {
        flowSum += app.rate;
        flowN++;
        if (app.rate > flowPeak) flowPeak = app.rate;
      }
    }
  } else {
    app.stable = false;
    app.settled = false;
    app.noiseG = 0.0f;
    app.driftG = 0.0f;
  }

  // 断开 5 s 后采集最终稳定重量（慢速均值）
  if (app.pendingLog >= 0 && now - app.pendingLogAt >= FINAL_WEIGHT_DELAY_MS) finalizePendingLog();

  // 自动校准状态机: 必须在砝码/offset/settled 更新之后运行
  if (app.autoCalState != 0 && app.page != PG_CALIB) stopAutoCal();
  updateAutoCal(now);

  // WEIGH 自动循环状态机(放瓶->去皮->灌装->取瓶->归零)
  updateAuto(now);

  // 静态时显示 12 s 深度平均, 加料过程保持 0.8 s 主值以快速响应
  float shown = (app.settled && !running()) ? app.deepWeight : app.weight;
  // 显示回差: 稳定时变化不足 0.01 g 不刷新, 避免末位来回跳
  if (!app.displayInit || !app.stable || fabsf(shown - app.displayWeight) >= DISPLAY_HYSTERESIS_G) {
    app.displayWeight = shown;
    app.displayInit = true;
  }

  // WiFi 遥测: 接受客户端并按秒发送称重数据; 支持客户端发送 LOGCSV 导出记录
  if (telStarted) {
    if (telClient && !telClient.connected()) {
      telClient.stop();
      telCmdLen = 0;
    }
    if (!telClient && now - lastTelAccept >= 200) {
      lastTelAccept = now;
      WiFiClient c = telServer.accept();
      if (c) {
        telClient = c;
        telClient.setNoDelay(true);
        telCmdLen = 0;
        Serial.println("[NET] telemetry client connected");
      }
    }
    if (telClient && telClient.connected()) {
      while (telClient.available()) {
        char ch = (char)telClient.read();
        if (ch == '\r') continue;
        if (ch == '\n') {
          telCmd[telCmdLen] = 0;
          if (telCmdLen >= 6 && strncmp(telCmd, "LOGCSV", 6) == 0) exportLogCsv();
          telCmdLen = 0;
        } else if (telCmdLen < sizeof(telCmd) - 1) {
          telCmd[telCmdLen++] = ch;
        }
      }
    }
  }

  // 输出称重日志(串口 + TCP 8888): 待机每秒 1 条, 出胶/稳定判定/断开后取终值阶段 10 Hz
  uint32_t logPeriod = (app.dispense || app.st == ST_SETTLE || app.pendingLog >= 0) ? 100 : 1000;
  if (app.sensorOk && now - lastHxLog >= logPeriod) {
    lastHxLog = now;
    char line[240];
    snprintf(line, sizeof(line),
             "[SCALE] w %.2f sw %.2f dw %.2f raw %ld filt %.0f pp %.0f noise %.3fg drft %.3fg st %d set %d rate %u/s off %ld cal %.2f mode %u out %d auto %u\n",
             app.weight, app.slowWeight, app.deepWeight, (long)app.raw, app.filt, scale.noisePp(),
             app.noiseG, app.driftG, app.stable ? 1 : 0, app.settled ? 1 : 0, app.rateHz,
             (long)app.offset, app.scale, (unsigned)app.st, app.dispense ? 1 : 0,
             app.autoMode ? (unsigned)app.autoState : 0u);
    Serial.print(line);
    if (telClient && telClient.connected()) telClient.print(line);
  }

  updateCycle(dt);

  // 关键动作/断开记录/定时刷新: 先刷屏让用户立即看到 START/READY 等反馈,
  // 之后再把断开记录写入 Flash(NVS/LittleFS), 避免 ~0.5 s 的写阻塞推迟界面更新
  if (forceRender || cutJob.valid || now - lastRender >= 50) {
    forceRender = false;
    lastRender = now;
    ui.render(app);
  }
  flushCutJob();
}
