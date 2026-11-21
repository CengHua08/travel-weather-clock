#pragma once
// ============ 共享应用状态：跨模块数据的唯一定义点 ============
// 单写者约定（谁写、谁读，一眼看清）：
//   cfg      —— 只由主循环上下文写（Web 处理器 / 应用定位结果 / 连接成功提交）；网络任务只读快照
//   wx       —— 只由网络任务写（临界区成组提交 + seq 序号）；主循环只读
//   net      —— 只由主循环上下文写（WiFi 状态机 / NTP）；显示层只读
//   uiDirty  —— 置位者：net/app；消费者：主循环
#include <Arduino.h>
#include <time.h>
#include <WebServer.h>
#include <DNSServer.h>

constexpr size_t CFG_SSID_LEN = 33;
constexpr size_t CFG_PASS_LEN = 64;
constexpr size_t CFG_CITY_LEN = 24;
constexpr size_t CFG_DISP_LEN = 40;

// 配置（NVS 持久化，由 config_store 读写）
struct AppConfig {
  char    ssid[CFG_SSID_LEN] = "test";
  char    pass[CFG_PASS_LEN] = "YOUR_WIFI_PASSWORD";
  char    city[CFG_CITY_LEN] = "湘潭";     // 天气查询城市（地级市）
  char    disp[CFG_DISP_LEN] = "湘潭";     // 显示名称（可含区县）
  uint8_t bright = 80;                     // 0-100
};
extern AppConfig cfg;

// 天气数据：显式区分 请求中 / 成功 / 失败 与 最后一次成功数据
enum class WeatherPhase : uint8_t { EMPTY, FETCHING, OK, FAILED };
struct WeatherState {
  WeatherPhase phase    = WeatherPhase::EMPTY;
  char     text[24]     = "--";
  int      temp = 0, code = 0;
  char     city[40]     = "湘潭";
  char     err[16]      = "";              // FAILED 时的原因
  time_t   lastFetchT   = 0;               // 最后一次成功时间（显示"更新 HH:MM"）
  uint32_t lastFetchTryMs = 0;             // 最后一次尝试时间（刷新调度用）
  uint32_t seq = 0;                        // 每次提交 +1，主循环据此感知变化
};
extern WeatherState wx;

// 网络连接状态（WiFi 状态机驱动）
enum class WifiPhase : uint8_t { OFFLINE, SCANNING, CONNECTING, ONLINE };
struct NetState {
  WifiPhase phase     = WifiPhase::OFFLINE;
  bool      portal    = false;             // 配网模式
  bool      timeValid = false;
  char      msg[48]   = "";                // 面向用户的网络状态提示
};
extern NetState net;

extern bool      uiDirty;
extern WebServer server;
extern DNSServer dns;
