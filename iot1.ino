/* =============================================================================
 *  DeepSeek IoT 控制盒  v0.2
 *  ESP32-S3 (N16R8) + 0.96" I2C OLED (SSD1306 128x64) + 2 个按键 + MQTT 远程互联
 * -----------------------------------------------------------------------------
 *  架构：
 *      板子 --WiFi--> 互联网 --> MQTT Broker <--WebSocket-- 手机浏览器
 *      板子和手机不需要在同一个局域网，只要都能上网就行。
 *
 *  远程能力（v0.2 新增）：
 *      远程升级  手机发 {"k":"ota","url":"https://.../iot1.ino.bin"}，板子自己去下载、校验、切分区重启
 *      远程日志  串口打印的内容同时发到 dsx/<id>/log，手机浏览器里当串口监视器看
 *      远程诊断  手机发 {"k":"diag"}，板子把版本/内存/复位原因/固件大小重新报一遍
 *
 *  分区（必须有 OTA 空间，否则升级必失败）：
 *      Tools -> Partition Scheme -> "Minimal SPIFFS (1.9MB APP with OTA)"
 *      换分区表这一次必须用 USB 线烧，之后才能靠 OTA 升级。
 *
 *  依赖（库管理器装，或命令行 arduino-cli lib install）：
 *      U8g2 / PubSubClient / ArduinoJson
 *
 *  接线：
 *      OLED VCC->3V3  GND->GND  SDA->GPIO8  SCL->GPIO9
 *      KEY_A  一端->GPIO1  另一端->GND
 *      KEY_B  一端->GPIO2  另一端->GND
 *      板载 RGB（GPIO48）当状态灯，不用接线
 *
 *  按键（手机端发同样的事件，行为完全一致）：
 *      A 单击    下一页（菜单页里=下一项）
 *      B 单击    上一页（菜单页里=上一项）
 *      A 双击    执行选中项；非菜单页=跳到菜单页
 *      B 双击    清空消息
 *      A 长按    回到状态页（任何时候）
 *      B 长按    重启设备
 *
 *  MQTT 主题（<id> 是设备 MAC 后 6 位）：
 *      dsx/<id>/cmd      手机 -> 板子   {"k":"a"} / {"k":"msg","t":"你好"}
 *      dsx/<id>/state    板子 -> 手机   {"online":true,"page":0,...}
 *      dsx/<id>/notify   板子 -> 手机   {"t":"..."}
 *      dsx/<id>/log      板子 -> 手机   纯文本，串口日志的镜像
 * ==========================================================================*/

#include <Arduino.h>
#include <stdarg.h>
#include <Wire.h>
#include <WiFi.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <U8g2lib.h>
#include <esp32-hal-rgb-led.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <HTTPUpdate.h>
#include <esp_ota_ops.h>

/* ================================ 用户配置 ================================
 * WiFi 账号密码、broker、主题前缀都在 config.h 里（这个文件不进仓库）。
 * 第一次烧录时把它们写进板子的 NVS 里存着，以后 OTA 升级固件不会把密码带走，
 * 所以推上 GitHub 的那个 .bin 是干净的，别人解不出你家 WiFi 密码。
 * 要换 WiFi：网页面板里发 {"k":"wifi","ssid":"新名字","pass":"新密码"}，或者改了 config.h 重烧。
 * ======================================================================== */
#include "config.h"

#define FW_VERSION   "0.3.0"            // 固件版本，发布新 bin 时记得改

/* ================================ 硬件配置 ================================ */
#define SDA_PIN      8
#define SCL_PIN      9
#define OLED_ADDR    0x3C
#define KEY_A_PIN    1
#define KEY_B_PIN    2
#define LED_PIN      48

#define SHOW_CHINESE 1     // 0 = 关闭中文，字体缺失时用
#define SERIAL_DEBUG 1     // 1 = 串口打印日志

/* ================================ 时序参数 ================================ */
static const uint32_t FRAME_MS       = 1000;  // 无变化时每秒重绘一次（状态页要刷运行时长）
static const uint32_t DEBOUNCE_MS    = 20;    // 按键消抖
static const uint32_t DOUBLE_MS      = 300;   // 双击判定窗口
static const uint32_t LONG_MS        = 800;   // 长按判定
static const uint32_t STATE_PUB_MS   = 5000;  // 状态上报周期
static const uint32_t MQTT_RETRY_MS  = 3000;
static const uint32_t WIFI_RETRY_MS  = 5000;

/* ================================ 屏幕对象 ================================ */
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE,
                                         SCL_PIN, SDA_PIN);

/* ================================ 按键事件 ================================ */
enum : uint8_t {
  EV_NONE = 0,
  EV_A_CLICK, EV_A_DOUBLE, EV_A_LONG,
  EV_B_CLICK, EV_B_DOUBLE, EV_B_LONG,
};

struct Button {
  uint8_t  pin;
  bool     raw;          // 未消抖电平
  bool     stable;       // 消抖后电平（true=按下）
  bool     wasDown;      // 上一轮是否按下（用于找边沿）
  bool     longSent;     // 本次按下是否已发过长按
  bool     pendingClick; // 有待结算的单击（等双击窗口）
  uint8_t  clicks;       // 窗口内单击次数
  uint32_t tChange;      // 电平最后一次变化
  uint32_t tDown;        // 按下时刻
  uint32_t tUp;          // 松开时刻
};

static Button g_btn[2] = {
  {KEY_A_PIN, false, false, false, false, false, 0, 0, 0, 0},
  {KEY_B_PIN, false, false, false, false, false, 0, 0, 0, 0},
};

/* 事件队列：按键和 MQTT 回调都往这里塞，主循环统一处理 */
static uint8_t g_evq[8];
static uint8_t g_evHead = 0, g_evTail = 0;

static void pushEvent(uint8_t ev) {
  uint8_t n = (uint8_t)((g_evHead + 1) % 8);
  if (n == g_evTail) return;          // 满了就丢，不阻塞
  g_evq[g_evHead] = ev;
  g_evHead = n;
}

static uint8_t popEvent() {
  if (g_evTail == g_evHead) return EV_NONE;
  uint8_t ev = g_evq[g_evTail];
  g_evTail = (uint8_t)((g_evTail + 1) % 8);
  return ev;
}

/* ================================ 全局状态 ================================ */
static WiFiClient   g_net;
static PubSubClient g_mqtt(g_net);

static char g_devId[8];               // MAC 后 6 位，如 "1A2B3C"
static char g_topicCmd[48];
static char g_topicState[48];
static char g_topicNotify[48];
static char g_topicLog[48];
static char g_clientId[24];
static bool g_inCb = false;           // 正在 MQTT 回调里：期间不能 publish

enum : uint8_t { PAGE_STATUS = 0, PAGE_MSG = 1, PAGE_MENU = 2, PAGE_COUNT = 3 };

static uint8_t g_page = PAGE_STATUS;
static uint8_t g_menu = 0;            // 菜单选中项 0..2
static bool    g_wifiOk = false;
static bool    g_mqttOk = false;
static bool    g_dirty  = true;       // 需要重绘/重发状态

static char g_msg[3][40];             // 最近 3 条消息（环形）
static uint8_t g_msgCount = 0;        // 一共收到多少条
static uint8_t g_msgHead  = 0;        // 下一条写哪里

static uint32_t g_lastWifiTry = 0;
static uint32_t g_lastMqttTry = 0;
static uint32_t g_lastPub     = 0;
static uint32_t g_lastDraw    = 0;

/* ================================ 日志 ====================================
 * 串口 + MQTT 双发。人不在家也能通过网页看到设备在干什么。
 * ======================================================================== */
static void logLine(const char *fmt, ...) {
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
#if SERIAL_DEBUG
  Serial.print(buf);
#endif
  if (g_mqttOk && !g_inCb && g_mqtt.connected()) g_mqtt.publish(g_topicLog, buf);
}

/* ================================ WiFi 凭据（存 NVS） =====================
 * 为什么存 NVS：OTA 升级的固件是从公网下载的，如果密码编译在固件里，
 * 那份 .bin 就带着密码。第一次烧录时把 config.h 里的值写进 NVS，之后
 * 固件只读 NVS —— 公网上那份固件就不含密码了。
 * ======================================================================== */
static Preferences g_prefs;
static char g_ssid[33];
static char g_pass[65];

static void loadWifiCreds() {
  g_prefs.begin("iot1", false);
  const String s = g_prefs.getString("ssid", "");
  const String p = g_prefs.getString("pass", "");
  if (s.length()) {
    snprintf(g_ssid, sizeof(g_ssid), "%s", s.c_str());
    snprintf(g_pass, sizeof(g_pass), "%s", p.c_str());
  } else {
    snprintf(g_ssid, sizeof(g_ssid), "%s", WIFI_SSID);
    snprintf(g_pass, sizeof(g_pass), "%s", WIFI_PASS);
    g_prefs.putString("ssid", g_ssid);      // 只在第一次烧录时落盘
    g_prefs.putString("pass", g_pass);
  }
}

static void setWifiCreds(const char *ssid, const char *pass) {
  if (!ssid || !*ssid) return;
  snprintf(g_ssid, sizeof(g_ssid), "%s", ssid);
  snprintf(g_pass, sizeof(g_pass), "%s", pass ? pass : "");
  g_prefs.putString("ssid", g_ssid);
  g_prefs.putString("pass", g_pass);
  WiFi.disconnect(true);
  WiFi.begin(g_ssid, g_pass);
}

static void pushMsg(const char *s) {
  if (!s || !*s) return;
  strncpy(g_msg[g_msgHead], s, sizeof(g_msg[0]) - 1);
  g_msg[g_msgHead][sizeof(g_msg[0]) - 1] = 0;
  g_msgHead = (uint8_t)((g_msgHead + 1) % 3);
  g_msgCount++;
  g_dirty = true;
}

/* 复位原因：远程诊断时最想知道"它上次为什么重启" */
static const char *resetReasonStr() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "上电";
    case ESP_RST_EXT:       return "外部复位";
    case ESP_RST_SW:        return "软件重启";
    case ESP_RST_PANIC:     return "程序崩溃";
    case ESP_RST_INT_WDT:   return "中断看门狗";
    case ESP_RST_TASK_WDT:  return "任务看门狗";
    case ESP_RST_WDT:       return "看门狗";
    case ESP_RST_BROWNOUT:  return "电压不足";
    case ESP_RST_DEEPSLEEP: return "深睡唤醒";
    default:                return "未知";
  }
}

/* ================================ 按键状态机 ==============================
 * 非阻塞：每轮 loop 调一次，靠 millis() 判断，绝不 delay()。
 * ======================================================================== */
static void pollOne(Button &b, bool isA, uint32_t now) {
  const bool level = (digitalRead(b.pin) == LOW);   // 上拉输入，按下为低

  if (level != b.raw) {                             // 原始电平变了，重新计时
    b.raw = level;
    b.tChange = now;
  }
  if (now - b.tChange >= DEBOUNCE_MS) b.stable = b.raw;  // 稳定够久才认

  /* 长按：按住超过 LONG_MS 立刻触发一次（松手不再算单击） */
  if (b.stable && b.wasDown && !b.longSent && now - b.tDown >= LONG_MS) {
    b.longSent = true;
    b.clicks = 0;
    b.pendingClick = false;
    pushEvent(isA ? EV_A_LONG : EV_B_LONG);
    return;
  }

  /* 按下沿 */
  if (b.stable && !b.wasDown) {
    b.wasDown = true;
    b.tDown = now;
    b.longSent = false;
  }

  /* 松开沿 */
  if (!b.stable && b.wasDown) {
    b.wasDown = false;
    if (!b.longSent) {            // 短按，先攒着等双击
      if (b.clicks < 250) b.clicks++;
      b.pendingClick = true;
      b.tUp = now;
    }
    b.longSent = false;
  }

  /* 双击窗口结束，结算 */
  if (b.pendingClick && b.clicks && now - b.tUp >= DOUBLE_MS) {
    const bool dbl = (b.clicks >= 2);
    b.clicks = 0;
    b.pendingClick = false;
    if (isA) pushEvent(dbl ? EV_A_DOUBLE : EV_A_CLICK);
    else     pushEvent(dbl ? EV_B_DOUBLE : EV_B_CLICK);
  }
}

/* ================================ 业务事件 ================================ */
static void publishNotify(const char *text);

static void execMenuItem() {
  switch (g_menu) {
    case 0:
      publishNotify("你好，我是设备");
      pushMsg("已发送问候");
      break;
    case 1:
      g_msgCount = 0;
      g_msgHead = 0;
      for (auto &m : g_msg) m[0] = 0;
      pushMsg("消息已清空");
      break;
    case 2:
      ESP.restart();
      break;
    default:
      break;
  }
  g_dirty = true;
}

static void handleEvent(uint8_t ev) {
  switch (ev) {
    case EV_A_CLICK:
      if (g_page == PAGE_MENU) g_menu = (uint8_t)((g_menu + 1) % 3);
      else                     g_page = (uint8_t)((g_page + 1) % PAGE_COUNT);
      g_dirty = true;
      break;

    case EV_B_CLICK:
      if (g_page == PAGE_MENU) g_menu = (uint8_t)((g_menu + 2) % 3);
      else                     g_page = (uint8_t)((g_page + PAGE_COUNT - 1) % PAGE_COUNT);
      g_dirty = true;
      break;

    case EV_A_DOUBLE:
      if (g_page == PAGE_MENU) execMenuItem();
      else                     g_page = PAGE_MENU;
      g_dirty = true;
      break;

    case EV_B_DOUBLE:
      g_msgCount = 0;
      g_msgHead = 0;
      for (auto &m : g_msg) m[0] = 0;
      g_dirty = true;
      break;

    case EV_A_LONG:
      g_page = PAGE_STATUS;
      g_dirty = true;
      break;

    case EV_B_LONG:
      ESP.restart();
      break;

    default:
      break;
  }
}

/* ================================ WiFi / MQTT ============================= */
static void serviceWifi(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!g_wifiOk) { g_wifiOk = true; g_dirty = true; }
    return;
  }
  if (g_wifiOk) { g_wifiOk = false; g_dirty = true; }
  if (now - g_lastWifiTry < WIFI_RETRY_MS) return;
  g_lastWifiTry = now;
#if SERIAL_DEBUG
  Serial.println("[wifi] reconnect...");
#endif
  WiFi.disconnect(true);
  WiFi.begin(g_ssid, g_pass);
}

static void publishState();

static bool tryConnectMqtt() {
  /* 遗嘱消息：板子掉线时手机立刻知道（需要 retained） */
  const bool ok = g_mqtt.connect(g_clientId, nullptr, nullptr,
                                 g_topicState, 1, true, "{\"online\":false}");
  if (!ok) {
#if SERIAL_DEBUG
    Serial.printf("[mqtt] connect failed, state=%d\n", g_mqtt.state());
#endif
    return false;
  }
  g_mqtt.subscribe(g_topicCmd, 1);
  g_mqttOk = true;
  g_dirty = true;
#if SERIAL_DEBUG
  Serial.println("[mqtt] connected");
#endif
  return true;
}

static void serviceMqtt(uint32_t now) {
  if (!g_wifiOk) { g_mqttOk = false; return; }

  if (g_mqtt.connected()) {
    if (!g_mqttOk) { g_mqttOk = true; g_dirty = true; }
    return;
  }
  if (g_mqttOk) { g_mqttOk = false; g_dirty = true; }
  if (now - g_lastMqttTry < MQTT_RETRY_MS) return;
  g_lastMqttTry = now;
  if (tryConnectMqtt()) publishState();
}

static void publishJson(const char *topic, JsonDocument &doc, bool retain) {
  char buf[512];
  const size_t n = serializeJson(doc, buf, sizeof(buf));
  if (n == 0) return;
  g_mqtt.publish(topic, buf, retain);
}

/* 回调里不能 publish，先存下来，等 loop 里再发 */
static char g_deferNotify[64];
static void deferNotify(const char *text) {
  strncpy(g_deferNotify, text, sizeof(g_deferNotify) - 1);
  g_deferNotify[sizeof(g_deferNotify) - 1] = 0;
}

static void publishNotify(const char *text) {
  if (!g_mqttOk) return;
  JsonDocument doc;
  doc["t"] = text;
  publishJson(g_topicNotify, doc, false);
}

static void publishState() {
  if (!g_mqttOk) return;
  JsonDocument doc;
  doc["online"] = true;
  doc["page"]   = g_page;
  doc["menu"]   = g_menu;
  doc["msgs"]   = g_msgCount;
  doc["rssi"]   = WiFi.RSSI();
  doc["ip"]     = WiFi.localIP().toString();
  doc["up"]     = (uint32_t)(millis() / 1000);
  doc["heap"]   = (uint32_t)ESP.getFreeHeap();
  doc["min"]    = (uint32_t)ESP.getMinFreeHeap();
  doc["v"]      = FW_VERSION;
  doc["rst"]    = resetReasonStr();
  doc["app"]    = (uint32_t)ESP.getSketchSize();
  doc["part"]   = (uint32_t)(ESP.getSketchSize() + ESP.getFreeSketchSpace());
  doc["ssid"]   = g_ssid;
  publishJson(g_topicState, doc, true);   // retained：手机一上线就看到最新状态
  g_lastPub = millis();
}

/* ================================ 远程升级 ================================ */
#define OTA_URL_MAX 200

static char g_otaUrl[OTA_URL_MAX];
static char g_otaMd5[33];
static bool g_otaPending = false;
static bool g_otaValidated = false;
static volatile int g_otaPct = -1;

static void requestOta(const char *url, const char *md5, const char *token) {
  if (!url || strncmp(url, "https://", 8) != 0) {
    deferNotify("升级取消：地址必须是 https");
    return;
  }
  if (OTA_TOKEN[0] != 0 && strcmp(token ? token : "", OTA_TOKEN) != 0) {
    deferNotify("升级取消：token 不对");
    return;
  }
  strncpy(g_otaUrl, url, sizeof(g_otaUrl) - 1);
  g_otaUrl[sizeof(g_otaUrl) - 1] = 0;
  g_otaMd5[0] = 0;
  if (md5) {
    strncpy(g_otaMd5, md5, sizeof(g_otaMd5) - 1);
    g_otaMd5[sizeof(g_otaMd5) - 1] = 0;
  }
  g_otaPending = true;
  deferNotify("升级开始，设备会短暂离线");
}

/* 手机发来的命令：转成和按键一模一样的虚拟事件 */
static void onMqtt(char *topic, uint8_t *payload, unsigned int len) {
  (void)topic;
  g_inCb = true;
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, payload, len);
  if (err) {
#if SERIAL_DEBUG
    Serial.printf("[mqtt] bad json: %s\n", err.c_str());
#endif
    g_inCb = false;
    return;
  }

  const char *k = doc["k"] | "";
  if      (!strcmp(k, "a"))  pushEvent(EV_A_CLICK);
  else if (!strcmp(k, "ad")) pushEvent(EV_A_DOUBLE);
  else if (!strcmp(k, "al")) pushEvent(EV_A_LONG);
  else if (!strcmp(k, "b"))  pushEvent(EV_B_CLICK);
  else if (!strcmp(k, "bd")) pushEvent(EV_B_DOUBLE);
  else if (!strcmp(k, "bl")) pushEvent(EV_B_LONG);
  else if (!strcmp(k, "page")) {
    const int n = doc["n"] | 0;
    g_page = (uint8_t)((n % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT);
    g_dirty = true;
  } else if (!strcmp(k, "msg")) {
    pushMsg(doc["t"] | "");
  } else if (!strcmp(k, "diag")) {
    g_lastPub = 0;                      // 下一轮 loop 立刻重发状态
    deferNotify("诊断已上报");
  } else if (!strcmp(k, "ota")) {
    requestOta(doc["url"] | "", doc["md5"] | "", doc["token"] | "");
  } else if (!strcmp(k, "wifi")) {
    const char *ssid = doc["ssid"] | "";
    const char *pass = doc["pass"] | "";
    if (ssid[0]) {
      setWifiCreds(ssid, pass);         // 写 NVS 并立刻重连
      deferNotify("WiFi 已更新，重连中");
    }
  }
  g_inCb = false;
}

/* ================================ 界面绘制 ================================ */
#if SHOW_CHINESE
  #define FONT_CN u8g2_font_wqy12_t_gb2312
#else
  #define FONT_CN u8g2_font_6x10_tf
#endif
#define FONT_SM u8g2_font_6x10_tf      // 纯 ASCII 的小字（数字、单位）

/*
 * 版面：标题条 0..12（反白），三行正文基线 30 / 43 / 56（行距 13，正好放过 11px 的字）。
 * 中文一律用 drawUTF8 —— drawStr 是"按字节查字形"，中文会变成乱码。
 */
#define TITLE_H   13
#define ROW1      30
#define ROW2      43
#define ROW3      56

static void drawTitle(const char *txt) {
  u8g2.setFont(FONT_CN);
  u8g2.drawBox(0, 0, 128, TITLE_H);
  u8g2.setDrawColor(0);                       // 透明模式：只把字上的点清零
  const int w = u8g2.getUTF8Width(txt);
  u8g2.drawUTF8((128 - w) / 2, TITLE_H - 3, txt);
  u8g2.setDrawColor(1);
}

static void drawRight(int y, const char *txt) {
  u8g2.drawUTF8(126 - u8g2.getUTF8Width(txt), y, txt);
}

static void drawStatusPage() {
  char buf[40];

  u8g2.setFont(FONT_CN);
  snprintf(buf, sizeof(buf), "WiFi %s", g_wifiOk ? "已连" : "断开");
  u8g2.drawUTF8(2, ROW1, buf);
  u8g2.setFont(FONT_SM);
  snprintf(buf, sizeof(buf), "%d dBm", (int)WiFi.RSSI());
  drawRight(ROW1, buf);

  u8g2.setFont(FONT_CN);
  snprintf(buf, sizeof(buf), "MQTT %s", g_mqttOk ? "在线" : "离线");
  u8g2.drawUTF8(2, ROW2, buf);
  u8g2.setFont(FONT_SM);
  snprintf(buf, sizeof(buf), "%lus", (unsigned long)(millis() / 1000));
  drawRight(ROW2, buf);

  u8g2.setFont(FONT_CN);
  snprintf(buf, sizeof(buf), "设备 %s", g_devId);
  u8g2.drawUTF8(2, ROW3, buf);
  u8g2.setFont(FONT_SM);
  snprintf(buf, sizeof(buf), "msg %u", g_msgCount);
  drawRight(ROW3, buf);
}

static void drawMsgPage() {
  u8g2.setFont(FONT_CN);
  if (g_msgCount == 0) {
    u8g2.drawUTF8(40, ROW2, "暂无消息");
    return;
  }
  for (int i = 0; i < 3; i++) {
    const int idx = (g_msgHead - 1 - i + 3) % 3;   // 最新的在最上面
    if (g_msg[idx][0] == 0) continue;
    u8g2.drawUTF8(2, ROW1 + i * 13, g_msg[idx]);   // 超出屏幕的字 u8g2 自己会裁掉
  }
}

static void drawMenuPage() {
  static const char *const items[3] = {"发送问候", "清空消息", "重启设备"};
  u8g2.setFont(FONT_CN);
  for (int i = 0; i < 3; i++) {
    const int y = ROW1 + i * 13;
    if (i == g_menu) {
      u8g2.drawBox(0, y - 11, 128, 13);
      u8g2.setDrawColor(0);
      u8g2.drawUTF8(6, y, items[i]);
      u8g2.setDrawColor(1);
    } else {
      u8g2.drawUTF8(6, y, items[i]);
    }
  }
}

static void draw() {
  u8g2.clearBuffer();
  switch (g_page) {
    case PAGE_STATUS: drawTitle("状态"); drawStatusPage(); break;
    case PAGE_MSG:    drawTitle("消息"); drawMsgPage();    break;
    case PAGE_MENU:   drawTitle("菜单"); drawMenuPage();   break;
    default: break;
  }
  u8g2.sendBuffer();
  g_lastDraw = millis();
}

/* 升级时的专用画面：进度条比什么都让人安心 */
static void drawOtaScreen(int pct) {
  char buf[16];
  if (pct < 0) pct = 0;
  u8g2.clearBuffer();
  drawTitle("升级中");
  u8g2.setFont(FONT_CN);
  u8g2.drawUTF8(2, ROW2, "正在下载固件");
  u8g2.setFont(FONT_SM);
  snprintf(buf, sizeof(buf), "%d%%", pct);
  drawRight(ROW2, buf);
  u8g2.drawFrame(2, ROW3 - 9, 124, 11);
  if (pct > 0) u8g2.drawBox(4, ROW3 - 7, (uint16_t)(120 * pct / 100), 7);
  u8g2.sendBuffer();
}

/* 阻塞式升级：下载 + 校验 + 写备份分区，成功后自动重启（走不到最后一行） */
static void doOta() {
  g_otaPending = false;
  g_otaPct = -1;
  drawOtaScreen(0);
  logLine("[ota] start %s\n", g_otaUrl);
  publishNotify("开始下载新固件");

  WiFiClientSecure tls;
  tls.setInsecure();                  // 不校验证书：省 flash，公网 https 够用
  httpUpdate.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);   // GitHub 会 302 到 CDN
  httpUpdate.rebootOnUpdate(true);
  if (g_otaMd5[0]) httpUpdate.setMD5sum(g_otaMd5);
  httpUpdate.onProgress([](int cur, int total) {
    if (total <= 0) return;
    const int pct = (int)((int64_t)cur * 100 / total);
    if (pct != g_otaPct) {
      g_otaPct = pct;
      drawOtaScreen(pct);
    }
  });

  const t_httpUpdate_return r = httpUpdate.update(tls, g_otaUrl, FW_VERSION);
  (void)r;
  /* 成功时上面已经重启了；能走到这里就是失败 */
  const String err = httpUpdate.getLastErrorString();
  logLine("[ota] failed: %s\n", err.c_str());
  publishNotify(err.c_str());
  drawOtaScreen(0);
  g_page = PAGE_STATUS;
  g_dirty = true;
}

/* ================================ 状态灯 ================================= */
static void updateLed(uint32_t now) {
  uint8_t r = 0, g = 0, b = 0;
  const bool blink = ((now / 400) % 2) == 0;
  if (g_mqttOk)       g = 12;                       // 绿：全部正常
  else if (g_wifiOk)  { if (blink) { r = 12; g = 7; } }   // 黄闪：有 WiFi 没 MQTT
  else                { if (blink) { r = 12; } }          // 红闪：没 WiFi
  rgbLedWrite(LED_PIN, r, g, b);
}

/* ================================ setup/loop ============================= */
static void buildIds() {
  const uint64_t mac = ESP.getEfuseMac();
  snprintf(g_devId, sizeof(g_devId), "%06X", (unsigned)(mac & 0xFFFFFF));
  snprintf(g_clientId, sizeof(g_clientId), "dsx-%s", g_devId);
  snprintf(g_topicCmd,    sizeof(g_topicCmd),    "%s/%s/cmd",    TOPIC_PREFIX, g_devId);
  snprintf(g_topicState,  sizeof(g_topicState),  "%s/%s/state",  TOPIC_PREFIX, g_devId);
  snprintf(g_topicNotify, sizeof(g_topicNotify), "%s/%s/notify", TOPIC_PREFIX, g_devId);
  snprintf(g_topicLog,    sizeof(g_topicLog),    "%s/%s/log",    TOPIC_PREFIX, g_devId);
}

void setup() {
#if SERIAL_DEBUG
  Serial.begin(115200);
#endif

  pinMode(KEY_A_PIN, INPUT_PULLUP);
  pinMode(KEY_B_PIN, INPUT_PULLUP);

  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(400000);
  u8g2.setI2CAddress(OLED_ADDR << 1);
  u8g2.begin();
  u8g2.setBusClock(400000);
  u8g2.setFontMode(1);              // 透明：反白文字只清像素，不铺底色

  buildIds();

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawUTF8(10, 28, "DeepSeek IoT " FW_VERSION);
  u8g2.drawUTF8(10, 44, "connecting wifi...");
  u8g2.sendBuffer();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  loadWifiCreds();
  WiFi.begin(g_ssid, g_pass);
  logLine("[boot] wifi ssid=%s\n", g_ssid);

  g_mqtt.setServer(MQTT_HOST, MQTT_PORT);
  g_mqtt.setCallback(onMqtt);
  g_mqtt.setBufferSize(512);
  g_mqtt.setKeepAlive(30);

  logLine("[boot] v" FW_VERSION " id=%s rst=%s\n", g_devId, resetReasonStr());
  logLine("[boot] cmd=%s\n", g_topicCmd);
  g_dirty = true;
}

void loop() {
  const uint32_t now = millis();

  /* 1. 按键（非阻塞） */
  pollOne(g_btn[0], true,  now);
  pollOne(g_btn[1], false, now);

  /* 2. 网络 */
  serviceWifi(now);
  serviceMqtt(now);
  g_mqtt.loop();

  /* 2.5 回调里攒下的提示，出了回调再发 */
  if (g_deferNotify[0]) {
    publishNotify(g_deferNotify);
    g_deferNotify[0] = 0;
  }

  /* 2.6 远程升级：命令到了就阻塞执行（升级期间掉线是正常的） */
  if (g_otaPending) {
    doOta();
    return;
  }

  /* 2.7 新固件跑通了就告诉 bootloader"这个版本别再回滚"（必须连上 MQTT 之后） */
  if (g_mqttOk && !g_otaValidated) {
    g_otaValidated = true;
    esp_ota_mark_app_valid_cancel_rollback();
  }

  /* 3. 事件处理：按键和手机命令走同一条路径 */
  uint8_t ev;
  while ((ev = popEvent()) != EV_NONE) handleEvent(ev);

  /* 4. 状态上报（变更立即发，平时 5s 心跳） */
  if (g_mqttOk && (now - g_lastPub >= STATE_PUB_MS)) publishState();

  /* 5. 重绘：变了就画；状态页每秒刷一次运行时长 */
  if (g_dirty || now - g_lastDraw >= FRAME_MS) {
    draw();
    if (g_dirty && g_mqttOk) publishState();   // 状态变了立刻同步给手机
    g_dirty = false;
  }

  /* 6. 状态灯 */
  updateLed(now);
}
