#pragma once
// ============ 配置持久化（NVS）============
#include <Preferences.h>
#include "app_state.h"

// 首次开机默认值（之后以 NVS 保存的为准）
// 注意：提交代码附件前应改为占位符，避免泄露真实热点密码
static const char DEF_SSID[] = "test";
static const char DEF_PASS[] = "YOUR_WIFI_PASSWORD";
static const char DEF_CITY[] = "湘潭";

inline void loadConfig(AppConfig& c) {
  Preferences p;
  p.begin("wclock", true);
  p.getString("ssid", c.ssid, sizeof(c.ssid));
  p.getString("pass", c.pass, sizeof(c.pass));
  p.getString("city", c.city, sizeof(c.city));
  p.getString("disp", c.disp, sizeof(c.disp));
  c.bright = p.getUChar("bright", 80);
  p.end();
  if (!c.ssid[0]) snprintf(c.ssid, sizeof(c.ssid), "%s", DEF_SSID);
  if (!c.pass[0]) snprintf(c.pass, sizeof(c.pass), "%s", DEF_PASS);
  if (!c.city[0]) snprintf(c.city, sizeof(c.city), "%s", DEF_CITY);
  if (!c.disp[0]) snprintf(c.disp, sizeof(c.disp), "%s", c.city);
  Serial.printf("配置: ssid=%s city=%s disp=%s bright=%d\n", c.ssid, c.city, c.disp, c.bright);
}

inline void saveConfig(const AppConfig& c) {
  Preferences p;
  p.begin("wclock", false);
  p.putString("ssid", c.ssid);
  p.putString("pass", c.pass);
  p.putString("city", c.city);
  p.putString("disp", c.disp);
  p.putUChar("bright", c.bright);
  p.end();
}
