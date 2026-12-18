#pragma once
// ============ 网络服务：WiFi 连接状态机 + 天气/定位后台任务 ============
// 设计要点：
//   1. 主循环永不阻塞 —— 连接用异步扫描 + 状态机推进；天气/定位 I/O 在 FreeRTOS 任务里跑
//   2. 状态所有权 —— cfg/wx/net 全部只由主循环上下文写；任务只做 I/O，经队列收活、
//      经结果槽回传完整结果，由主循环统一提交状态并触发重绘（避免跨任务写共享结构）
//   3. 候选 WiFi 凭据先验证后保存（connReq.saveOnOk），失败保留原配置并回连原网络
//   4. 请求受理必须确认：队列满时调用方拿到 false，可明确报"忙"，不做假成功
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "app_state.h"
#include "config_store.h"
#include "root_ca.h"
#include "display_ui.h"

// 凭据不入库：把 secrets.example.h 复制为 secrets.h 并填入自己的 key（该文件已被 .gitignore 忽略）
#if __has_include("secrets.h")
#include "secrets.h"
#else
#define WX_API_KEY   ""
#define AMAP_API_KEY ""
#endif
static const char API_KEY[]  = WX_API_KEY;    // 心知天气
static const char AMAP_KEY[] = AMAP_API_KEY;  // 高德 Web 服务：IP 定位免费档 5000 次/日、QPS 3

inline String urlEncode(const char* s) {
  String out; char b[4];
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { sprintf(b, "%%%02X", c); out += b; }
  }
  return out;
}

// HTTPClient 负数错误码 → 可读短词（面板小字与串口日志用）
inline const char* httpErrStr(int code) {
  switch (code) {
    case -1:  return "连接被拒";
    case -4:  return "未连接";
    case -5:  return "连接中断";
    case -8:  return "内存不足";
    case -11: return "读超时";
    default:  return "网络错误";
  }
}

// ============ 后台任务：天气 / 定位（只做 I/O）============
enum class NetJob : uint8_t { FETCH_WEATHER, LOCATE };
struct NetJobMsg {
  NetJob type;
  char   city[CFG_CITY_LEN];   // 任务快照：避免与主循环写 cfg 竞争
  char   disp[CFG_DISP_LEN];
  uint32_t ver;                // 入队时的 cfgVer：结果带回用于判过期（R3）
};
// 定位结果：任务不写 cfg，由主循环领取后落盘
struct NetResult { bool ok; char city[CFG_CITY_LEN]; uint32_t ver; };
// 天气结果：完整一份回传，主循环领取后统一提交 wx（一次提交一个完整结果，无跨任务脏写）
struct WeatherUpdate {
  bool ok;
  char text[24];
  int  temp, code;
  char city[CFG_DISP_LEN];     // 显示名快照（来自任务参数）
  char err[16];
  uint32_t ver;                // 入队时的 cfgVer
};

static QueueHandle_t netJobQ = nullptr;
static portMUX_TYPE  resMux  = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE  upMux   = portMUX_INITIALIZER_UNLOCKED;
static NetResult     lastResult;
static volatile bool resultAvail = false;
static WeatherUpdate wxUpdate;
static volatile bool wxUpdateAvail = false;

inline void postNetResult(const NetResult& r) {
  taskENTER_CRITICAL(&resMux);
  lastResult = r;
  resultAvail = true;
  taskEXIT_CRITICAL(&resMux);
}

inline bool pollNetResult(NetResult& out) {     // 主循环调用
  bool av;
  taskENTER_CRITICAL(&resMux);
  av = resultAvail;
  if (av) { out = lastResult; resultAvail = false; }
  taskEXIT_CRITICAL(&resMux);
  return av;
}

inline void postWeatherUpdate(const WeatherUpdate& u) {
  taskENTER_CRITICAL(&upMux);
  wxUpdate = u;
  wxUpdateAvail = true;
  taskEXIT_CRITICAL(&upMux);
}

inline bool pollWeatherUpdate(WeatherUpdate& out) {   // 主循环调用
  bool av;
  taskENTER_CRITICAL(&upMux);
  av = wxUpdateAvail;
  if (av) { out = wxUpdate; wxUpdateAvail = false; }
  taskEXIT_CRITICAL(&upMux);
  return av;
}

// 仅主循环调用（wx 唯一写者 = 主循环，无需临界区）：提交一份完整天气结果。
// 返回 false = 结果已过期（请求在途时城市被更改）：调用方应丢弃并为当前配置补发刷新
inline bool commitWeatherUpdate(const WeatherUpdate& u) {
  if (u.ver != cfgVer) {
    Serial.printf("[天气] 丢弃过期结果 (%s)\n", u.city);
    return false;
  }
  wx.phase = u.ok ? WeatherPhase::OK : WeatherPhase::FAILED;
  if (u.ok) {
    snprintf(wx.text, sizeof(wx.text), "%s", u.text);
    wx.temp = u.temp;
    wx.code = u.code;
    snprintf(wx.city, sizeof(wx.city), "%s", u.city);
    wx.hasData = true;
    time(&wx.lastFetchT);
    wx.err[0] = 0;
  } else {
    snprintf(wx.err, sizeof(wx.err), "%s", u.err);
  }
  return true;
}

static void doFetchWeather(const NetJobMsg& job) {
  WeatherUpdate u;
  u.ok = false; u.text[0] = 0; u.temp = 0; u.code = 0; u.err[0] = 0;
  u.ver = job.ver;
  snprintf(u.city, sizeof(u.city), "%s", job.disp);
  WiFiClientSecure sec; sec.setCACert(ROOT_CA_DIGICERT_G2);   // 根证书校验防中间人；有效期检查依赖系统时间
  HTTPClient http;
  String url = String("https://api.seniverse.com/v3/weather/now.json?key=") + API_KEY +
               "&location=" + urlEncode(job.city) + "&language=zh-Hans&unit=c";
  if (http.begin(sec, url)) {
    http.setTimeout(10000);
    int code = http.GET();
    // 响应体只能取一次：getString() 从底层 TCP 流读取并消耗，再次调用只会拿到空串。
    // 缓存到 body 供日志与解析共用（定位曾因连取两次而 100% 解析失败）
    String body = (code > 0) ? http.getString() : String();
    if (code == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, body.c_str())) {
        JsonVariant vt = doc["results"][0]["now"]["text"];
        if (!vt.isNull()) {
          snprintf(u.text, sizeof(u.text), "%s", vt.as<const char*>());
          u.temp = doc["results"][0]["now"]["temperature"].as<int>();
          u.code = doc["results"][0]["now"]["code"].as<int>();
          u.ok = true;
          Serial.printf("天气: %s %dC code=%d (%s)\n", u.text, u.temp, u.code, u.city);
        } else snprintf(u.err, sizeof(u.err), "数据为空");
      } else snprintf(u.err, sizeof(u.err), "JSON错误");   // 注意 u.err 只有 16 字节，别放更长的 UTF-8
    } else {
      Serial.printf("天气 HTTP %d\n", code);
      Serial.printf("[诊断] URL: %s\n", url.c_str());
      Serial.printf("[诊断] body: %.240s\n", body.c_str());
      if (code < 0) snprintf(u.err, sizeof(u.err), "%s", httpErrStr(code));
      else snprintf(u.err, sizeof(u.err), "HTTP%d", code);
    }
    http.end();
  } else snprintf(u.err, sizeof(u.err), "连接失败");
  postWeatherUpdate(u);
}

// 高德 IP 定位（HTTPS+根证书校验）。免费档 5000次/日、QPS3，Web 层另有 60s 限流。
// 仅解析结果经 NetResult 回传主循环落盘 cfg（任务不写 cfg）。仅 IPv4、不解析国外 IP；
// city 为空数组（直辖市/解析失败）回退 province，"局域网"视为失败。
static void doLocate(uint32_t ver) {
  NetResult r{}; r.ver = ver;
  WiFiClientSecure sec; sec.setCACert(ROOT_CA_GLOBALSIGN_R3);
  HTTPClient http;
  String url = String("https://restapi.amap.com/v3/ip?key=") + AMAP_KEY + "&output=json";
  if (http.begin(sec, url)) {
    http.setTimeout(8000);
    int code = http.GET();
    // 只取一次响应体：getString() 直接消费 TCP 流，第二次必得到空串（定位必败的真因）
    String body = (code > 0) ? http.getString() : String();
    Serial.printf("[诊断] amap HTTP %d body: %.240s\n", code, body.c_str());
    if (code == 200) {
      JsonDocument doc;
      if (!deserializeJson(doc, body.c_str())) {
        const char* info = doc["info"] | "?";
        const char* infocode = doc["infocode"] | "?";
        if (strcmp(doc["status"] | "", "1") == 0) {
          JsonVariant vc = doc["city"];
          const char* city = vc.is<const char*>() ? vc.as<const char*>() : nullptr;
          if (!city || !city[0]) {
            JsonVariant vp = doc["province"];
            city = vp.is<const char*>() ? vp.as<const char*>() : nullptr;
          }
          if (city && city[0] && strcmp(city, "局域网") != 0) {
            char buf[24];
            snprintf(buf, sizeof(buf), "%s", city);
            size_t n = strlen(buf);
            if (n >= 3 && strcmp(buf + n - 3, "市") == 0) buf[n - 3] = 0;   // 去"市"后缀，与手填格式一致
            if (buf[0] && strlen(buf) <= 20) { snprintf(r.city, sizeof(r.city), "%s", buf); r.ok = true; }
          }
        }
        if (!r.ok) Serial.printf("定位失败: info=%s infocode=%s\n", info, infocode);   // 10003=配额超限 10001=key无效
      }
    } else Serial.printf("定位 HTTP %d\n", code);
    http.end();
  } else Serial.println("定位: 连接失败");
  Serial.printf("定位 %s\n", r.ok ? "OK" : "失败");
  postNetResult(r);
}

static void netTaskFunc(void*) {
  for (;;) {
    NetJobMsg m;
    if (xQueueReceive(netJobQ, &m, portMAX_DELAY) != pdTRUE) continue;
    if (m.type == NetJob::FETCH_WEATHER) doFetchWeather(m);
    else if (m.type == NetJob::LOCATE)   doLocate(m.ver);
  }
}

// 受理必须确认：返回 false = 队列满/任务未起，调用方应报"忙"而非假成功
inline bool netRequestJob(NetJob type, const char* city, const char* disp) {
  if (!netJobQ) return false;
  NetJobMsg m;
  m.type = type;
  m.ver = cfgVer;              // 入队即绑定当前配置版本（R3：过期结果在提交时丢弃）
  snprintf(m.city, sizeof(m.city), "%s", city ? city : "");
  snprintf(m.disp, sizeof(m.disp), "%s", disp ? disp : "");
  return xQueueSend(netJobQ, &m, 0) == pdTRUE;
}

// 仅主循环调用：受理成功才标记"刷新中"并记录尝试时间（调度据此计节奏）
inline bool requestWeatherFetch(const char* city, const char* disp) {
  if (!netJobQ) {
    wx.phase = WeatherPhase::FAILED;
    snprintf(wx.err, sizeof(wx.err), "任务失败");
    return false;
  }
  if (!netRequestJob(NetJob::FETCH_WEATHER, city, disp)) return false;
  wx.phase = WeatherPhase::FETCHING;
  wx.lastFetchTryMs = millis();
  return true;
}

// 手动保存和自动定位使用相同的提交路径。失效旧城市的缓存，保留同城刷新失败时的有效值。
inline bool setWeatherCity(const char* city, const char* disp) {
  if (strcmp(cfg.city, city) || strcmp(cfg.disp, disp)) wx = WeatherState{};
  snprintf(cfg.city, sizeof(cfg.city), "%s", city);
  snprintf(cfg.disp, sizeof(cfg.disp), "%s", disp);
  ++cfgVer;   // 即使重复保存同城，也撤销之前的定位操作
  uiDirty = true;
  return saveConfig(cfg);
}

inline bool netInit() {
  netJobQ = xQueueCreate(4, sizeof(NetJobMsg));
  if (!netJobQ) return false;
  if (xTaskCreatePinnedToCore(netTaskFunc, "nettask", 8192, nullptr, 1, nullptr, 0) != pdPASS) {
    vQueueDelete(netJobQ);
    netJobQ = nullptr;
    return false;
  }
  return true;
}

// ============ 配网门户（热点 + DNS + 服务已就绪时开启）============
// 监听状态：server.begin() 只在网络接口真的重建后调用一次。接口未变时重开监听纯属多余，
// 且上板曾因 begin 时机不对死锁（见 86c4030「黑白屏真因」），不要每次重连都调
static bool     serverStarted = false;
// 连接成功 → 关热点的延迟窗口：先让前端轮询取走 wifiOp=ok 与新 IP，再撤热点
static uint32_t portalExitAtMs = 0;
inline bool portalExitPending() { return portalExitAtMs != 0; }

// 热点启动失败时回到 STA；无已存网络则稍后重试热点，按键可立即重试。
static uint32_t portalFailedAt = 0;

inline bool enterAPMode() {
  uint64_t m = ESP.getEfuseMac();
  char apName[40];
  snprintf(apName, sizeof(apName), "WeatherClock-%04X", (uint16_t)(m >> 24));
  if (!WiFi.mode(WIFI_AP_STA)) return false;
  WiFi.disconnect();
  if (!WiFi.softAP(apName, "12345678")) return false;
  dns.stop();
  // DNS 仅用于自动弹窗，失败时仍可直接访问热点 IP。
  if (!dns.start(53, "*", WiFi.softAPIP())) Serial.println("配网 DNS 启动失败，请直接访问热点 IP");
  server.begin();
  serverStarted = true;
  Serial.printf("配网热点: %s ip=%s\n", apName, WiFi.softAPIP().toString().c_str());
  return true;
}

inline void exitPortal() {
  net.portal = false;
  net.manualPortal = false;
  dns.stop();
  WiFi.mode(WIFI_STA);
}

// 延迟退网窗口到期处理（connTick 每轮调用）：先确认 STA 仍在线，再关热点、重建监听
static void portalExitTick() {
  if (!portalExitAtMs || (int32_t)(millis() - portalExitAtMs) < 0) return;
  portalExitAtMs = 0;
  if (WiFi.status() != WL_CONNECTED) {          // 窗口内又掉线：留在配网让用户重试
    net.phase = WifiPhase::OFFLINE;
    net.op = WifiOp::FAIL;
    snprintf(net.msg, sizeof(net.msg), "连接后掉线，仍在配网模式");
    return;
  }
  exitPortal();                                 // AP_STA → STA：监听必然失效，需重建
  server.begin();
  serverStarted = true;
  uiDirty = true;
  Serial.println("[网络] 配网完成，热点已关闭");
}

inline void onWifiReady() {
  configTzTime("CST-8", "ntp.aliyun.com", "ntp1.aliyun.com", "time1.cloud.tencent.com");
  // 不阻塞等 NTP：对时由主循环每秒 getLocalTime 探测置位 net.timeValid；
  // 证书有效期校验依赖系统时间，首次天气拉取由主循环在 timeValid 后触发
  uiDirty = true;
}

// ============ WiFi 连接状态机（非阻塞，loop 每轮 connTick 推进）============
// IDLE → SCANNING（异步扫描）→ CONNECTING（轮询状态）→ IDLE
enum class ConnStep : uint8_t { IDLE, SCANNING, CONNECTING };
struct ConnReq {
  char     ssid[33];
  char     pass[64];
  bool     keepAP;      // 测试期间保持热点
  bool     saveOnOk;    // 成功后写入 NVS（网页换网=是；开机/自愈=否）
  uint32_t t0;
  uint32_t timeoutMs;
};
static ConnStep connStep = ConnStep::IDLE;
static ConnReq  connReq;
// 运行期自愈状态（仅主循环 connTick 推进）：
//   ONLINE 失联持续 10s → 主动重连；曾联网后 OFFLINE → 30s 统一重试
static uint32_t dropSinceMs = 0;
static uint32_t lastReconnMs = 0;
static bool     netWasUp = false;

inline bool connBusy() { return connStep != ConnStep::IDLE; }

static void connStart(const char* ssid, const char* pass, uint32_t timeoutMs,
                      bool keepAP, bool saveOnOk, bool doScan = true) {
  snprintf(connReq.ssid, sizeof(connReq.ssid), "%s", ssid);
  snprintf(connReq.pass, sizeof(connReq.pass), "%s", pass);
  connReq.keepAP = keepAP;
  connReq.saveOnOk = saveOnOk;
  connReq.t0 = millis();
  connReq.timeoutMs = timeoutMs;
  dropSinceMs = 0;
  // 上板实测（错密码回退场景）：候选连接失败后 SDK 自动重连仍在锤，
  // 此时不 disconnect 就发起扫描/begin 会报 "sta is connecting, cannot set
  // config" 并卡死。必须先断开在途连接，并把重连权交给本状态机（自愈已实现）
  WiFi.disconnect();
  WiFi.setAutoReconnect(false);
  WiFi.mode(keepAP ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(false);                  // 关 modem 省电，防手机热点掉线
  if (doScan) {
    WiFi.scanNetworks(true);             // 异步扫描：定位目标 AP（双频同名取最强 BSSID）
    connStep = ConnStep::SCANNING;
    net.phase = WifiPhase::SCANNING;
    snprintf(net.msg, sizeof(net.msg), "扫描 %s...", connReq.ssid);
  } else {
    // 盲连：配网模式定时重试已存网络时用。不碰 WiFi 扫描结果，
    // 否则会与网页 /api/scan 抢同一份结果（对方 scanDelete 后本机只能盲连）
    WiFi.begin(connReq.ssid, connReq.pass);
    connReq.t0 = millis();
    connStep = ConnStep::CONNECTING;
    net.phase = WifiPhase::CONNECTING;
    snprintf(net.msg, sizeof(net.msg), "连接 %s...", connReq.ssid);
  }
  if (saveOnOk) {                        // 仅网页换网登记操作凭据，前端据此轮询结果
    net.op = WifiOp::SWITCHING;
    snprintf(net.opSsid, sizeof(net.opSsid), "%s", connReq.ssid);
  }
}

static void connFinish(bool ok) {
  connStep = ConnStep::IDLE;
  if (ok) {
    net.phase = WifiPhase::ONLINE;
    netWasUp = true;
    net.portalFailed = false;
    net.msg[0] = 0;
    Serial.printf("WiFi: OK IP=%s\n", WiFi.localIP().toString().c_str());
    if (connReq.saveOnOk) {              // 验证成功才提交 NVS
      snprintf(cfg.ssid, sizeof(cfg.ssid), "%s", connReq.ssid);
      snprintf(cfg.pass, sizeof(cfg.pass), "%s", connReq.pass);
      net.op = saveWifi(cfg) ? WifiOp::OK : WifiOp::UNSAVED;
      if (net.op == WifiOp::UNSAVED) snprintf(net.msg, sizeof(net.msg), "已联网但凭据保存失败");
    }
    if (net.portal) {
      // 配网成功：热点再留 4s，等手机端取走 wifiOp=ok 与新 IP 再关。
      // 关热点会重建接口，server.begin() 放到窗口到期后（portalExitTick）
      portalExitAtMs = millis() + 4000;
    } else if (!serverStarted) {         // 开机首次联网：接口就绪即起服务
      server.begin();
      serverStarted = true;
    }
    onWifiReady();
    return;
  }
  Serial.printf("[连接失败 status=%d]\n", WiFi.status());
  // 网页换网失败：立即回连原网络（候选凭据未写入 NVS，旧配置完好）
  if (connReq.saveOnOk && !net.portal) {
    net.op = WifiOp::FAIL;
    connStart(cfg.ssid, cfg.pass, 8000, false, false);
    return;
  }
  net.phase = WifiPhase::OFFLINE;
  snprintf(net.msg, sizeof(net.msg), "连接 %s 失败", connReq.ssid);
  if (connReq.saveOnOk) net.op = WifiOp::FAIL;
  if (net.portal) WiFi.disconnect();     // keepAP 始终保留热点，只取消失败的 STA 连接
}

static void connTick() {
  portalExitTick();          // 配网成功的延迟退网窗口（到期才关热点）
  // 运行期自愈（非配网、状态机空闲时）：掉线不再让 phase 卡在 ONLINE 撒谎
  if (connStep == ConnStep::IDLE && !net.portal) {
    if (net.phase == WifiPhase::ONLINE) {
      if (WiFi.status() == WL_CONNECTED) {
        dropSinceMs = 0;
      } else if (!dropSinceMs) {
        dropSinceMs = millis();          // 开始计失联时长（给 SDK 自动重连 10s 宽限）
      } else if (millis() - dropSinceMs >= 10000) {
        dropSinceMs = 0;
        Serial.println("[网络] ONLINE 失联 10s，发起重连");
        connStart(cfg.ssid, cfg.pass, 10000, false, false);
        return;
      }
    } else if (net.phase == WifiPhase::OFFLINE && netWasUp &&
               millis() - lastReconnMs >= 30000) {   // 曾联网后掉线：30s 统一重试
      lastReconnMs = millis();
      Serial.println("[网络] 离线 30s，重试连接");
      connStart(cfg.ssid, cfg.pass, 10000, false, false);
      return;
    }
  }
  if (connStep == ConnStep::SCANNING) {
    int n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING && millis() - connReq.t0 < 12000) return;   // 扫描中（12s 上限）
    if (n < 0) n = 0;                    // 未触发/失败/超时 → 盲连
    int best = -1;
    for (int i = 0; i < n; i++)
      if (WiFi.SSID(i) == connReq.ssid && (best < 0 || (int)WiFi.RSSI(i) > (int)WiFi.RSSI(best))) best = i;
    if (best >= 0) {
      Serial.printf("目标AP: %s ch=%ld rssi=%ld\n",
                    WiFi.SSID(best).c_str(), (long)WiFi.channel(best), (long)WiFi.RSSI(best));
      WiFi.begin(connReq.ssid, connReq.pass, WiFi.channel(best), WiFi.BSSID(best));
    } else {
      Serial.printf("扫描未发现 %s（共 %d 个网络），盲连\n", connReq.ssid, n);
      WiFi.begin(connReq.ssid, connReq.pass);
    }
    WiFi.scanDelete();
    connReq.t0 = millis();               // 连接超时从 begin 起算
    connStep = ConnStep::CONNECTING;
    net.phase = WifiPhase::CONNECTING;
    snprintf(net.msg, sizeof(net.msg), "连接 %s...", connReq.ssid);
    return;
  }
  if (connStep == ConnStep::CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) { connFinish(true); return; }
    if (millis() - connReq.t0 >= connReq.timeoutMs) connFinish(false);
  }
}

// 进入配网：必须在"状态机里"动手，否则热点起来后在途的 CONNECTING 仍会推进，
// 连上就把人从配网页面踢走（/api/portal 的经典症状）
inline void startPortal(bool manual = false) {
  connStep = ConnStep::IDLE;
  portalExitAtMs = 0;
  net.op = WifiOp::NONE;
  net.phase = WifiPhase::OFFLINE;
  uiDirty = true;
  net.portal = enterAPMode();
  net.manualPortal = net.portal && manual;
  net.portalFailed = !net.portal;
  if (net.portalFailed) {
    portalFailedAt = millis();
    dns.stop();
    WiFi.mode(WIFI_STA);
    snprintf(net.msg, sizeof(net.msg), "热点启动失败，请长按重试");
    Serial.println(net.msg);
    drawOled();
    return;
  }
  net.msg[0] = 0;
  drawPortalMain();
  drawOled();
}

// 仅开机使用：发起连接并同步等待状态机走完（开机画面本来就阻塞，与原版一致）
inline bool connRunBlocking(const char* ssid, const char* pass, uint32_t timeoutMs) {
  connStart(ssid, pass, timeoutMs, false, false);
  uint32_t t0 = millis();
  while (connBusy() && millis() - t0 < timeoutMs + 15000) { connTick(); delay(20); }
  return net.phase == WifiPhase::ONLINE;
}

// ============ 非阻塞 WiFi 扫描（/api/scan 用，轮询收结果）============
// 返回 true=仍在扫描；false=完成且结果已写入 arr
inline bool scanCollect(JsonArray arr, int maxN) {
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return true;
  if (n == WIFI_SCAN_FAILED) { WiFi.scanNetworks(true); return true; }   // 首次调用：触发
  for (int i = 0; i < n && arr.size() < maxN; i++) {
    if (!WiFi.SSID(i).length()) continue;   // 跳过隐藏网络（空名在下拉里无意义）
    JsonObject o = arr.add<JsonObject>();
    o["s"] = WiFi.SSID(i);
    o["q"] = WiFi.RSSI(i);
  }
  WiFi.scanDelete();
  return false;
}
