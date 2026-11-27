#pragma once
// ============ 显示内容层：时钟/日期/天气面板/状态行/OLED ============
// 只读取 cfg / wx / net，不写任何网络状态
#include <WiFi.h>
#include "app_state.h"
#include "cn_draw.h"
#include "display_panel.h"
#include "scene_engine.h"

// ============ 主题色 ============
#define C_BG     0x1063
#define C_FG     0xFFFF
#define C_DIM    0x7BCF
#define C_ACCENT 0x05DF
#define C_WARN   0xFD20

// ============ 传感器两行（天气面板下半）============
// 室内温湿度与城市天气并排对比，另加环境光照；读取失败显示 "--"，不占主功能
void drawSensorPanel() {
  if (net.portal) return;
  paintSkyRect(196, 118, 124, 44);
  tft.fillRect(192, 118, 2, 44, C_DIM);
  char b[24];
  if (sen.shtOk) snprintf(b, sizeof(b), "室 %.1f℃ %.0f%%", sen.tempC, sen.rh);
  else           snprintf(b, sizeof(b), "室 --");
  drawCNTextT(tft, 204, 120, b, gFg);
  if (sen.bhOk) snprintf(b, sizeof(b), "光照 %.0flx", sen.lux);
  else          snprintf(b, sizeof(b), "光照 --");
  drawCNTextT(tft, 204, 142, b, gAcc);
}

// ============ 天气面板（右上）============
void drawWeatherPanel() {
  if (net.portal) {
    tft.fillRect(196, 0, 124, 192, C_BG);
    drawCNText(tft, 204, 10, "配网模式", C_WARN, C_BG);
    return;
  }
  paintSkyRect(196, 0, 124, 200);
  tft.fillRect(192, 0, 2, 192, C_DIM);
  drawCNTextT(tft, 204, 10, wx.hasData ? wx.city : cfg.disp, gFg);
  drawCNTextT(tft, 204, 34, wx.hasData ? wx.text : "--", gFg);
  if (wx.hasData) {
    tft.setFont(&lgfx::fonts::Font6);
    tft.setTextColor(C_WARN);
    tft.setCursor(204, 62);
    tft.printf("%d", wx.temp);
    int w = tft.textWidth(String(wx.temp).c_str());
    drawCNTextT(tft, 204 + w + 6, 70, "℃", C_WARN);
  }
  // 最近一次尝试状态用小字提示，不遮已有效的数据
  paintSkyRect(204, 100, 116, 18);
  if (wx.phase == WeatherPhase::FETCHING)
    drawCNTextT(tft, 204, 100, wx.hasData ? "刷新中" : "获取中", C_WARN);
  else if (wx.phase == WeatherPhase::FAILED && wx.err[0])
    drawCNTextT(tft, 204, 100, wx.err, C_WARN);
  drawSensorPanel();
}

// ============ 大时钟（左上）============
void drawClock() {
  paintSkyRect(8, 8, 148, 50);           // 时钟区补天空底（避开 y35+ 的太阳/月亮）
  paintSkyRect(160, 8, 32, 26);          // 秒区补天空底
  tft.setFont(&lgfx::fonts::Font7);      // 48px 数码管风格
  tft.setTextColor(gFg);
  tft.setCursor(8, 8);
  struct tm t;
  if (net.timeValid && getLocalTime(&t, 0)) {
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    tft.print(buf);
    tft.setFont(&lgfx::fonts::Font4);
    tft.setTextColor(gAcc);
    tft.setCursor(160, 8);
    tft.printf("%02d", t.tm_sec);
    return;
  }
  tft.print("--:--");
}

void drawDate() {
  paintSkyRect(0, 64, 192, 28);          // 日期区补天空底
  struct tm t;
  if (!net.timeValid || !getLocalTime(&t, 0)) return;
  char d[16];
  strftime(d, sizeof(d), "%Y-%m-%d", &t);
  const char* wk = "日一二三四五六";                    // tm_wday 0=周日, 每字 3 字节
  int off = (t.tm_wday % 7) * 3;
  char day[4];
  memcpy(day, wk + off, 3);                            // 只取一个完整汉字
  day[3] = 0;
  char wd[12];
  snprintf(wd, sizeof(wd), "星期%s", day);
  int x = drawCNTextT(tft, 8, 72, d, gFg);
  drawCNTextT(tft, x + 8, 72, wd, gFg);
}

// ============ 底部状态行 ============
void drawStatus() {
  if (net.portal) {
    tft.fillRect(0, 214, 320, 26, C_BG);
    drawCNText(tft, 8, 218, "手机连接热点后访问 192.168.4.1", C_WARN, C_BG);
    return;
  }
  tft.fillRect(0, 214, 320, 26, gGround);
  char buf[40];
  if (wx.hasData && wx.lastFetchT) {
    struct tm ft;
    localtime_r(&wx.lastFetchT, &ft);
    char tbuf[8];
    strftime(tbuf, sizeof(tbuf), "%H:%M", &ft);
    snprintf(buf, sizeof(buf), "更新 %s", tbuf);
  } else {
    const char* why = wx.phase == WeatherPhase::FETCHING ? "获取中"
                    : (wx.err[0] ? wx.err : "等待");
    snprintf(buf, sizeof(buf), "更新 --:-- (%s)", why);
  }
  drawCNTextT(tft, 8, 218, buf, gFg);
  char s[24];
  snprintf(s, sizeof(s), "RSSI %d", WiFi.RSSI());
  drawCNTextT(tft, 150, 218, s, gFg);
}

// ============ 配网模式大屏引导页 ============
void drawPortalMain() {
  tft.fillScreen(C_BG);
  drawCNText(tft, 8, 8, "配网模式", C_WARN, C_BG);
  drawCNText(tft, 8, 48, "1.手机WiFi连接热点:", C_FG, C_BG);
  String ap = WiFi.softAPSSID();
  drawCNText(tft, 8, 76, ap.c_str(), C_ACCENT, C_BG);
  drawCNText(tft, 8, 104, "2.密码 12345678", C_FG, C_BG);
  drawCNText(tft, 8, 132, "3.浏览器访问:", C_FG, C_BG);
  drawCNText(tft, 8, 160, "http://192.168.4.1", C_ACCENT, C_BG);
  drawCNText(tft, 8, 196, "配置成功将自动联网", C_DIM, C_BG);
}

// ============ 板载 OLED 状态屏 ============
void drawOled() {
  // 不清屏：按行用不透明背景覆盖，避免全屏 clear 造成 1Hz 闪动
  char b[48];
  if (net.portal) {
    snprintf(b, sizeof(b), "AP %s", WiFi.softAPSSID().c_str());
    drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 16, "pass 12345678", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 32, "http://192.168.4.1", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 48, "配网模式 等待手机", TFT_WHITE, TFT_BLACK);
    return;
  }
  snprintf(b, sizeof(b), "IP %-16s",
           net.phase == WifiPhase::ONLINE ? WiFi.localIP().toString().c_str() : "----");
  drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "RSSI %-4d dBm", WiFi.RSSI());
  drawCNText(oled, 0, 16, b, TFT_WHITE, TFT_BLACK);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu %3luK",
           (unsigned long)(up / 3600) % 100, (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  drawCNText(oled, 0, 32, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "天气 %-12s %3dC",
           wx.hasData ? wx.text : "--",
           wx.hasData ? wx.temp : -99);
  drawCNText(oled, 0, 48, b, TFT_WHITE, TFT_BLACK);
}

void redrawAll() {
  drawClock();
  drawDate();
  drawWeatherPanel();
  drawStatus();
  drawOled();
}

// 文字（时钟/日期/面板/状态）——在场景之上
void redrawText() {
  drawClock();
  drawDate();
  drawWeatherPanel();
  drawStatus();
}
