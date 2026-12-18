#pragma once
// ============ 共享应用状态：跨模块数据的唯一定义点 ============
// 单写者约定（谁写、谁读，一眼看清）：
//   cfg/wx/net —— 只由主循环上下文写（Web 处理器 / 状态机 / 结果提交）；
//                 网络 FreeRTOS 任务只做 I/O，经队列收活、经结果槽回传，绝不直接写共享结构
//   uiDirty    —— 置位者：net/app；消费者：主循环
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
  char    ssid[CFG_SSID_LEN] = "";         // 空表示尚未配网
  char    pass[CFG_PASS_LEN] = "";
  char    city[CFG_CITY_LEN] = "湘潭";     // 天气查询城市（地级市）
  char    disp[CFG_DISP_LEN] = "湘潭";     // 显示名称（可含区县）
  uint8_t bright = 80;                     // 0-100
};
extern AppConfig cfg;

// 配置版本：城市/显示名每变更一次 +1（主循环唯一写者）。
// 天气任务入队时快照、结果带回；提交前比对——在途期间的旧城市结果判过期丢弃
extern uint32_t cfgVer;

// 天气：显式拆开「最近有效数据」与「最近一次尝试」——
// 刷新中/失败保留上次成功值（显示与场景继续用旧数据），调度按最近尝试结果决定节奏
enum class WeatherPhase : uint8_t { EMPTY, FETCHING, OK, FAILED };
struct WeatherState {
  WeatherPhase phase = WeatherPhase::EMPTY;  // 最近一次尝试的结果
  char     text[24]   = "--";                // ↓ 最近有效数据（hasData 才可信）
  int      temp = 0, code = 0;
  char     city[40]   = "湘潭";
  bool     hasData    = false;
  time_t   lastFetchT = 0;                   // 最后一次成功时间（显示"更新 HH:MM"）
  char     err[16]    = "";                  // 最近一次失败原因
  uint32_t lastFetchTryMs = 0;               // 最近一次尝试时间（刷新调度用）
};
extern WeatherState wx;

// 网络：phase = 连接状态机现状；op = 网页换网操作凭据（前端轮询结果用，
// 与整机在线状态区分——回连旧网成功不等于新网连接成功）
enum class WifiPhase : uint8_t { OFFLINE, SCANNING, CONNECTING, ONLINE };
enum class WifiOp : uint8_t { NONE, SWITCHING, OK, UNSAVED, FAIL };
struct NetState {
  WifiPhase phase     = WifiPhase::OFFLINE;
  WifiOp    op        = WifiOp::NONE;
  char      opSsid[CFG_SSID_LEN] = "";       // 正在/刚换的目标网络
  bool      portal    = false;               // 配网模式
  bool      manualPortal = false;         // BOOT 主动配网时暂停旧网重试
  bool      portalFailed = false;         // 热点启动失败，显示并安排恢复
  bool      locating = false;              // 已受理定位，等主循环领取结果
  bool      timeValid = false;
  char      msg[48]   = "";                  // 面向用户的网络状态提示
};
extern NetState net;

// 传感器：SHT30 室内温湿度 + BH1750 光照。主循环唯一写者（sensorTick），显示层只读。
// ok=false 时显示层显示 "--"，不影响天气/时钟等主功能。
struct SensorState {
  bool     shtOk = false, bhOk = false;   // 最近一次读取是否成功且 CRC 正确
  float    tempC = 0, rh = 0;             // 室内温度 / 相对湿度
  float    lux = -1;                      // 环境光照
  uint32_t lastOkMs = 0;                  // 最近一次有效读数时间
  uint8_t  shtErr = 0, bhErr = 0;         // 连续失败计数（达阈值触发重初始化）
};
extern SensorState sen;

extern bool      uiDirty;
extern WebServer server;
extern DNSServer dns;
