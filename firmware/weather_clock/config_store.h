#pragma once
// ============ 配置持久化（NVS）============
#include <Preferences.h>
#include "app_state.h"

// SSID 与密码必须同时更新。NVS 单个 blob 为原子写入单位，保留旧键供升级时读取。
struct WifiRecord {
  uint8_t version;
  char ssid[CFG_SSID_LEN];
  char pass[CFG_PASS_LEN];
};

inline bool saveWifi(const AppConfig& c) {
  if (!c.ssid[0]) return false;
  WifiRecord record = {1, {}, {}};
  snprintf(record.ssid, sizeof(record.ssid), "%s", c.ssid);
  snprintf(record.pass, sizeof(record.pass), "%s", c.pass);
  Preferences p;
  if (!p.begin("wclock", false)) return false;
  bool ok = p.putBytes("wifi", &record, sizeof(record)) == sizeof(record);
  p.end();
  return ok;
}

inline void loadConfig(AppConfig& c) {
  c = AppConfig{};
  Preferences p;
  if (!p.begin("wclock", true)) return;  // 首次启动，命名空间尚不存在
  WifiRecord record{};
  bool valid;
  if (p.isKey("wifi")) {
    valid = p.getBytes("wifi", &record, sizeof(record)) == sizeof(record) &&
            record.version == 1 && !record.ssid[sizeof(record.ssid)-1] &&
            !record.pass[sizeof(record.pass)-1];
  } else {
    // 旧版保存过的两个字符串（含空密码），不能用默认值补齐残缺记录。
    valid = p.getString("ssid", record.ssid, sizeof(record.ssid)) &&
            p.getString("pass", record.pass, sizeof(record.pass));
  }
  if (valid && record.ssid[0]) {
    snprintf(c.ssid, sizeof(c.ssid), "%s", record.ssid);
    snprintf(c.pass, sizeof(c.pass), "%s", record.pass);
  }
  p.getString("city", c.city, sizeof(c.city));
  if (!c.city[0]) snprintf(c.city, sizeof(c.city), "%s", "湘潭");
  if (!p.getString("disp", c.disp, sizeof(c.disp)) || !c.disp[0])
    snprintf(c.disp, sizeof(c.disp), "%s", c.city);
  c.bright = p.getUChar("bright", 80);
  p.end();
  Serial.printf("配置: ssid=%s city=%s disp=%s bright=%d\n", c.ssid, c.city, c.disp, c.bright);
}

// 城市和亮度保存独立于 WiFi，避免重写上一次未能持久化的凭据。
inline bool saveConfig(const AppConfig& c) {
  Preferences p;
  if (!p.begin("wclock", false)) return false;
  bool ok = true;
  if (p.putString("city", c.city) != strlen(c.city)) { ok = false; Serial.println("NVS: city 写入失败"); }
  if (p.putString("disp", c.disp) != strlen(c.disp)) { ok = false; Serial.println("NVS: disp 写入失败"); }
  if (p.putUChar("bright", c.bright) != 1)           { ok = false; Serial.println("NVS: bright 写入失败"); }
  p.end();
  return ok;
}
