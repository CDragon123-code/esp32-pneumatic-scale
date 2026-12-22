#pragma once

#include <Arduino.h>

// 固件版本, 与 docs/开发日志.md 的版本历史保持一致
#define FW_VERSION_STR "v0.20.0"

// 称重传感器规格
static const float SCALE_CAPACITY = 200.0f;  // 量程 g
static const float SCALE_ACCURACY = 0.06f;   // 标称精度 0.03% FS ≈ 0.06 g
static const float STABLE_BAND_G = 0.010f;   // 稳定判定: 窗口峰峰值 ≤ 0.01 g
static const float SETTLED_BAND_G = 0.002f;  // 蠕变收敛: 相邻两个 18 s 均值差 ≤ 0.002 g
static const float DISPLAY_HYSTERESIS_G = 0.010f;  // 静态显示回差

// 自动校准: 放稳后先等慢速蠕变收敛(分钟级), 再连续平均写系数
static const uint32_t AUTO_CAL_SETTLE_MS = 30000;     // 放上砝码后的最短等待时间
static const uint32_t AUTO_CAL_MAX_SETTLE_MS = 420000;  // 最长等待, 超时中止不写系数
static const uint32_t AUTO_CAL_SETTLE_HOLD_MS = 3000;   // 收敛判定需连续保持的时间
static const uint32_t AUTO_CAL_MS = 15000;            // 采样平均时长
static const uint32_t AUTO_CAL_STEP_MS = 50;          // 采样间隔

// WEIGH 自动循环参数: 放瓶判定 / 自动去皮 / 取瓶检测
static const float AUTO_PLACE_G = 0.50f;          // 放瓶判定阈值(容器重量 g)
static const float AUTO_ZERO_TOL_G = 0.20f;       // 去皮后归零确认范围 g
static const float AUTO_REMOVE_MIN_G = 0.20f;     // 取瓶判定最小门槛 g
static const uint32_t AUTO_PLACE_HOLD_MS = 500;   // 放瓶稳定连续保持 ms
static const uint32_t AUTO_TARE_SETTLE_MS = 350;  // 自动去皮后等待稳定 ms
static const uint32_t AUTO_REMOVE_HOLD_MS = 400;  // 取瓶稳定连续保持 ms
static const uint32_t AUTO_ZERO_SETTLE_MS = 300;  // 空载归零后稳定等待 ms

// 预设位数量
static const uint8_t PRESET_COUNT = 6;

// 称重状态机
enum ScaleState : uint8_t {
  ST_READY = 0,
  ST_COARSE,
  ST_FINE,
  ST_SETTLE,
  ST_DONE,
  ST_OVER,
};

// WEIGH 自动循环状态
enum AutoState : uint8_t {
  AUTO_OFF = 0,
  AUTO_WAIT_BOTTLE,   // 空载已归零，等待放入瓶子
  AUTO_TARE_SETTLE,   // 已自动去皮，等待读数归零稳定后自动启动
  AUTO_FILLING,       // 自动灌装中（等待 DONE/OVER）
  AUTO_WAIT_UNLOAD,   // 灌装完成，等待取走瓶子
  AUTO_ZERO_WAIT,     // 取瓶后空载已归零，短暂稳定等待后进入下一轮
};

// 页面
enum Page : uint8_t {
  PG_MENU = 0,
  PG_WEIGH,
  PG_PRESETS,
  PG_CALIB,
  PG_SETTINGS,  // SETTINGS 二级菜单（5 个子菜单按钮）
  PG_PARAMS,    // 参数调整页（TGT/TOL/FINE/SETTLE）
  PG_STATS,
  PG_SENSOR,
  PG_SYSTEM,
  PG_CALW,   // 标定砝码重量输入（数字键盘）
  PG_PRESETW,  // 预设重量输入（数字键盘）
  PG_WIFI,   // WiFi 设置 / 网络列表
  PG_KB,     // 文本键盘（SSID / 密码输入）
};

// 触摸动作（UI 命中测试返回，主程序执行）
enum Action : uint16_t {
  AC_NONE = 0,
  AC_BACK,
  AC_OPEN_WEIGH,
  AC_OPEN_PRESETS,
  AC_OPEN_CALIB,
  AC_OPEN_SETTINGS,
  AC_OPEN_STATS,
  AC_OPEN_SENSOR,
  AC_OPEN_SYSTEM,
  AC_START_STOP,
  AC_TARE,
  AC_AUTO_TOGGLE,
  AC_PRESET_0,
  AC_PRESET_1,
  AC_PRESET_2,
  AC_PRESET_3,
  AC_PRESET_4,
  AC_PRESET_5,
  AC_TGT_DEC,
  AC_TGT_INC,
  AC_TOL_DEC,
  AC_TOL_INC,
  AC_OFF_DEC,
  AC_OFF_INC,
  AC_SET_DEC,
  AC_SET_INC,
  AC_DEFAULTS,
  AC_STATS_RESET,
  AC_ZERO,        // 校准: 空载零点
  AC_SPAN,        // 校准: 已知砝码标定
  AC_AUTO_CAL,    // 校准: 自动校准（等待稳定后连续平均再写入）
  AC_CAL_RESET,   // 清除标定
  AC_OUT_TEST,    // 点胶输出测试（3 s 脉冲）
  AC_CALW_SET,    // 打开砝码重量输入键盘
  AC_PRESETS_EDIT,  // PRESETS: 进入/退出自定义编辑模式
  AC_SYS_TOGGLE,  // SYSTEM: 切换信息/称量记录视图
  AC_SYS_UP,      // DATA LOG: 向较新记录滚动
  AC_SYS_DOWN,    // DATA LOG: 向较早记录滚动
  AC_LOG_CLEAR,   // DATA LOG: 清理记录（两次点击确认）
  AC_K0,
  AC_K1,
  AC_K2,
  AC_K3,
  AC_K4,
  AC_K5,
  AC_K6,
  AC_K7,
  AC_K8,
  AC_K9,
  AC_KDOT,        // 小数点
  AC_KDEL,        // 退格
  AC_KOK,         // 确认
  AC_KCANCEL,     // 取消
  // WiFi / OTA
  AC_OPEN_WIFI,
  AC_OPEN_PARAMS,
  AC_WIFI_SCAN,
  AC_WIFI_MANUAL,
  AC_WIFI_FORGET,
  AC_WIFI_NET0,
  AC_WIFI_NET1,
  AC_WIFI_NET2,
  AC_WIFI_NET3,
  AC_WIFI_NET4,
  AC_KB_SHIFT,
  AC_KB_DEL,
  AC_KB_OK,
  AC_KB_CANCEL,
};

// 文本键盘按键: AC_KEY_BASE + ASCII 字符
static const uint16_t AC_KEY_BASE = 400;

struct WifiNetInfo {
  char ssid[33];
  int8_t rssi;
};

struct Settings {
  float target = 100.0f;    // 目标重量 g
  float tol = 0.06f;        // 容差 g, 默认取标称精度 0.03% FS
  float coarseOff = 12.0f;  // 距目标多少克切换精加
  int16_t settleMs = 400;   // 关闭判定时间 ms: 正=达标后延时断开(延长), 负=按流量提前关断(提前)
};

struct Stats {
  uint16_t done = 0;   // 完成批次数（含合格与超差）
  uint16_t pass = 0;   // 合格
  uint16_t over = 0;   // 超差
  float sum = 0.0f;    // 重量累计，用于均值
  float last = 0.0f;   // 最近一批重量
};

// 每次称量的数据记录: 环形保存在 LittleFS 文件 /batch.bin（固定 32 字节/条）
// 容量 1024 条（约 32 KB），降低文件系统开销，便于后续 WiFi 上传/同步到电脑做优化评估
static const uint16_t BATCH_LOG_N = 1024;
static const uint8_t LOG_ROWS = 8;  // DATA LOG 每屏显示行数
struct BatchRecord {
  float target = 0.0f;       // 本次目标 g
  float cutWeight = 0.0f;    // 光耦断开瞬间重量 g
  float finalWeight = 0.0f;  // 断开后最终稳定重量 g
  float flowAvg = 0.0f;      // 本次出胶 FEED 平均流量 g/s（粗加+精加阶段采样平均）
  float flowMax = 0.0f;      // 本次出胶 FEED 峰值流量 g/s
  uint32_t cutMs = 0;        // 断开时刻 millis()
  uint32_t fillMs = 0;       // 本次出胶持续时间 ms
  uint16_t seq = 0;          // 递增序号
  uint8_t result = 0;        // 0=DONE, 1=OVER, 2=STOP(手动中止), 3=TIMEOUT
  uint8_t finalDone = 0;     // 1=最终重量已采集
};
static_assert(sizeof(BatchRecord) == 32, "BatchRecord must be 32 bytes for file storage");

struct AppState {
  Page page = PG_MENU;
  Settings cfg;
  float presets[PRESET_COUNT] = {10.0f, 20.0f, 50.0f, 100.0f, 150.0f, 200.0f};
  Stats stats;

  // 称重
  float weight = 0.0f;
  float displayWeight = 0.0f;  // 带回差的显示值, 防止末位抖动
  bool displayInit = false;
  float rate = 0.0f;
  ScaleState st = ST_READY;
  bool valve1 = false;
  bool valve2 = false;
  uint32_t settleStart = 0;
  bool dispense = false;       // 点胶光耦输出状态
  uint32_t dispenseStart = 0;  // 本次导通起始时间, 用于超时保护

  // HX711
  bool sensorOk = false;   // 近 1.5 s 有无数据
  int32_t raw = 0;
  float filt = 0.0f;       // 8 点滑动平均后的原始值（控制用）
  float slowWeight = 0.0f; // 40 点慢速平均重量 g
  float deepWeight = 0.0f; // 128 点深度平均重量 g（SETTLED 后静态显示/标定用）
  float fastWeight = 0.0f; // 快速滤波重量 g（测速/控制用）
  float noiseG = 0.0f;     // 稳定窗口内峰峰值 g，越小越稳
  float driftG = 0.0f;     // 最近 5 s 块间漂移 g
  bool stable = false;     // 称重读数是否稳定
  bool settled = false;    // 读数是否稳定且蠕变已收敛
  uint16_t rateHz = 0;
  int32_t offset = 0;      // 零点偏移（raw）
  float scale = 0.0f;      // 标定系数 counts/g
  float calWeight = 100.0f;  // 标定用砝码重量 g
  char calBuf[8] = {0};      // 输入键盘缓冲

  // PRESETS 自定义编辑
  bool presetEditMode = false;  // false=点击即设定目标, true=点击进入编辑
  uint8_t presetIdx = 0;        // 当前编辑的预设下标
  char presetBuf[8] = {0};      // 预设重量输入缓冲

  // 称量数据记录（SYSTEM 页 LOG 视图；完整记录在 LittleFS，这里仅缓存当前页）
  BatchRecord logs[LOG_ROWS];   // 当前页缓存（最新记录在前）
  uint8_t logShown = 0;         // 当前页有效行数
  uint16_t logCount = 0;        // 已存记录总数（最多 BATCH_LOG_N）
  int16_t pendingLog = -1;      // 等待采集最终重量的文件槽位，-1 无
  uint16_t pendingSeq = 0;      // 等待最终值的记录序号（UI 显示 ... 用）
  uint32_t pendingLogAt = 0;    // 断开时刻
  bool sysLogView = false;      // SYSTEM 页: false=系统信息, true=称量记录
  uint16_t logScroll = 0;       // DATA LOG 滚动偏移（0=最新记录在最上）
  uint32_t logClearArmedUntil = 0;  // CLEAR 二次确认有效期

  // WEIGH 自动循环: 放瓶 -> 自动去皮 -> 自动灌装 -> 取瓶 -> 自动归零等待下一瓶
  bool autoMode = false;          // 自动模式开关
  AutoState autoState = AUTO_OFF; // 自动状态机状态
  float autoContainerG = 0.0f;    // 自动去皮前容器重量 g
  float autoLastFinalG = 0.0f;    // 取下前最新慢速值, 提前取瓶时作为最终值兜底
  uint32_t autoStateAt = 0;       // 进入当前状态时刻
  uint32_t autoHoldStart = 0;     // 连续稳定条件起始时刻

  // 自动校准状态: 0 空闲, 1 等待放砝码并稳定, 2 等待蠕变收敛, 3 连续平均采样中
  uint8_t autoCalState = 0;
  uint32_t autoCalStart = 0;
  uint32_t autoCalSettledAt = 0;  // 收敛判定开始连续保持的时刻, 0 表示未保持
  float autoCalSum = 0.0f;   // 采样累计 (counts)
  uint16_t autoCalN = 0;     // 采样点数

  // 运行信息
  uint32_t bootMs = 0;
  bool touchOk = false;
  Action pressed = AC_NONE;
  char toast[28] = {0};      // 屏幕底部短暂提示
  uint32_t toastUntil = 0;

  // 首页右上角状态栏: 时间 / 芯片温度 / 电量百分比（当前按 USB 供电显示 100%）
  char clockStr[10] = "--:--:--";
  float tempC = 0.0f;
  bool tempValid = false;
  uint8_t battPct = 100;
  bool battUsb = true;

  // WiFi / OTA
  bool wifiScanning = false;      // 异步扫描进行中
  uint32_t wifiScanStart = 0;     // 扫描开始时刻
  uint8_t wifiState = 0;     // 0 未连接, 1 连接中, 2 已连接, 3 连接失败
  bool wifiOk = false;       // WiFi 已连接（OTA 可用）
  char ip[20] = {0};         // 本机 IP
  char wifiSsid[33] = {0};   // 当前/目标 SSID
  char wifiPass[64] = {0};   // 当前密码（仅 RAM，同时存 NVS）
  WifiNetInfo wifiNets[5];
  uint8_t wifiNetCount = 0;

  // 文本输入键盘（SSID / 密码）
  uint8_t kbMode = 0;        // 0 输入 SSID, 1 输入密码
  char kbBuf[64] = {0};
  uint8_t kbLen = 0;
  bool kbShift = false;
};
