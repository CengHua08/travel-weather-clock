//  旅行天气时钟 —— P0 阶段：WiFi + NTP 时钟 + 心知天气 + 双屏显示
// 板卡: 天问 twen51 ESP32C3-Pro | 大屏 2.4" ST7789 SPI | 板载 OLED 状态屏
// 传感器接入后补 SHT35/BH1750 与场景引擎
//
// 大屏接线: SCLK=0 MOSI=1 CS=3 DC=4 RES=10 BLK=18 VCC=3V3
// I2C(板载OLED): SDA=5 SCL=6

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <LovyanGFX.hpp>
#include "font_cn16.h"

// ============ 需要填写的信息 ============
const char* WIFI_SSID = "test";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
const char* API_KEY   = "YOUR_SENIVERSE_KEY";
const char* CITY      = "湘潭";            // 城市名（中文字模需包含其汉字，见 gen_font_cn16.py）

// ============ 显示对象 ============
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;
public:
  LGFX() {
    auto bc = _bus.config();
    bc.spi_host = SPI2_HOST; bc.spi_mode = 0;
    bc.freq_write = 40000000; bc.freq_read = 16000000;
    bc.spi_3wire = false; bc.use_lock = true;
    bc.pin_sclk = 0; bc.pin_mosi = 1; bc.pin_miso = -1; bc.pin_dc = 4;
    _bus.config(bc);
    _panel.setBus(&_bus);
    auto pc = _panel.config();
    pc.pin_cs = 3; pc.pin_rst = 10; pc.pin_busy = -1;
    pc.panel_width = 240; pc.panel_height = 320;
    pc.memory_width = 240; pc.memory_height = 320;
    pc.invert = false; pc.rgb_order = false;
    pc.readable = false; pc.offset_x = 0; pc.offset_y = 0; pc.offset_rotation = 0;
    pc.dummy_read_pixel = 8; pc.dummy_read_bits = 1;
    pc.dlen_16bit = false; pc.bus_shared = false;
    _panel.config(pc);
    setPanel(&_panel);
  }
};

class LGFX_OLED : public lgfx::LGFX_Device {
  lgfx::Panel_SSD1306 _panel;
  lgfx::Bus_I2C _bus;
public:
  LGFX_OLED() {
    auto bc = _bus.config();
    bc.i2c_port = 0; bc.i2c_addr = 0x3C;
    bc.freq_write = 400000; bc.freq_read = 400000;
    bc.pin_sda = 5; bc.pin_scl = 6;
    _bus.config(bc);
    _panel.setBus(&_bus);
    auto pc = _panel.config();
    pc.panel_width = 128; pc.panel_height = 64;
    _panel.config(pc);
    setPanel(&_panel);
  }
};

LGFX tft;
LGFX_OLED oled;

// ============ 颜色 ============
#define C_BG     0x1063   // 深夜蓝
#define C_FG     0xFFFF   // 白
#define C_DIM    0x7BCF   // 灰蓝
#define C_ACCENT 0x05DF   // 青绿
#define C_WARN   0xFD20   // 橙

// ============ 天气数据 ============
char  wText[24]  = "--";
int   wTemp      = 0;
int   wCode      = 0;
char  wCity[24]  = "湘潭";
bool  weatherReady = false;
bool  wifiReady  = false;
uint32_t lastFetchMs = 0, lastFetchTryMs = 0;
time_t lastFetchT = 0;
char  fetchErr[16] = "";

// ============ 中文文本绘制（ASCII+字模混合，通用绘制目标）============
// 字模表按码点升序排列（全 3 字节 UTF-8，字节序=码点序），二分查找
static const CnGlyph* findGlyph(const char* utf8) {
  int lo = 0, hi = CN_GLYPH_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    int c = strcmp(cnGlyphs[mid].utf8, utf8);
    if (c == 0) return &cnGlyphs[mid];
    if (c < 0) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

int16_t drawCNText(lgfx::LGFX_Device& g, int16_t x, int16_t y,
                   const char* s, uint16_t fg, uint16_t bg) {
  static uint16_t buf[256];
  g.setFont(&lgfx::fonts::Font2);
  while (*s) {
    uint8_t c = (uint8_t)*s;
    if (c < 0x80) {                       // ASCII 走内置字体
      char t[2] = { (char)c, 0 };
      g.setTextColor(fg, bg);
      g.setCursor(x, y);
      g.print(t);
      x += g.textWidth(t);
      s++;
      continue;
    }
    char ch[4]; int n = (c & 0xE0) == 0xC0 ? 2 : 3;   // UTF-8 2/3 字节
    int got = 0;
    for (int i = 0; i < n && *s; i++) { ch[i] = *s++; got++; }
    if (got < n) break;                                // 尾部残缺字符直接结束
    ch[n] = 0;
    const CnGlyph* gl = findGlyph(ch);
    if (gl) {
      for (int i = 0; i < 256; i++) {
        bool on = gl->bits[(i >> 4) * 2 + ((i & 15) >> 3)] & (0x80 >> (i & 7));
        buf[i] = on ? fg : bg;
      }
      g.pushImage(x, y, 16, 16, buf);
    } else {
      g.drawRect(x, y, 16, 16, fg);       // 缺字兜底：空心框
    }
    x += 16;
  }
  return x;
}

String urlEncode(const char* s) {
  String out; char b[4];
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { sprintf(b, "%%%02X", c); out += b; }
  }
  return out;
}

// ============ 天气获取 ============
bool fetchWeather() {
  lastFetchTryMs = millis();
  if (strlen(API_KEY) < 16 || strstr(API_KEY, "key")) {
    strcpy(fetchErr, "API未配置");
    weatherReady = false;
    return false;
  }
  WiFiClientSecure sec; sec.setInsecure();
  HTTPClient http;
  String url = String("https://api.seniverse.com/v3/weather/now.json?key=") + API_KEY +
               "&location=" + urlEncode(CITY) + "&language=zh-Hans&unit=c";
  if (!http.begin(sec, url)) { strcpy(fetchErr, "连接失败"); return false; }
  http.setTimeout(10000);
  bool ok = false;
  int code = http.GET();
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString().c_str())) {
      JsonVariant vt = doc["results"][0]["now"]["text"];
      if (!vt.isNull()) {
        strncpy(wText, vt.as<const char*>(), sizeof(wText) - 1);
        wTemp = doc["results"][0]["now"]["temperature"].as<int>();
        wCode = doc["results"][0]["now"]["code"].as<int>();
        JsonVariant vl = doc["results"][0]["location"]["name"];
        strncpy(wCity, vl.isNull() ? CITY : vl.as<const char*>(), sizeof(wCity) - 1);
        weatherReady = true; fetchErr[0] = 0;
        lastFetchMs = millis();
        time(&lastFetchT);
        ok = true;
        Serial.printf("天气: %s %dC code=%d (%s)\n", wText, wTemp, wCode, wCity);
      }
    } else strcpy(fetchErr, "JSON解析失败");
  } else {
    Serial.printf("天气 HTTP %d\n", code);
    snprintf(fetchErr, sizeof(fetchErr), "HTTP%d", code);
  }
  http.end();
  return ok;
}

// ============ 大屏布局 ============
void drawWeatherPanel() {
  tft.fillRect(196, 0, 124, 192, C_BG);
  drawCNText(tft, 204, 10, wCity, C_DIM, C_BG);
  drawCNText(tft, 204, 34, wText, C_FG, C_BG);
  if (weatherReady) {
    tft.setFont(&lgfx::fonts::Font6);
    tft.setTextColor(C_WARN, C_BG);
    tft.setCursor(204, 62);
    tft.printf("%d", wTemp);
    int w = tft.textWidth(String(wTemp).c_str());
    drawCNText(tft, 204 + w + 6, 70, "℃", C_WARN, C_BG);
  } else {
    drawCNText(tft, 204, 62, fetchErr, C_DIM, C_BG);
  }
}

void drawClock(const struct tm& t) {
  char buf[8];
  strftime(buf, sizeof(buf), "%H:%M", &t);
  tft.setFont(&lgfx::fonts::Font7);                         // 48px 数码管风格
  tft.setTextColor(C_FG, C_BG);
  tft.setCursor(8, 8);
  tft.print(buf);
  tft.setFont(&lgfx::fonts::Font4);
  tft.setTextColor(C_ACCENT, C_BG);
  tft.setCursor(160, 32);
  tft.printf("%02d", t.tm_sec);
}

void drawDate(const struct tm& t) {
  char d[16];
  strftime(d, sizeof(d), "%Y-%m-%d", &t);
  const char* wk = "日一二三四五六";                    // tm_wday 0=周日, 每字 3 字节
  int off = (t.tm_wday % 7) * 3;
  char day[4];
  memcpy(day, wk + off, 3);                            // 只取一个完整汉字
  day[3] = 0;
  char wd[12];
  snprintf(wd, sizeof(wd), "星期%s", day);
  int x = drawCNText(tft, 8, 72, d, C_DIM, C_BG);
  drawCNText(tft, x + 8, 72, wd, C_DIM, C_BG);
}

void drawStatus() {
  tft.fillRect(0, 214, 320, 26, C_BG);
  char buf[40];
  if (weatherReady && lastFetchT) {
    struct tm ft;
    localtime_r(&lastFetchT, &ft);
    char tbuf[8];
    strftime(tbuf, sizeof(tbuf), "%H:%M", &ft);
    snprintf(buf, sizeof(buf), "更新 %s", tbuf);
  } else {
    snprintf(buf, sizeof(buf), "更新 --:-- (%s)", fetchErr[0] ? fetchErr : "等待");
  }
  drawCNText(tft, 8, 218, buf, C_DIM, C_BG);
  char s[24];
  snprintf(s, sizeof(s), "RSSI %d", WiFi.RSSI());
  drawCNText(tft, 150, 218, s, C_DIM, C_BG);
}

// ============ OLED 状态屏 ============
void drawOled() {
  oled.clear();
  char b[48];
  snprintf(b, sizeof(b), "IP %s", wifiReady ? WiFi.localIP().toString().c_str() : "----");
  drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "RSSI %d dBm", WiFi.RSSI());
  drawCNText(oled, 0, 16, b, TFT_WHITE, TFT_BLACK);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu heap %luK",
           (unsigned long)(up / 3600), (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  drawCNText(oled, 0, 32, b, TFT_WHITE, TFT_BLACK);
  char wt[28];
  snprintf(wt, sizeof(wt), "天气 %s %dC", weatherReady ? wText : "--", weatherReady ? wTemp : 0);
  drawCNText(oled, 0, 48, wt, TFT_WHITE, TFT_BLACK);
}

// ============ 初始化 ============
void setup() {
  Serial.begin(115200);
  pinMode(18, OUTPUT);
  digitalWrite(18, HIGH);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(C_BG);
  drawCNText(tft, 100, 100, "启动中", C_FG, C_BG);

  oled.init();
  // 板载 OLED 左右镜像的根源：LovyanGFX 初始化发 0xA0（段重映射=正常），
  // 此模块需要 0xA1（列反转）。setRotation 只能整体翻转（128x64 非正方形无纯镜像档位）
  oled.writeCommand(0xA1);
  oled.clear();
  oled.setFont(&lgfx::fonts::Font2);
  oled.setCursor(0, 0);
  oled.print("TWEN51 booting...");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  WiFi.setAutoReconnect(true);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(200);
  wifiReady = (WiFi.status() == WL_CONNECTED);
  Serial.printf("WiFi: %s IP=%s\n", wifiReady ? "OK" : "FAIL",
                wifiReady ? WiFi.localIP().toString().c_str() : "-");

  // NTP + 上海时区（configTzTime 内部自带 TZ 设置，不会被覆盖）
  configTzTime("CST-8", "ntp.aliyun.com", "ntp1.aliyun.com", "time1.cloud.tencent.com");
  struct tm t;
  bool timeOk = getLocalTime(&t, 10000);
  if (!timeOk) Serial.println("NTP 同步失败");

  tft.fillScreen(C_BG);
  tft.fillRect(192, 0, 2, 192, C_DIM);   // 分隔线
  drawClock(t);
  drawDate(t);
  drawWeatherPanel();
  drawStatus();
  fetchWeather();
  drawWeatherPanel();
  drawStatus();
  drawOled();
}

void loop() {
  static int lastSec = -1;
  struct tm t;
  if (getLocalTime(&t, 0)) {
    if (t.tm_sec != lastSec) {
      lastSec = t.tm_sec;
      drawClock(t);
      drawOled();
      if (t.tm_sec == 0) {                // 每分钟重绘日期与状态
        drawDate(t);
        drawStatus();
      }
      if (t.tm_min == 0 && t.tm_sec == 0) {  // 每小时重新校时
        configTzTime("CST-8", "ntp.aliyun.com");
      }
    }
  }
  // 每 10 分钟刷新天气；未配置/失败则 30 秒后重试
  if (millis() - lastFetchTryMs > (weatherReady ? 600000UL : 30000UL)) {
    if (fetchWeather() && lastSec >= 0) {
      drawWeatherPanel();
      drawStatus();
    }
  }
  delay(50);
}
