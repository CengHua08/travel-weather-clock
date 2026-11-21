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

// 返回持久化是否成功；接口层据此提示"已保存/保存失败"，避免假成功。
// 逐字段写入并逐条日志（不用 && 短路链）：任一字段失败仍尝试其余字段，且能定位失败项
inline bool saveConfig(const AppConfig& c) {
  Preferences p;
  if (!p.begin("wclock", false)) return false;
  bool ok = true;
  if (p.putString("ssid", c.ssid) != strlen(c.ssid)) { ok = false; Serial.println("NVS: ssid 写入失败"); }
  if (p.putString("pass", c.pass) != strlen(c.pass)) { ok = false; Serial.println("NVS: pass 写入失败"); }
  if (p.putString("city", c.city) != strlen(c.city)) { ok = false; Serial.println("NVS: city 写入失败"); }
  if (p.putString("disp", c.disp) != strlen(c.disp)) { ok = false; Serial.println("NVS: disp 写入失败"); }
  if (p.putUChar("bright", c.bright) != 1)           { ok = false; Serial.println("NVS: bright 写入失败"); }
  p.end();
  return ok;
}
