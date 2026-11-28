//  旅行天气时钟 —— 重构版（模块拆分 + 状态对象 + 非阻塞网络）
// WiFi(NVS持久化+AP配网门户) + NTP + 心知天气 + IP自动定位 + WebServer控制页 + LEDC背光调光
// 板卡: 天问 twen51 ESP32C3-Pro | 大屏 2.4" ST7789 SPI | 板载 OLED 状态屏
//
// 模块划分（本文件只做对象定义、初始化与调度）：
//   app_state.h    共享状态结构 + 单写者约定
//   config_store.h 配置 NVS 读写（返回持久化结果）
//   display_panel.h双屏硬件对象与初始化
//   cn_draw.h      中文字模绘制
//   scene_engine.h 场景调色板/底图/粒子
//   display_ui.h   时钟/日期/面板/状态行
//   net_service.h  WiFi 状态机 + 天气/定位后台任务
//   web_portal.h   控制页与 API 路由
//
// 分区方案必须 Huge APP (3MB)

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include "app_state.h"
#include "config_store.h"
#include "cn_draw.h"
#include "sensor.h"
#include "display_panel.h"
#include "scene_engine.h"
#include "display_ui.h"
#include "net_service.h"
#include "web_portal.h"

// ============ 全局对象（结构定义见 app_state.h）============
AppConfig    cfg;
WeatherState wx;
NetState     net;
SensorState  sen;
uint32_t     cfgVer = 0;   // 城市/显示名每变更一次 +1（天气任务版本绑定，见 app_state.h）
bool         uiDirty = false;
WebServer    server(80);
DNSServer    dns;
LGFX         tft;
LGFX_OLED    oled;

// ============ 初始化 ============
void setup() {
  Serial.begin(115200);
  sensorInit();                  // Wire 必须先占住 I2C 端口，oled.init() 才会走 LovyanGFX 共享路径
  initDisplay();
  drawCNText(tft, 100, 100, "启动中", C_FG, C_BG);

  loadConfig(cfg);
  netInit();                     // 天气/定位后台任务（必须先于任何 netRequestJob）
  ledcAttach(18, 5000, 8);       // BLK 背光 PWM 5kHz 8bit
  applyBrightness();
  sceneInit();
  randomSeed(esp_random());
  precipInit();

  setupServerRoutes();           // 只注册路由；server.begin() 必须等网络接口就绪后再调

  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
      Serial.printf("[WiFi事件] STA断开 reason=%d\n", info.wifi_sta_disconnected.reason);
    else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED)
      Serial.println("[WiFi事件] STA已关联");
    else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP)
      Serial.printf("[WiFi事件] 获得IP %s\n", WiFi.localIP().toString().c_str());
  });

  // 开机连网：发起连接（状态机）→ 同步等待 → 失败进配网。开机/网页换网/自愈共用同一状态机
  if (connRunBlocking(cfg.ssid, cfg.pass, 12000)) {
    updateScene(true);           // 渲染场景底图（内含文字补画）
    drawOled();
  } else {
    Serial.println("WiFi: FAIL, 进入配网模式");
    startPortal();
  }
}

// ============ 主循环：调度器（所有阻塞操作都在状态机/后台任务里）============
void loop() {
  if (net.portal) dns.processNextRequest();
  server.handleClient();         // 非阻塞：连接与天气都在别处推进，动画不再被卡停
  connTick();                    // WiFi 状态机（异步扫描 + 轮询连接）
  sensorTick();                  // 传感器：内部控节奏，命令与取数分两段，零阻塞

  // 天气结果落地：任务回传完整结果，这里统一提交 wx 并立即重绘（主循环是唯一写者）。
  // 过期结果（请求在途时城市被改）丢弃，并立即为当前配置补发刷新
  WeatherUpdate u;
  if (pollWeatherUpdate(u)) {
    if (commitWeatherUpdate(u)) {
      if (!net.portal) updateScene(true);
    } else if (wx.phase != WeatherPhase::FETCHING) {
      // 过期结果丢弃后补发刷新；但若当前版本已有请求在途（/api/city 已经发过），
      // 再发一次就是同一城市连查两遍，白白多烧一次配额
      requestWeatherFetch(cfg.city, cfg.disp);
    }
  }

  // 领取定位结果（网络任务不写 cfg，由这里落盘）
  NetResult r;
  if (pollNetResult(r)) {
    if (r.ok) {
      snprintf(cfg.city, sizeof(cfg.city), "%s", r.city);
      snprintf(cfg.disp, sizeof(cfg.disp), "%s", r.city);
      cfgVer++;                                              // 城市变更：旧结果判过期
      if (!saveConfig(cfg)) snprintf(net.msg, sizeof(net.msg), "定位成功但保存失败");
      requestWeatherFetch(cfg.city, cfg.disp);
    } else {
      snprintf(net.msg, sizeof(net.msg), "定位失败，稍后重试");
    }
  }

  // 1Hz 节拍：时钟/昼夜/整点对时/夜间调光（NTP 异步：net.timeValid 在这里首次置位）
  static uint32_t lastTick = 0;
  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    applyBrightness();           // 光照优先自动调光；BH1750 失败退回 22:00-6:00 时间近似
    if (!net.portal) {
      // 传感器两行：状态翻转立即重绘，否则 5s 刷一次（数值变化慢，避免整屏闪）
      static bool lastSht = false, lastBh = false;
      static uint32_t lastSenDraw = 0;
      if (sen.shtOk != lastSht || sen.bhOk != lastBh || millis() - lastSenDraw >= 5000) {
        lastSht = sen.shtOk;
        lastBh = sen.bhOk;
        lastSenDraw = millis();
        drawSensorPanel();
      }
    }
    updateScene(false);          // 天气文字/昼夜切换 → 场景联动
    struct tm t;
    if (getLocalTime(&t, 0)) {
      if (!net.timeValid) { net.timeValid = true; uiDirty = true; }  // 首次同步成功，整屏补日期
      static int lastSec = -1, lastMin = -1;
      if (t.tm_sec != lastSec) {
        lastSec = t.tm_sec;
        if (!net.portal) {
          if (t.tm_min != lastMin) {
            lastMin = t.tm_min;
            drawClock();
            if (t.tm_sec == 0) { drawDate(); drawStatus(); }
          } else {
            drawClockSecOnly();
          }
          if (t.tm_min == 0 && t.tm_sec == 0)
            configTzTime("CST-8", "ntp.aliyun.com", "ntp1.aliyun.com", "time1.cloud.tencent.com");
        }
      }
    }
    drawOled();                  // 每 1s 刷新状态屏（配网/离线模式也要刷）
  }

  // 天气拉取：首次等 NTP（证书有效期校验依赖系统时钟）；
  // 之后按最近一次尝试结果定节奏——成功 10 分钟 / 失败 30 秒。
  // 不设 FETCHING 守卫：在途时间 ≪ 调度间隔，重复受理由 cfgVer 过期丢弃兜底（R3）
  if (net.phase == WifiPhase::ONLINE && !net.portal && net.timeValid &&
      (wx.phase == WeatherPhase::EMPTY ||
       millis() - wx.lastFetchTryMs > (wx.phase == WeatherPhase::OK ? 600000UL : 30000UL))) {
    requestWeatherFetch(cfg.city, cfg.disp);
  }

  // 配网模式下每 2 分钟自动重试已存热点（keepAP：重试期间热点保持可用，手机不掉线）
  static uint32_t lastPortalRetry = 0;
  if (net.portal && !connBusy() && !portalExitPending() && millis() - lastPortalRetry >= 120000) {
    lastPortalRetry = millis();
    Serial.println("配网模式: 重试已存热点...");
    // 盲连（doScan=false）：网页 /api/scan 可能正在扫描，两边抢同一份 scanComplete
    // 结果会让状态机误判"没扫到"而退化；成功后 connFinish 自动退配网
    connStart(cfg.ssid, cfg.pass, 8000, true, false, false);
  }

  // 云漂移 / 日光呼吸：每 300ms 仅重绘场景动画区（y<200），顺滑不闪底栏
  static uint32_t lastDrift = 0;
  if (!net.portal && bandOK && (hasClouds() || curDay != DayPhase::NIGHT) && millis() - lastDrift >= 300) {
    lastDrift = millis();
    driftStep++;
    renderAnimFrame();
  }
  // 雨雪粒子 75ms
  static uint32_t lastPrecip = 0;
  if (!net.portal && hasPrecip() && millis() - lastPrecip >= 75) {
    lastPrecip = millis();
    precipTick();
  }
  // 雷阵雨闪电 80ms
  static uint32_t lastThunder = 0;
  if (!net.portal && curWx == WeatherKind::THUNDER && millis() - lastThunder >= 80) {
    lastThunder = millis();
    thunderTick();
  }
  // 星星异步呼吸闪烁 450ms
  static uint32_t lastStar = 0;
  if (!net.portal && isNightStars() && millis() - lastStar >= 450) {
    lastStar = millis();
    starTwinkle();
  }

  if (uiDirty && !net.portal) {
    uiDirty = false;
    updateScene(true);           // 全量重绘（可能刚从配网页面切回）
    drawOled();
  }
  delay(30);
}
