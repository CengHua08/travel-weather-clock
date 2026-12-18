#pragma once
// ============ 显示内容层：时钟/日期/磨砂天气卡/状态行/配网二维码/OLED ============
// 只读取 cfg / wx / net / sen，不写任何网络状态
//
// 双模式绘制：*To(g, y0) 支持大屏 tft（y0=0）与 320x40 条带精灵 band（y0=条带起始 y）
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
#define C_OK     0x3E8C

// 室内舒适度评级（结合温湿度，返回短词与高亮色）
inline const char* comfortLabel(uint16_t& col) {
  if (!sen.shtOk) { col = gCardDim; return "--"; }
  if (sen.tempC < 16.0f) { col = RGB565(110,200,255); return "偏冷"; }
  if (sen.tempC > 29.0f) { col = C_WARN;               return "闷热"; }
  if (sen.rh < 35.0f)    { col = RGB565(255,204,96);  return "干燥"; }
  if (sen.rh > 75.0f)    { col = RGB565(100,216,245); return "潮湿"; }
  col = RGB565(106,232,148);
  return "舒适";
}

// ============ 24x24 矢量天气图标（在右侧卡片内绘制）============
void drawWeatherIconTo(lgfx::LovyanGFX& g, int x, int y, WeatherKind wk, DayPhase dp) {
  const uint16_t cSun   = RGB565(255,206,68);
  const uint16_t cMoon  = RGB565(240,244,255);
  const uint16_t cCloud = RGB565(228,236,248);
  const uint16_t cDarkC = RGB565(146,162,184);
  const uint16_t cDrop  = RGB565(96,192,255);
  const uint16_t cBolt  = RGB565(255,222,72);

  auto miniCloud = [&](int cx, int cy, uint16_t col) {
    g.fillCircle(cx - 5, cy + 2, 4, col);
    g.fillCircle(cx + 1, cy - 1, 5, col);
    g.fillCircle(cx + 6, cy + 2, 4, col);
    g.fillRect(cx - 5, cy + 2, 12, 5, col);
  };

  switch (wk) {
    case WeatherKind::CLEAR:
      if (dp == DayPhase::NIGHT) {
        g.fillCircle(x + 12, y + 12, 8, cMoon);
        g.fillCircle(x + 16, y + 9, 7, cardColor(y + 9));
        g.fillRect(x + 4, y + 5, 2, 2, cSun);
      } else {
        g.fillCircle(x + 12, y + 12, 6, cSun);
        for (int a = 0; a < 8; a++) {
          float rad = a * 0.7854f;
          g.drawLine(x + 12 + (int)(cosf(rad) * 8),  y + 12 + (int)(sinf(rad) * 8),
                     x + 12 + (int)(cosf(rad) * 11), y + 12 + (int)(sinf(rad) * 11), cSun);
        }
      }
      break;
    case WeatherKind::CLOUDY:
      if (dp == DayPhase::NIGHT) {
        g.fillCircle(x + 15, y + 8, 5, cMoon);
        g.fillCircle(x + 18, y + 6, 4, cardColor(y + 6));
      } else {
        g.fillCircle(x + 15, y + 8, 5, cSun);
      }
      miniCloud(x + 10, y + 12, cCloud);
      break;
    case WeatherKind::OVERCAST:
      miniCloud(x + 13, y + 8,  cDarkC);
      miniCloud(x + 9,  y + 12, cCloud);
      break;
    case WeatherKind::RAIN:
      miniCloud(x + 11, y + 9, cDarkC);
      g.drawLine(x + 7,  y + 17, x + 5,  y + 22, cDrop);
      g.drawLine(x + 12, y + 17, x + 10, y + 22, cDrop);
      g.drawLine(x + 17, y + 17, x + 15, y + 22, cDrop);
      break;
    case WeatherKind::SNOW:
      miniCloud(x + 11, y + 9, cCloud);
      g.fillCircle(x + 6,  y + 19, 1, TFT_WHITE);
      g.fillCircle(x + 12, y + 21, 1, TFT_WHITE);
      g.fillCircle(x + 17, y + 18, 1, TFT_WHITE);
      break;
    case WeatherKind::THUNDER:
      miniCloud(x + 11, y + 8, cDarkC);
      g.drawLine(x + 12, y + 14, x + 9,  y + 19, cBolt);
      g.drawLine(x + 9,  y + 19, x + 13, y + 19, cBolt);
      g.drawLine(x + 13, y + 19, x + 10, y + 23, cBolt);
      break;
    case WeatherKind::HAZE:
      g.fillRoundRect(x + 3, y + 6,  18, 2, 1, cDarkC);
      g.fillRoundRect(x + 5, y + 11, 16, 2, 1, cCloud);
      g.fillRoundRect(x + 2, y + 16, 19, 2, 1, cDarkC);
      break;
  }
}

// ============ 传感器面板（右侧卡片下半 y=120..205）============
void drawSensorPanelTo(lgfx::LovyanGFX& g, int y0, bool paintBg = false, int bandH = 40) {
  if (net.portal) return;
  int y1 = y0 + bandH;
  if (y1 <= 118 || y0 >= 206) return;
  if (paintBg) paintCardRectTo(g, CARD_X + 2, 120, CARD_W - 4, 86, y0, bandH);

  char b[24];
  if (y0 < 142 && y1 > 124) {
    if (sen.shtOk) snprintf(b, sizeof(b), "室内 %.1f℃", sen.tempC);
    else           snprintf(b, sizeof(b), "室内 --");
    drawCNTextT(g, 206, 125 - y0, b, gCardFg);
  }
  if (y0 < 162 && y1 > 144) {
    if (sen.shtOk) snprintf(b, sizeof(b), "湿度 %.0f%%", sen.rh);
    else           snprintf(b, sizeof(b), "湿度 --");
    drawCNTextT(g, 206, 145 - y0, b, gCardDim);
    uint16_t cCol;
    const char* cl = comfortLabel(cCol);
    if (sen.shtOk) drawCNTextT(g, 276, 145 - y0, cl, cCol);
  }
  if (y0 < 182 && y1 > 164) {
    if (sen.bhOk) snprintf(b, sizeof(b), "光照 %.0flx", sen.lux);
    else          snprintf(b, sizeof(b), "光照 --");
    drawCNTextT(g, 206, 165 - y0, b, gCardAcc);
  }
  if (y0 < 204 && y1 > 184) {
    if (wx.hasData && sen.shtOk) {
      int diff = (int)roundf(sen.tempC - (float)wx.temp);
      snprintf(b, sizeof(b), "温差 %+d℃", diff);
      drawCNTextT(g, 206, 185 - y0, b, gCardDim);
    } else {
      drawCNTextT(g, 206, 185 - y0, sceneOverride >= 0 ? "演示预览" : "实时联动", gCardDim);
    }
  }
}

// ============ 天气卡片面板（右侧 y=8..206）============
void drawWeatherPanelTo(lgfx::LovyanGFX& g, int y0, bool paintBg = false, int bandH = 40) {
  int y1 = y0 + bandH;
  if (y1 <= CARD_Y || y0 >= CARD_Y + CARD_H) return;
  if (paintBg) drawFrostedCardBg(g, y0, bandH);

  if (y0 < 30 && y1 > 10)
    drawCNTextT(g, 206, 12 - y0, wx.hasData ? wx.city : cfg.disp, gCardFg, 6);

  if (y0 < 60 && y1 > 34) {
    drawWeatherIconTo(g, 206, 35 - y0, curWx, curDay);
    drawCNTextT(g, 234, 39 - y0, wx.hasData ? wx.text : "--", gCardFg, 5);
  }

  if (y0 < 104 && y1 > 64 && wx.hasData) {
    g.setFont(&lgfx::fonts::Font6);
    g.setTextColor(gTempCol);
    g.setCursor(206, 66 - y0);
    g.printf("%d", wx.temp);
    int w = g.textWidth(String(wx.temp).c_str());
    int cx = 206 + w + 6;
    if (cx < 292) {
      g.drawCircle(cx, 72 - y0, 3, gTempCol);
      g.setFont(&lgfx::fonts::Font4);
      g.setCursor(cx + 5, 68 - y0);
      g.print("C");
    }
  }

  if (y0 < 118 && y1 > 102) {
    if (wx.phase == WeatherPhase::FETCHING)
      drawCNTextT(g, 206, 102 - y0, wx.hasData ? "刷新中" : "获取中", C_WARN);
    else if (wx.phase == WeatherPhase::FAILED && wx.err[0])
      drawCNTextT(g, 206, 102 - y0, wx.err, C_WARN, 6);
  }

  if (y0 < 120 && y1 > 117)
    g.fillRect(206, 118 - y0, 102, 1, gCardBorder);

  drawSensorPanelTo(g, y0, false, bandH);
}

// ============ 大时钟（左上，加 1px 投影，条带合成不抹云层）============
void drawClockTo(lgfx::LovyanGFX& g, int y0, bool drawHM = true, bool drawSec = true) {
  struct tm t;
  bool ok = net.timeValid && getLocalTime(&t, 0);
  if (drawHM) {
    g.setFont(&lgfx::fonts::Font7);
    char buf[8];
    if (ok) strftime(buf, sizeof(buf), "%H:%M", &t);
    else    snprintf(buf, sizeof(buf), "--:--");
    g.setTextColor(gShadow);
    g.setCursor(9, 9 - y0);
    g.print(buf);
    g.setTextColor(gFg);
    g.setCursor(8, 8 - y0);
    g.print(buf);
  }
  if (drawSec && ok) {
    g.setFont(&lgfx::fonts::Font4);
    g.setTextColor(gShadow);
    g.setCursor(161, 11 - y0);
    g.printf("%02d", t.tm_sec);
    g.setTextColor(gAcc);
    g.setCursor(160, 10 - y0);
    g.printf("%02d", t.tm_sec);
  }
}

void drawDateTo(lgfx::LovyanGFX& g, int y0) {
  struct tm t;
  if (!net.timeValid || !getLocalTime(&t, 0)) return;
  char d[16];
  strftime(d, sizeof(d), "%Y-%m-%d", &t);
  const char* wk = "日一二三四五六";
  int off = (t.tm_wday % 7) * 3;
  char day[4];
  memcpy(day, wk + off, 3);
  day[3] = 0;
  char wd[12];
  snprintf(wd, sizeof(wd), "星期%s", day);
  // 透明叠画 + 1px 暗影，云朵飘过日期背后时不被切成直角矩形缺口
  int x = drawCNTextT(g, 8, 67 - y0, d, gFg, 0, true, gShadow);
  drawCNTextT(g, x + 8, 67 - y0, wd, gFg, 0, true, gShadow);
}

// ============ 小型 WiFi 信号扇形图标 ============
inline void drawWifiIconTo(lgfx::LovyanGFX& g, int x, int y) {
  if (net.phase != WifiPhase::ONLINE) {
    g.fillCircle(x + 8, y + 13, 2, C_WARN);
    g.drawLine(x + 2, y + 3, x + 14, y + 15, C_WARN);
    g.drawLine(x + 14, y + 3, x + 2, y + 15, C_WARN);
    return;
  }
  int rssi = WiFi.RSSI();
  uint16_t col = (rssi >= -65) ? RGB565(96,232,148) : (rssi >= -78 ? RGB565(255,204,80) : C_WARN);
  uint16_t dim = lerp565(gGround, 0xFFFF, 40);
  g.fillCircle(x + 8, y + 13, 2, col);
  g.drawArc(x + 8, y + 13, 5, 4, 225, 315, col);
  g.drawArc(x + 8, y + 13, 9, 8, 225, 315, (rssi >= -80) ? col : dim);
  g.drawArc(x + 8, y + 13, 13, 12, 225, 315, (rssi >= -68) ? col : dim);
}

// ============ 底部状态行（y=214..240）============
void drawStatusTo(lgfx::LovyanGFX& g, int y0) {
  g.fillRect(0, 214 - y0, 320, 26, gGround);
  g.fillRect(0, 214 - y0, 320, 1, lerp565(gGround, 0xFFFF, 36));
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
  drawCNTextT(g, 8, 219 - y0, buf, gFg);

  if (net.phase != WifiPhase::ONLINE) {
    drawCNTextT(g, 140, 219 - y0, "网络离线", C_WARN);
  } else if (sen.shtOk) {
    uint16_t cCol;
    const char* cl = comfortLabel(cCol);
    char tip[20];
    snprintf(tip, sizeof(tip), "室内%s", cl);
    drawCNTextT(g, 140, 219 - y0, tip, cCol);
  } else {
    drawCNTextT(g, 140, 219 - y0, sceneOverride >= 0 ? "场景预览" : "自动场景", gAcc);
  }
  drawWifiIconTo(g, 294, 218 - y0);
}

// ============ 条带文字合批：仅画与本带 [y0,y0+40) 相交的文字与卡片内容 ============
void drawBandText(lgfx::LovyanGFX& g, int y0) {
  if (net.portal) return;
  int y1 = y0 + 40;
  if (y0 < 58)              drawClockTo(g, y0, true, true);
  if (y0 < 86 && y1 > 64)   drawDateTo(g, y0);
  if (y0 < CARD_Y + CARD_H) drawWeatherPanelTo(g, y0, false);
  if (y1 > 214)             drawStatusTo(g, y0);
}

// ============ 局部直绘包装（低开销 1Hz 秒跳动 / 5s 传感器更新）============
void drawSensorPanel()  { drawSensorPanelTo(tft, 0, true, 240); }
void drawWeatherPanel() { drawWeatherPanelTo(tft, 0, true, 240); }
void drawStatus()       { drawStatusTo(tft, 0); }

void drawClockSecOnly() {
  paintSkyRectTo(tft, 158, 8, 36, 28, 0);
  drawClockTo(tft, 0, false, true);
}

void drawClock() {
  paintSkyRectTo(tft, 8, 8, 186, 50, 0);
  drawClockTo(tft, 0, true, true);
}

void drawDate() {
  renderAnimFrame();   // 日期跨云层，直接经条带重绘避免抹云
}

// ============ 配网模式大屏引导页（卡片式 + 扫码连热点）============
void drawPortalMain() {
  tft.fillScreen(RGB565(14,22,38));
  tft.fillRect(0, 0, 320, 32, RGB565(24,42,72));
  drawCNText(tft, 12, 8, "配网模式", C_WARN, RGB565(24,42,72));
  drawCNText(tft, 224, 8, "请连接设置", RGB565(170,196,226), RGB565(24,42,72));

  String ap = WiFi.softAPSSID();
  tft.fillRoundRect(10, 42, 184, 154, 8, RGB565(22,34,58));
  tft.drawRoundRect(10, 42, 184, 154, 8, RGB565(56,88,136));
  drawCNText(tft, 18, 52,  "1.连接设备热点:", C_FG, RGB565(22,34,58));
  drawCNText(tft, 18, 76,  ap.c_str(), C_ACCENT, RGB565(22,34,58));
  drawCNText(tft, 18, 102, "2.密码: 12345678", C_FG, RGB565(22,34,58));
  drawCNText(tft, 18, 128, "3.浏览器访问:", C_FG, RGB565(22,34,58));
  drawCNText(tft, 18, 152, "http://192.168.4.1", C_ACCENT, RGB565(22,34,58));

  // 右侧二维码卡片：手机扫码直接弹出 WiFi 连接
  tft.fillRoundRect(202, 42, 108, 154, 8, TFT_WHITE);
  String wifiQr = "WIFI:T:WPA;S:" + ap + ";P:12345678;;";
  tft.qrcode(wifiQr.c_str(), 210, 50, 92, 1, false);
  drawCNText(tft, 216, 174, "扫码连热点", RGB565(18,36,64), TFT_WHITE);

  drawCNText(tft, 12, 210, "配置成功将自动联网", C_DIM, RGB565(14,22,38));
}

// ============ 板载 OLED 状态屏 ============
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
    oledLine(3, "配网中 等待手机");
    return;
  }
  snprintf(b, sizeof(b), "IP %s",
           net.phase == WifiPhase::ONLINE ? WiFi.localIP().toString().c_str() : "----");
  oledLine(0, b);
  if (net.portalFailed) snprintf(b, sizeof(b), "热点失败 重试");
  else snprintf(b, sizeof(b), "RSSI %d dBm", WiFi.RSSI());
  oledLine(1, b);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu %3luK",
           (unsigned long)(up / 3600) % 100, (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  oledLine(2, b);
  if (wx.hasData) {
    char tbuf[8], wt[20];
    snprintf(tbuf, sizeof(tbuf), "%dC", wx.temp);
    for (int n = 6; n >= 1; n--) {
      utf8Trunc(wt, sizeof(wt), wx.text, n);
      snprintf(b, sizeof(b), "天气 %s %s", wt, tbuf);
      if (cnTextWidth(oled, b) <= 128) break;
    }
  } else {
    snprintf(b, sizeof(b), "天气 %s", wx.phase == WeatherPhase::FETCHING ? "获取中" : "--");
  }
  oledLine(3, b);
}
