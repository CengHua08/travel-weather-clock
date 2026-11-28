#pragma once
// ============ 显示内容层：时钟/日期/天气面板/状态行/OLED ============
// 只读取 cfg / wx / net / sen，不写任何网络状态
//
// 双模式绘制：每个函数都有 *To(g, y0) 版本——把内容画到任意绘制目标（大屏 tft 或
// 320x40 条带精灵 band），y0 是该目标顶端对应的屏幕绝对 y。场景每秒整屏重绘时，
// 文字在 pushSprite 之前就合入条带，屏幕上不再出现"文字被擦掉再补回"的闪动。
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
void drawSensorPanelTo(lgfx::LovyanGFX& g, int y0) {
  if (net.portal) return;
  paintSkyRectTo(g, 196, 118, 124, 44, y0);
  g.fillRect(192, 118 - y0, 2, 44, C_DIM);
  char b[24];
  if (sen.shtOk) snprintf(b, sizeof(b), "室 %.1f℃ %.0f%%", sen.tempC, sen.rh);
  else           snprintf(b, sizeof(b), "室 --");
  drawCNTextT(g, 204, 120 - y0, b, gFg);
  if (sen.bhOk) snprintf(b, sizeof(b), "光照 %.0flx", sen.lux);
  else          snprintf(b, sizeof(b), "光照 --");
  drawCNTextT(g, 204, 142 - y0, b, gAcc);
}

// ============ 天气面板（右上）============
void drawWeatherPanelTo(lgfx::LovyanGFX& g, int y0) {
  paintSkyRectTo(g, 196, 0, 124, 200, y0);
  g.fillRect(192, 0 - y0, 2, 192, C_DIM);
  drawCNTextT(g, 204, 10 - y0, wx.hasData ? wx.city : cfg.disp, gFg, 7);   // 116px 只放得下 7 字
  drawCNTextT(g, 204, 34 - y0, wx.hasData ? wx.text : "--", gFg, 7);   // 天气词同样限 7 字
  if (wx.hasData) {
    g.setFont(&lgfx::fonts::Font6);
    g.setTextColor(C_WARN);
    g.setCursor(204, 62 - y0);
    g.printf("%d", wx.temp);
    int w = g.textWidth(String(wx.temp).c_str());
    drawCNTextT(g, 204 + w + 6, 70 - y0, "℃", C_WARN);
  }
  // 最近一次尝试状态用小字提示，不遮已有效的数据
  paintSkyRectTo(g, 204, 100, 116, 18, y0);
  if (wx.phase == WeatherPhase::FETCHING)
    drawCNTextT(g, 204, 100 - y0, wx.hasData ? "刷新中" : "获取中", C_WARN);
  else if (wx.phase == WeatherPhase::FAILED && wx.err[0])
    drawCNTextT(g, 204, 100 - y0, wx.err, C_WARN);
  drawSensorPanelTo(g, y0);
}

// ============ 大时钟（左上）============
void drawClockTo(lgfx::LovyanGFX& g, int y0) {
  paintSkyRectTo(g, 8, 8, 148, 50, y0);       // 时钟区补天空底（避开 y35+ 的太阳/月亮）
  paintSkyRectTo(g, 160, 8, 32, 26, y0);      // 秒区补天空底
  g.setFont(&lgfx::fonts::Font7);             // 48px 数码管风格
  g.setTextColor(gFg);
  g.setCursor(8, 8 - y0);
  struct tm t;
  if (net.timeValid && getLocalTime(&t, 0)) {
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    g.print(buf);
    g.setFont(&lgfx::fonts::Font4);
    g.setTextColor(gAcc);
    g.setCursor(160, 8 - y0);
    g.printf("%02d", t.tm_sec);
    return;
  }
  g.print("--:--");
}

void drawDateTo(lgfx::LovyanGFX& g, int y0) {
  paintSkyRectTo(g, 0, 64, 192, 28, y0);      // 日期区补天空底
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
  int x = drawCNTextT(g, 8, 72 - y0, d, gFg);
  drawCNTextT(g, x + 8, 72 - y0, wd, gFg);
}

// ============ 底部状态行 ============
void drawStatusTo(lgfx::LovyanGFX& g, int y0) {
  g.fillRect(0, 214 - y0, 320, 26, gGround);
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
  drawCNTextT(g, 8, 218 - y0, buf, gFg);
  char s[24];
  snprintf(s, sizeof(s), "RSSI %d", WiFi.RSSI());
  drawCNTextT(g, 150, 218 - y0, s, gFg);
}

// ============ 条带文字合批：只画与本带 [y0,y0+40) 相交的元素 ============
void drawBandText(lgfx::LovyanGFX& g, int y0) {
  if (net.portal) return;
  int y1 = y0 + 40;
  if (y0 < 58)                     drawClockTo(g, y0);   // 时钟+秒 y8..58
  if (y0 < 92 && y1 > 64)          drawDateTo(g, y0);    // 日期 y64..92
  if (y0 < 192)                    drawWeatherPanelTo(g, y0);  // 面板 y0..192（含传感器）
  if (y1 > 214)                    drawStatusTo(g, y0);   // 状态行 y214..240
}

// ============ 全屏直绘包装（供局部刷新/单次重绘调用）============
void drawSensorPanel()          { drawSensorPanelTo(tft, 0); }
void drawWeatherPanel()         { drawWeatherPanelTo(tft, 0); }
void drawClock()                { drawClockTo(tft, 0); }
void drawDate()                 { drawDateTo(tft, 0); }
void drawStatus()               { drawStatusTo(tft, 0); }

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
// 逐行更新：内容不变就跳过，变化时先整行涂黑再写。
// 原先靠"不透明背景覆盖"避免全屏 clear 的闪动，但覆盖范围只到新文字的宽度，
// 旧内容更长时右侧会留残字（配网热点名 → IP 就是典型）。整行涂黑开销同量级且干净。
void oledLine(int row, const char* s) {
  static char last[4][40];
  if (row < 0 || row > 3) return;
  if (strncmp(last[row], s, sizeof(last[row]) - 1) == 0) return;
  snprintf(last[row], sizeof(last[row]), "%s", s);
  oled.fillRect(0, row * 16, 128, 16, TFT_BLACK);
  drawCNText(oled, 0, row * 16, s, TFT_WHITE, TFT_BLACK);
}

void drawOled() {
  char b[48];
  if (net.portal) {
    snprintf(b, sizeof(b), "AP %s", WiFi.softAPSSID().c_str());
    oledLine(0, b);
    oledLine(1, "pass 12345678");
    oledLine(2, "http://192.168.4.1");
    oledLine(3, "配网中 等待手机");   // "配网模式 等待手机"≈132px，会把"机"右半裁掉
    return;
  }
  snprintf(b, sizeof(b), "IP %s",
           net.phase == WifiPhase::ONLINE ? WiFi.localIP().toString().c_str() : "----");
  oledLine(0, b);
  snprintf(b, sizeof(b), "RSSI %d dBm", WiFi.RSSI());
  oledLine(1, b);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu %3luK",
           (unsigned long)(up / 3600) % 100, (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  oledLine(2, b);
  // 天气行：没有数据时不显示 -99C 哨兵；有数据时按实测像素宽度往回裁天气词，
  // 保证温度始终完整（旧版 %-12s 按字节补空格，长词会把温度顶出 128px）
  if (wx.hasData) {
    char tbuf[8], wt[20];
    snprintf(tbuf, sizeof(tbuf), "%dC", wx.temp);
    for (int n = 6; n >= 1; n--) {                 // 先给足 6 字，放不下就逐个减
      utf8Trunc(wt, sizeof(wt), wx.text, n);
      snprintf(b, sizeof(b), "天气 %s %s", wt, tbuf);
      if (cnTextWidth(oled, b) <= 128) break;
    }
  } else {
    snprintf(b, sizeof(b), "天气 %s", wx.phase == WeatherPhase::FETCHING ? "获取中" : "--");
  }
  oledLine(3, b);
}
