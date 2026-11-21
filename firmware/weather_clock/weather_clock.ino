//  旅行天气时钟 —— P0 完整版
// WiFi(NVS持久化+AP配网门户) + NTP + 心知天气 + IP自动定位 + WebServer控制页 + LEDC背光调光
// 板卡: 天问 twen51 ESP32C3-Pro | 大屏 2.4" ST7789 SPI | 板载 OLED 状态屏
//
// 大屏接线: SCLK=0 MOSI=1 CS=3 DC=4 RES=10 BLK=18 VCC=3V3
// I2C(板载OLED): SDA=5 SCL=6
// 分区方案必须 Huge APP (3MB)

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <time.h>
#include <LovyanGFX.hpp>
#include "font_cn16.h"
#include "root_ca.h"

// ============ 首次开机默认值（之后以 NVS 保存的为准）============
const char* DEF_SSID  = "test";
const char* DEF_PASS  = "YOUR_WIFI_PASSWORD";
const char* DEF_CITY  = "湘潭";
const char* API_KEY   = "YOUR_SENIVERSE_KEY";   // 心知天气
const char* AMAP_KEY  = "YOUR_AMAP_KEY";   // 高德Web服务key：IP定位免费档5000次/日、QPS3（提交附件前脱敏）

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

// ============ 全局状态 ============
#define C_BG     0x1063
#define C_FG     0xFFFF
#define C_DIM    0x7BCF
#define C_ACCENT 0x05DF
#define C_WARN   0xFD20

Preferences prefs;
WebServer server(80);
DNSServer dns;

char    cfgSsid[33]  = "test";
char    cfgPass[64]  = "YOUR_WIFI_PASSWORD";
char    cfgCity[24]  = "湘潭";
char    cfgDisp[40]  = "湘潭";      // 显示名称（可含区县，如 湘潭市雨湖区）
uint8_t cfgBright    = 80;          // 0-100
bool    portalMode   = false;
bool    wifiReady    = false;
bool    timeValid    = false;
bool    uiDirty      = true;
bool    pendingRefetch = false;

char  wText[24] = "--";
int   wTemp = 0, wCode = 0;
char  wCity[40] = "湘潭";
bool  weatherReady = false;
uint32_t lastFetchMs = 0, lastFetchTryMs = 0;
time_t lastFetchT = 0;
char  fetchErr[16] = "";

// ============ 配置存取（NVS）============
void loadConfig() {
  prefs.begin("wclock", true);
  prefs.getString("ssid", cfgSsid, sizeof(cfgSsid));
  prefs.getString("pass", cfgPass, sizeof(cfgPass));
  prefs.getString("city", cfgCity, sizeof(cfgCity));
  prefs.getString("disp", cfgDisp, sizeof(cfgDisp));
  cfgBright = prefs.getUChar("bright", 80);
  prefs.end();
  if (!cfgSsid[0])  snprintf(cfgSsid, sizeof(cfgSsid), "%s", DEF_SSID);
  if (!cfgPass[0])  snprintf(cfgPass, sizeof(cfgPass), "%s", DEF_PASS);
  if (!cfgCity[0])  snprintf(cfgCity, sizeof(cfgCity), "%s", DEF_CITY);
  if (!cfgDisp[0])  snprintf(cfgDisp, sizeof(cfgDisp), "%s", cfgCity);
  Serial.printf("配置: ssid=%s city=%s disp=%s bright=%d\n", cfgSsid, cfgCity, cfgDisp, cfgBright);
}
// 返回持久化是否成功；接口层据此提示"已保存/保存失败"，避免假成功。
// 逐字段写入并逐条日志（不用 && 短路链）：任一字段失败仍尝试其余字段，且能定位失败项
bool saveConfig() {
  if (!prefs.begin("wclock", false)) return false;
  bool ok = true;
  if (prefs.putString("ssid", cfgSsid) != strlen(cfgSsid)) { ok = false; Serial.println("NVS: ssid 写入失败"); }
  if (prefs.putString("pass", cfgPass) != strlen(cfgPass)) { ok = false; Serial.println("NVS: pass 写入失败"); }
  if (prefs.putString("city", cfgCity) != strlen(cfgCity)) { ok = false; Serial.println("NVS: city 写入失败"); }
  if (prefs.putString("disp", cfgDisp) != strlen(cfgDisp)) { ok = false; Serial.println("NVS: disp 写入失败"); }
  if (prefs.putUChar("bright", cfgBright) != 1)            { ok = false; Serial.println("NVS: bright 写入失败"); }
  prefs.end();
  return ok;
}

// 夜间自动调光（时间驱动近似，零硬件）：22:00-6:00 生效亮度 = min(手动值, 40)。
// BH1750 就位后由此处改为光照策略驱动（预留传感器升级点）
uint8_t effectiveBright() {
  uint8_t v = cfgBright;
  struct tm t;
  if (timeValid && getLocalTime(&t, 0) && (t.tm_hour >= 22 || t.tm_hour < 6))
    v = v < 40 ? v : 40;
  return v;
}

void applyBrightness() {
  uint8_t duty = effectiveBright() * 255 / 100;   // Q2 低边驱动：duty 越大越亮
  ledcWrite(18, duty);
}

// ============ 场景引擎：全局数据（行为函数在文件后部）============
enum Scene { SC_SUNNY, SC_CLOUDY, SC_OVERCAST, SC_RAIN, SC_SNOW, SC_NIGHT };
Scene curScene = SC_CLOUDY;
// 场景预览覆盖（演示用）：>=0 强制选择对应场景，-1 恢复天气/昼夜自动联动
int sceneOverride = -1;

#define RGB565(r,g,b) ((((uint32_t)(r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)>>3))

// 场景调色板（全局共享色）
uint16_t skyTop, skyBot, gGround, gHill, gCloud, gCloudD, gSun, gCity, gWin, gRain, gFg, gAcc;

LGFX_Sprite band(&tft);   // 320x40 带状精灵，整屏分 6 条推送
bool bandOK = false;
int  driftStep = 0;

// 云位置表：{基准x, y, rx, ry}（避开时钟区 y<58 与日期区 y64-92）
struct CloudDef { int16_t x, y, rx, ry; };
const CloudDef cloudsByScene[][4] = {
  /*SUNNY*/   { {90,105,26,11}, {0,0,0,0}, {0,0,0,0}, {0,0,0,0} },
  /*CLOUDY*/  { {70,95,30,12}, {150,125,24,10}, {36,148,20,9}, {0,0,0,0} },
  /*OVERCAST*/{ {50,70,34,13}, {140,95,30,12}, {90,135,28,11}, {180,110,26,10} },
  /*RAIN*/    { {80,85,34,13}, {160,95,28,11}, {0,0,0,0}, {0,0,0,0} },
  /*SNOW*/    { {90,75,32,12}, {165,100,26,10}, {0,0,0,0}, {0,0,0,0} },
  /*NIGHT*/   { {0,0,0,0}, {0,0,0,0}, {0,0,0,0}, {0,0,0,0} },
};
// 城市建筑：{x, w, h}（基线 y=200，控制在 x<192 避开天气面板区）
const int16_t buildings[][3] = {
  {4,20,30},{30,14,50},{50,22,34},{78,16,58},{100,20,38},
  {126,14,28},{146,18,44},{170,22,32},
};
// 星星位置（夜，活动区 y92-198 左半屏）
const int16_t stars[][2] = { {24,96},{66,120},{118,92},{150,148},{102,166},{184,112},{38,150},{132,178} };
// 雨雪粒子
struct Drop { int x, y, v; };
Drop drops[14];
int  dropTick = 0;

uint16_t lerp565(uint16_t a, uint16_t b, uint8_t t) {
  int r1 = (a >> 11) & 0x1F, g1 = (a >> 5) & 0x3F, b1 = a & 0x1F;
  int r2 = (b >> 11) & 0x1F, g2 = (b >> 5) & 0x3F, b2 = b & 0x1F;
  return ((r1 + ((r2 - r1) * t) / 255) << 11) | ((g1 + ((g2 - g1) * t) / 255) << 5) | (b1 + ((b2 - b1) * t) / 255);
}
uint16_t skyColor(int y) {
  if (y >= 200) return gGround;
  return lerp565(skyTop, skyBot, (y * 255) / 199);
}

void paintSkyRect(int x, int y, int w, int h) {   // 文字区补天空底色
  for (int yy = y; yy < y + h && yy < 200; yy++)
    tft.fillRect(x, yy, w, 1, skyColor(yy));
}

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
    if (c < 0x80) {
      char t[2] = { (char)c, 0 };
      g.setTextColor(fg, bg);
      g.setCursor(x, y);
      g.print(t);
      x += g.textWidth(t);
      s++;
      continue;
    }
    char ch[4]; int n = (c & 0xE0) == 0xC0 ? 2 : 3;
    int got = 0;
    for (int i = 0; i < n && *s; i++) { ch[i] = *s++; got++; }
    if (got < n) break;
    ch[n] = 0;
    const CnGlyph* gl = findGlyph(ch);
    if (gl) {
      for (int i = 0; i < 256; i++) {
        bool on = gl->bits[(i >> 4) * 2 + ((i & 15) >> 3)] & (0x80 >> (i & 7));
        buf[i] = on ? fg : bg;
      }
      g.pushImage(x, y, 16, 16, buf);
    } else {
      g.drawRect(x, y, 16, 16, fg);
    }
    x += 16;
  }
  return x;
}

// 透明背景版：只画字形，bg 位置用透明色跳过（叠加在场景上用）
#define CN_T_MAGIC 0x0000
int16_t drawCNTextT(lgfx::LGFX_Device& g, int16_t x, int16_t y,
                    const char* s, uint16_t fg) {
  static uint16_t buf[256];
  g.setFont(&lgfx::fonts::Font2);
  while (*s) {
    uint8_t c = (uint8_t)*s;
    if (c < 0x80) {
      char t[2] = { (char)c, 0 };
      g.setTextColor(fg);
      g.setCursor(x, y);
      g.print(t);
      x += g.textWidth(t);
      s++;
      continue;
    }
    char ch[4]; int n = (c & 0xE0) == 0xC0 ? 2 : 3;
    int got = 0;
    for (int i = 0; i < n && *s; i++) { ch[i] = *s++; got++; }
    if (got < n) break;
    ch[n] = 0;
    const CnGlyph* gl = findGlyph(ch);
    if (gl) {
      for (int i = 0; i < 256; i++) {
        bool on = gl->bits[(i >> 4) * 2 + ((i & 15) >> 3)] & (0x80 >> (i & 7));
        buf[i] = on ? fg : CN_T_MAGIC;
      }
      g.pushImage(x, y, 16, 16, buf, CN_T_MAGIC);
    } else {
      g.drawRect(x, y, 16, 16, fg);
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

// HTTPClient 负数错误码 → 可读短词（面板小字与串口日志用）
const char* httpErrStr(int code) {
  switch (code) {
    case -1:  return "连接被拒";
    case -4:  return "未连接";
    case -5:  return "连接中断";
    case -8:  return "内存不足";
    case -11: return "读超时";
    default:  return "网络错误";
  }
}

// ============ 天气获取 ============
bool fetchWeather() {
  lastFetchTryMs = millis();
  WiFiClientSecure sec; sec.setCACert(ROOT_CA_DIGICERT_G2);   // 根证书校验防中间人；有效期检查依赖系统时间，NTP 同步后才可靠（onWifiReady 已保证顺序）
  HTTPClient http;
  String url = String("https://api.seniverse.com/v3/weather/now.json?key=") + API_KEY +
               "&location=" + urlEncode(cfgCity) + "&language=zh-Hans&unit=c";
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
        strncpy(wCity, cfgDisp, sizeof(wCity) - 1);
        weatherReady = true; fetchErr[0] = 0;
        lastFetchMs = millis();
        time(&lastFetchT);
        ok = true;
        Serial.printf("天气: %s %dC code=%d (%s)\n", wText, wTemp, wCode, wCity);
      }
    } else strcpy(fetchErr, "JSON解析失败");
  } else {
    Serial.printf("天气 HTTP %d\n", code);
    if (code < 0) snprintf(fetchErr, sizeof(fetchErr), "%s", httpErrStr(code));
    else snprintf(fetchErr, sizeof(fetchErr), "HTTP%d", code);
  }
  http.end();
  return ok;
}

// ============ IP 自动定位（高德 IP 定位，HTTPS+根证书校验）============
// 免费个人 key：IP定位 5000次/日、QPS 3（2022-06 调整公告，以控制台配额页为准）。
// 仅用户点"自动定位"时调用，Web 层另有 60s 最小间隔，不会触碰配额。
// 仅支持 IPv4、不解析国外 IP；city 对直辖市/无法解析 IP 可能返回空数组，此时回退 province。
bool autoLocate() {
  WiFiClientSecure sec; sec.setCACert(ROOT_CA_GLOBALSIGN_R3);
  HTTPClient http;
  String url = String("https://restapi.amap.com/v3/ip?key=") + AMAP_KEY + "&output=json";
  if (!http.begin(sec, url)) { Serial.println("定位: 连接失败"); return false; }
  http.setTimeout(8000);
  bool ok = false;
  int code = http.GET();
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString().c_str())) {
      const char* info = doc["info"] | "?";
      const char* infocode = doc["infocode"] | "?";
      if (strcmp(doc["status"] | "", "1") == 0) {
        JsonVariant vc = doc["city"];
        const char* city = vc.is<const char*>() ? vc.as<const char*>() : nullptr;
        if (!city || !city[0]) {                       // 空数组/null：直辖市或无法解析，回退省份
          JsonVariant vp = doc["province"];
          city = vp.is<const char*>() ? vp.as<const char*>() : nullptr;
        }
        if (city && city[0] && strcmp(city, "局域网") != 0) {
          char buf[24];
          snprintf(buf, sizeof(buf), "%s", city);
          size_t n = strlen(buf);
          if (n >= 3 && strcmp(buf + n - 3, "市") == 0) buf[n - 3] = 0;   // 去掉"市"后缀，与手填格式一致
          if (buf[0] && strlen(buf) <= 20) {
            snprintf(cfgCity, sizeof(cfgCity), "%s", buf);
            snprintf(cfgDisp, sizeof(cfgDisp), "%s", buf);
            snprintf(wCity, sizeof(wCity), "%s", cfgDisp);
            if (!saveConfig()) Serial.println("定位城市NVS保存失败");
            ok = true;
            Serial.printf("定位成功: %s (adcode=%s)\n", buf, doc["adcode"] | "?");
          }
        }
      }
      if (!ok) Serial.printf("定位失败: info=%s infocode=%s\n", info, infocode);   // 10003=配额超限 10001=key无效
    }
  } else Serial.printf("定位 HTTP %d\n", code);
  http.end();
  return ok;
}

// ============ 大屏布局 ============
void drawWeatherPanel() {
  if (portalMode) {
    tft.fillRect(196, 0, 124, 192, C_BG);
    drawCNText(tft, 204, 10, "配网模式", C_WARN, C_BG);
    return;
  }
  paintSkyRect(196, 0, 124, 200);
  tft.fillRect(192, 0, 2, 192, C_DIM);
  drawCNTextT(tft, 204, 10, wCity, gFg);
  drawCNTextT(tft, 204, 34, wText, gFg);
  if (weatherReady) {
    tft.setFont(&lgfx::fonts::Font6);
    tft.setTextColor(C_WARN);
    tft.setCursor(204, 62);
    tft.printf("%d", wTemp);
    int w = tft.textWidth(String(wTemp).c_str());
    drawCNTextT(tft, 204 + w + 6, 70, "℃", C_WARN);
  } else {
    drawCNTextT(tft, 204, 62, fetchErr, C_WARN);
  }
}

void drawClock() {
  paintSkyRect(8, 8, 148, 50);           // 时钟区补天空底（避开 y35+ 的太阳/月亮）
  paintSkyRect(160, 8, 32, 26);          // 秒区补天空底
  tft.setFont(&lgfx::fonts::Font7);      // 48px 数码管风格
  tft.setTextColor(gFg);
  tft.setCursor(8, 8);
  struct tm t;
  if (timeValid && getLocalTime(&t, 0)) {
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
  if (!timeValid || !getLocalTime(&t, 0)) return;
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

void drawStatus() {
  if (portalMode) {
    tft.fillRect(0, 214, 320, 26, C_BG);
    drawCNText(tft, 8, 218, "手机连接热点后访问 192.168.4.1", C_WARN, C_BG);
    return;
  }
  tft.fillRect(0, 214, 320, 26, gGround);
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
  drawCNTextT(tft, 8, 218, buf, gFg);
  char s[24];
  snprintf(s, sizeof(s), "RSSI %d", WiFi.RSSI());
  drawCNTextT(tft, 150, 218, s, gFg);
}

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

void drawOled() {
  // 不清屏：按行用不透明背景覆盖，避免全屏 clear 造成 1Hz 闪动
  char b[48];
  if (portalMode) {
    snprintf(b, sizeof(b), "AP %s", WiFi.softAPSSID().c_str());
    drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 16, "pass 12345678", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 32, "http://192.168.4.1", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 48, "配网模式 等待手机", TFT_WHITE, TFT_BLACK);
    return;
  }
  snprintf(b, sizeof(b), "IP %-16s", wifiReady ? WiFi.localIP().toString().c_str() : "----");
  drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "RSSI %-4d dBm", WiFi.RSSI());
  drawCNText(oled, 0, 16, b, TFT_WHITE, TFT_BLACK);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu %3luK",
           (unsigned long)(up / 3600) % 100, (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  drawCNText(oled, 0, 32, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "天气 %-12s %3dC", weatherReady ? wText : "--",
           weatherReady ? wTemp : -99);
  drawCNText(oled, 0, 48, b, TFT_WHITE, TFT_BLACK);
}

void redrawAll() {
  drawClock();
  drawDate();
  drawWeatherPanel();
  drawStatus();
  drawOled();
}

// ============ 场景引擎（分层：天空渐变/日月星/云/山丘/城市/地表/粒子）============
// 全局数据与色表在文件前部；本区块为场景行为函数
void applyPalette() {
  switch (curScene) {
    case SC_SUNNY:
      skyTop = RGB565(58,144,222);  skyBot = RGB565(183,222,246);
      gGround = RGB565(76,158,106); gHill = RGB565(52,124,84);
      gCloud = RGB565(255,255,255); gCloudD = RGB565(226,238,248);
      gSun = RGB565(255,205,66);    gCity = RGB565(70,96,120);
      gWin = RGB565(255,196,74);    gRain = RGB565(170,190,205);
      gFg = RGB565(18,40,66);       gAcc = RGB565(30,80,140);
      break;
    case SC_CLOUDY:
      skyTop = RGB565(110,150,190); skyBot = RGB565(205,218,230);
      gGround = RGB565(96,150,104); gHill = RGB565(70,120,90);
      gCloud = RGB565(240,244,248); gCloudD = RGB565(214,226,236);
      gSun = RGB565(255,210,90);    gCity = RGB565(64,88,110);
      gWin = RGB565(255,196,74);    gRain = RGB565(150,168,184);
      gFg = RGB565(18,40,66);       gAcc = RGB565(30,80,140);
      break;
    case SC_OVERCAST:
      skyTop = RGB565(128,136,146); skyBot = RGB565(196,203,210);
      gGround = RGB565(110,118,126); gHill = RGB565(88,96,104);
      gCloud = RGB565(168,178,188); gCloudD = RGB565(148,158,168);
      gSun = RGB565(255,210,90);    gCity = RGB565(58,68,80);
      gWin = RGB565(255,196,74);    gRain = RGB565(140,156,170);
      gFg = RGB565(26,34,44);       gAcc = RGB565(60,90,120);
      break;
    case SC_RAIN:
      skyTop = RGB565(72,82,94);    skyBot = RGB565(72,82,94);
      gGround = RGB565(52,60,68);   gHill = RGB565(40,48,56);
      gCloud = RGB565(44,52,62);    gCloudD = RGB565(36,44,52);
      gSun = RGB565(255,205,66);    gCity = RGB565(34,40,48);
      gWin = RGB565(255,196,74);    gRain = RGB565(168,186,204);
      gFg = RGB565(230,238,246);    gAcc = RGB565(120,180,220);
      break;
    case SC_SNOW:
      skyTop = RGB565(130,144,160); skyBot = RGB565(130,144,160);
      gGround = RGB565(190,196,204); gHill = RGB565(150,160,172);
      gCloud = RGB565(220,226,232); gCloudD = RGB565(200,208,216);
      gSun = RGB565(255,205,66);    gCity = RGB565(90,100,112);
      gWin = RGB565(255,196,74);    gRain = RGB565(240,244,250);
      gFg = RGB565(30,38,50);       gAcc = RGB565(70,100,140);
      break;
    case SC_NIGHT:
      skyTop = RGB565(8,14,34);     skyBot = RGB565(24,38,70);
      gGround = RGB565(14,20,30);   gHill = RGB565(10,14,22);
      gCloud = RGB565(60,72,92);    gCloudD = RGB565(48,58,76);
      gSun = RGB565(234,238,247);   gCity = RGB565(8,10,16);
      gWin = RGB565(255,198,74);    gRain = RGB565(168,186,204);
      gFg = RGB565(230,238,246);    gAcc = RGB565(120,180,220);
      break;
  }
}

void drawCloudS(LGFX_Sprite& g, int yoff, int x, int y, int rx, int ry, uint16_t c) {
  g.fillEllipse(x, y - yoff, rx, ry, c);
  g.fillEllipse(x - rx / 2, y - yoff - ry / 2, rx * 3 / 5, ry * 7 / 10, c);
  g.fillEllipse(x + rx / 2, y - yoff - ry / 3, rx / 2, ry * 2 / 3, c);
  g.fillRect(x - rx, y - yoff, rx * 2, ry / 2, c);
}

void drawSceneShapes(LGFX_Sprite& g, int yoff) {
  // 地表与山丘（先画，云和天体在其上层）
  g.fillCircle(55, 216 - yoff, 48, gHill);
  g.fillCircle(150, 214 - yoff, 36, gHill);
  // 城市
  for (auto& b : buildings)
    g.fillRect(b[0], 200 - b[2] - yoff, b[1], b[2], gCity);
  if (curScene == SC_NIGHT) {   // 夜间点窗
    for (auto& b : buildings)
      for (int wy = 200 - b[2] + 5; wy < 196; wy += 8)
        for (int wx = b[0] + 3; wx < b[0] + b[1] - 3; wx += 6)
          if ((wx * 7 + wy * 13) % 5 < 2)
            g.fillRect(wx, wy - yoff, 2, 3, gWin);
  }
  g.fillRect(0, 200 - yoff, 320, 40, gGround);
  g.fillRect(0, 200 - yoff, 320, 3, gHill);
  // 天体与云
  switch (curScene) {
    case SC_SUNNY:
      g.fillCircle(172, 48 - yoff, 18, RGB565(255,226,140));
      g.fillCircle(172, 48 - yoff, 13, gSun);
      drawCloudS(g, yoff, 90 + (driftStep * 2 % 300) - 40, 105, 26, 11, gCloud);
      break;
    case SC_CLOUDY:
      g.fillCircle(172, 48 - yoff, 16, RGB565(255,222,120));
      g.fillCircle(172, 48 - yoff, 11, gSun);
      drawCloudS(g, yoff, 70  + (driftStep * 2 % 300) - 40, 95,  30, 12, gCloud);
      drawCloudS(g, yoff, 150 + (driftStep * 3 % 300) - 40, 125, 24, 10, gCloudD);
      drawCloudS(g, yoff, 36  + (driftStep * 2 % 300) - 40, 148, 20, 9,  gCloudD);
      break;
    case SC_OVERCAST:
      drawCloudS(g, yoff, 50  + (driftStep * 2 % 300) - 40, 70,  34, 13, gCloudD);
      drawCloudS(g, yoff, 140 + (driftStep * 3 % 300) - 40, 95,  30, 12, gCloud);
      drawCloudS(g, yoff, 90  + (driftStep * 2 % 300) - 40, 135, 28, 11, gCloudD);
      drawCloudS(g, yoff, 180 + (driftStep * 2 % 300) - 40, 55,  26, 10, gCloud);
      break;
    case SC_RAIN:
      drawCloudS(g, yoff, 80  + (driftStep * 2 % 300) - 40, 70,  34, 13, gCloudD);
      drawCloudS(g, yoff, 160 + (driftStep * 3 % 300) - 40, 95,  28, 11, gCloud);
      break;
    case SC_SNOW:
      drawCloudS(g, yoff, 90  + (driftStep * 2 % 300) - 40, 75,  32, 12, gCloud);
      drawCloudS(g, yoff, 165 + (driftStep * 3 % 300) - 40, 100, 26, 10, gCloudD);
      break;
    case SC_NIGHT:
      g.fillCircle(172, 48 - yoff, 14, gSun);
      g.fillCircle(177, 44 - yoff, 12, skyColor(48));
      for (int i = 0; i < 8; i++)
        g.fillRect(stars[i][0], stars[i][1] - yoff, 2, 2,
                   (i % 3) ? RGB565(200,216,255) : RGB565(110,130,170));
      break;
  }
}

void renderScene() {
  if (!bandOK) return;
  for (int y0 = 0; y0 < 240; y0 += 40) {
    for (int i = 0; i < 40; i++) {
      int y = y0 + i;
      if (y >= 240) break;
      band.fillRect(0, i, 320, 1, skyColor(y));
    }
    drawSceneShapes(band, y0);
    band.pushSprite(0, y0);
  }
  redrawText();   // 场景重绘会盖掉文字，紧跟着补画
}

// 文字（时钟/日期/面板/状态）——在场景之上
void redrawText() {
  drawClock();
  drawDate();
  drawWeatherPanel();
  drawStatus();
}

void updateScene(bool force) {
  bool night = false;
  struct tm t;
  if (timeValid && getLocalTime(&t, 0)) night = (t.tm_hour >= 18 || t.tm_hour < 6);
  Scene want = SC_OVERCAST;
  if (night) want = SC_NIGHT;
  else if (!weatherReady) want = SC_CLOUDY;
  else if (strstr(wText, "雪")) want = SC_SNOW;
  else if (strstr(wText, "雨")) want = SC_RAIN;
  else if (strstr(wText, "云")) want = SC_CLOUDY;
  else if (strstr(wText, "晴")) want = SC_SUNNY;
  if (sceneOverride >= 0) want = (Scene)sceneOverride;   // 手动预览优先（演示用）
  if (force || want != curScene) {
    curScene = want;
    applyPalette();
    renderScene();
  }
}

void precipInit() {
  for (auto& d : drops) {
    d.x = random(4, 186);
    d.y = random(100, 150);
    d.v = 6;
  }
}

void precipTick() {   // 100ms 一次：雨/雪（活动区 y100-163，避开建筑与文字）
  bool snow = (curScene == SC_SNOW);
  dropTick++;
  for (int i = 0; i < 14; i++) {
    auto& d = drops[i];
    tft.fillRect(d.x, d.y, snow ? 3 : 2, snow ? 3 : 7, skyColor(d.y));
    d.y += d.v;
    if (snow) d.x += (dropTick / 3 + i) % 3 - 1;   // 雪花横向摆动
    if (d.x < 2) d.x = 2;
    if (d.x > 186) d.x = 186;
    if (d.y > 156) {
      d.x = random(4, 186);
      d.y = 112;
      d.v = snow ? random(2, 4) : random(6, 10);
    }
    tft.fillRect(d.x, d.y, snow ? 3 : 2, snow ? 3 : 7, gRain);
  }
}

void starTwinkle() {
  static int tw = 0;
  tw++;
  for (int i = 0; i < 8; i++) {
    uint16_t c = ((tw + i) % 4) ? RGB565(200,216,255) : RGB565(80,100,140);
    tft.fillRect(stars[i][0], stars[i][1], 2, 2, c);
  }
}

// ============ WiFi 连接与配网门户 ============
bool tryConnect(const char* ssid, const char* pass, uint32_t ms, bool keepAP) {
  // 上板实测（refactor 分支错密码回退场景）：候选连接失败后 SDK 自动重连仍在锤，
  // 在途 connecting 状态下扫描/begin 会报 "sta is connecting, cannot set config"。
  // 先断开在途连接。SDK 自动重连保留（main 无自实现掉线自愈，靠它恢复链路）
  WiFi.disconnect();
  WiFi.mode(keepAP ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(false);                  // 关 modem 省电，防手机热点掉线
  int n = WiFi.scanNetworks();           // 定位目标 AP（双频同名时取最强 BSSID）
  int best = -1;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == ssid && (best < 0 || (int)WiFi.RSSI(i) > (int)WiFi.RSSI(best))) best = i;
  if (best >= 0) {
    Serial.printf("目标AP: %s ch=%d rssi=%d\n",
                  WiFi.SSID(best).c_str(), WiFi.channel(best), WiFi.RSSI(best));
    WiFi.begin(ssid, pass, WiFi.channel(best), WiFi.BSSID(best));
  } else {
    Serial.printf("扫描未发现 %s（共 %d 个网络），盲连\n", ssid, n);
    WiFi.begin(ssid, pass);
  }
  WiFi.scanDelete();
  uint32_t t0 = millis(), lastPrint = 0;
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < ms) {
    if (millis() - lastPrint >= 2000) {
      lastPrint = millis();
      Serial.printf("[连接中 status=%d %ds]\n", WiFi.status(), (unsigned long)((millis() - t0) / 1000));
    }
    delay(200);
  }
  wifiReady = (WiFi.status() == WL_CONNECTED);
  return wifiReady;
}

void enterAPMode() {          // 建立热点+DNS；重试失败后可反复调用恢复
  uint64_t m = ESP.getEfuseMac();
  char apName[40];
  snprintf(apName, sizeof(apName), "WeatherClock-%04X", (uint16_t)(m >> 24));
  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect();
  WiFi.softAP(apName, "12345678");
  dns.stop();
  dns.start(53, "*", WiFi.softAPIP());
  server.begin();          // AP 网络接口已就绪，安全
  Serial.printf("配网热点: %s pass=12345678 ip=%s\n",
                apName, WiFi.softAPIP().toString().c_str());
}

void startPortal() {
  portalMode = true;
  wifiReady = false;        // STA 已断开，状态归零
  uiDirty = true;
  enterAPMode();
  drawPortalMain();
  drawOled();
}

void exitPortal() {
  portalMode = false;
  dns.stop();
  WiFi.mode(WIFI_STA);
  uiDirty = true;
}

void onWifiReady() {
  configTzTime("CST-8", "ntp.aliyun.com", "ntp1.aliyun.com", "time1.cloud.tencent.com");
  // 不阻塞等 NTP：对时由 loop 每秒 getLocalTime 探测置位 timeValid；
  // 证书有效期校验依赖系统时间，首次天气拉取由 pendingRefetch + timeValid 门控
  pendingRefetch = true;
  uiDirty = true;
}

// ============ WebServer ============
const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>旅行天气时钟</title><style>
body{background:#101828;color:#e8eef7;font-family:system-ui;max-width:480px;margin:0 auto;padding:16px}
h1{font-size:20px}h2{font-size:15px;color:#8fb8e8;margin:18px 0 8px}
.card{background:#1b2536;border-radius:12px;padding:12px;margin:8px 0}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.k{color:#7fa0c4;font-size:12px}.v{font-size:16px;font-weight:600}
input{background:#0d1420;color:#e8eef7;border:1px solid #33415e;border-radius:8px;padding:8px;width:100%;box-sizing:border-box;margin:4px 0}
button{background:#2d7dd2;color:#fff;border:0;border-radius:8px;padding:8px 14px;margin:4px 2px;font-size:14px}
button.gray{background:#3a4a63}button.orange{background:#c25e1e}
.row{display:flex;gap:6px;align-items:center}#br{flex:1}
small{color:#5e7397}
</style></head><body>
<h1>⏰ 旅行天气时钟</h1>
<div class="card"><div class="grid">
<div><div class="k">城市</div><div class="v" id="city">-</div></div>
<div><div class="k">天气</div><div class="v" id="weather">-</div></div>
<div><div class="k">信号</div><div class="v" id="rssi">-</div></div>
<div><div class="k">内存</div><div class="v" id="heap">-</div></div>
<div><div class="k">运行</div><div class="v" id="up">-</div></div>
<div><div class="k">IP</div><div class="v" id="ip">-</div></div>
</div><small id="mode"></small></div>

<h2>城市设置</h2>
<div class="card">
<input id="cityIn" placeholder="天气城市（地级市，如 湘潭）">
<input id="dispIn" placeholder="显示位置（可含区县，如 湘潭市雨湖区）">
<button onclick="setCity()">保存城市</button>
<button class="orange" onclick="locate()">自动定位</button>
<small>免费天气接口只支持地级市；想要区县级显示请手填"显示位置"，自动定位返回市级</small></div>

<h2>背光亮度</h2>
<div class="card"><div class="row"><input type="range" id="br" min="0" max="100">
<span id="brv"></span><button onclick="setBright()">应用</button></div></div>

<h2>场景预览</h2>
<div class="card">
<button class="gray" onclick="setScene(0)">晴</button>
<button class="gray" onclick="setScene(1)">多云</button>
<button class="gray" onclick="setScene(2)">阴</button>
<button class="gray" onclick="setScene(3)">雨</button>
<button class="gray" onclick="setScene(4)">雪</button>
<button class="gray" onclick="setScene(5)">夜</button>
<button class="orange" onclick="setScene('auto')">恢复自动</button>
<small>手动预览某场景用于演示；恢复自动后随真实天气与昼夜联动</small></div>

<h2>WiFi 配置（换环境用）</h2>
<div class="card">
<button class="gray" onclick="scan()">扫描周边WiFi</button>
<select id="ssidSel" style="width:100%"><option value="">— 点上方扫描后在此选择 —</option></select>
<input id="ssid" placeholder="WiFi名称（也可手动输入）">
<input id="pass" type="password" placeholder="WiFi密码">
<button onclick="setWifi()">连接并保存</button>
<small>连接失败会保留原WiFi配置，可重试</small></div>

<h2>其他</h2>
<div class="card"><button class="gray" onclick="portal()">进入配网模式(断开WiFi开热点)</button>
<button class="gray" onclick="reboot()">重启设备</button></div>

<script>
const $=id=>document.getElementById(id);
async function st(){try{const r=await fetch('/api/status');const d=await r.json();
$('city').textContent=d.city||'-';$('weather').textContent=(d.weather||'-')+' '+(d.temp??'?')+'℃';
$('rssi').textContent=d.rssi+'dBm';$('heap').textContent=d.heap+'K';$('up').textContent=d.up;
$('ip').textContent=d.ip;$('br').value=d.bright;$('brv').textContent=d.bright+'%';
$('cityIn').value=d.city||'';$('dispIn').value=d.disp||'';$('mode').textContent=d.mode=='ap'?'● 配网模式（无网络）':(d.online?'● 在线':'● 离线');}catch(e){}}
async function post(u,d){const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(d)});return r.json()}
async function setCity(){const r=await post('/api/city',{city:$('cityIn').value,disp:$('dispIn').value});alert(r.ok?(r.msg||'已保存，正在刷新天气'):'失败: '+(r.msg||''));st()}
async function locate(){const r=await post('/api/locate',{});alert(r.ok?'定位到: '+r.city:'定位失败'+(r.msg?': '+r.msg:''));st()}
async function setBright(){$('brv').textContent=$('br').value+'%';const r=await post('/api/bright',{v:$('br').value});if(!r.ok)alert(r.msg||'保存失败')}
async function setScene(v){const r=await post('/api/scene',{v:v});if(!r.ok)alert(r.msg||'设置失败')}
async function setWifi(){if(!$('ssid').value)return alert('请输入WiFi名称');
const r=await post('/api/wifi',{ssid:$('ssid').value,pass:$('pass').value});
alert(r.ok?('已连接 '+r.ip+(r.msg?' ('+r.msg+')':'')):'连接失败'+(r.msg?': '+r.msg:'，请检查名称密码后重试'));st()}
async function scan(){const r=await fetch('/api/scan');const d=await r.json();
const sel=$('ssidSel');sel.textContent='';
const head=document.createElement('option');head.value='';head.textContent='— 共 '+d.length+' 个，点选 —';sel.appendChild(head);
d.forEach(s=>{const o=document.createElement('option');o.value=s.s;o.textContent=s.s+' ('+s.q+'dBm)';sel.appendChild(o)})}
async function portal(){if(confirm('将断开当前WiFi并开启配网热点，继续？')){await post('/api/portal',{});location.href='http://192.168.4.1/'}}
async function reboot(){if(confirm('重启设备？')){await post('/api/reboot',{})}}
$('br').addEventListener('input',()=>{$('brv').textContent=$('br').value+'%'});
$('ssidSel').addEventListener('change',()=>{$('ssid').value=$('ssidSel').value});
st();setInterval(st,3000);
</script></body></html>)rawliteral";

// 统一 JSON 响应：动态值经 ArduinoJson 转义，避免手拼字符串产出无效 JSON
// （不用默认参数：Arduino IDE 自动生成的函数原型不带默认值会报错）
void sendResult(int code, bool ok, const char* msg, const char* ip, const char* city) {
  JsonDocument doc;
  doc["ok"] = ok ? 1 : 0;
  if (msg)  doc["msg"] = msg;
  if (ip)   doc["ip"] = ip;
  if (city) doc["city"] = city;
  String out; serializeJson(doc, out);
  server.send(code, "application/json", out);
}

void setupServerRoutes() {
  server.on("/", HTTP_GET, [] { server.send(200, "text/html", INDEX_HTML); });

  server.on("/api/status", HTTP_GET, [] {
    JsonDocument doc;
    doc["mode"]   = portalMode ? "ap" : "sta";
    doc["online"] = wifiReady;
    doc["city"]   = cfgCity;
    doc["disp"]   = cfgDisp;
    doc["weather"] = weatherReady ? wText : "--";
    doc["temp"]   = weatherReady ? wTemp : -99;
    doc["bright"] = cfgBright;
    doc["rssi"]   = WiFi.RSSI();
    doc["ip"]     = portalMode ? WiFi.softAPIP().toString()
                               : (wifiReady ? WiFi.localIP().toString() : "-");
    doc["heap"]   = ESP.getFreeHeap() / 1024;
    uint32_t up = millis() / 1000;
    char ub[12];
    snprintf(ub, sizeof(ub), "%02lu:%02lu:%02lu",
             (unsigned long)(up / 3600), (unsigned long)((up / 60) % 60), (unsigned long)(up % 60));
    doc["up"] = ub;
    if (weatherReady && lastFetchT) {
      struct tm ft; localtime_r(&lastFetchT, &ft);
      char fb[8]; strftime(fb, sizeof(fb), "%H:%M", &ft);
      doc["lastUp"] = fb;
    } else doc["lastUp"] = "--";
    String out; serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/city", HTTP_POST, [] {
    String c = server.arg("city"), d2 = server.arg("disp");
    c.trim(); d2.trim();
    if (!c.length() || c.length() > 20) { sendResult(400, false, "天气城市为1-7个汉字(地级市)", nullptr, nullptr); return; }
    if (d2.length() > 36) d2 = d2.substring(0, 36);
    snprintf(cfgCity, sizeof(cfgCity), "%s", c.c_str());
    snprintf(cfgDisp, sizeof(cfgDisp), "%s", d2.length() ? d2.c_str() : c.c_str());
    bool saved = saveConfig();
    pendingRefetch = true;
    if (saved) sendResult(200, true, nullptr, nullptr, nullptr);
    else sendResult(200, true, "城市已生效但NVS保存失败，重启后会丢失", nullptr, nullptr);
  });

  server.on("/api/bright", HTTP_POST, [] {
    int v = server.arg("v").toInt();
    if (v < 0 || v > 100) { sendResult(400, false, "0-100", nullptr, nullptr); return; }
    cfgBright = v;
    applyBrightness();
    if (!saveConfig()) { sendResult(200, false, "亮度已生效但NVS保存失败，重启后会丢失", nullptr, nullptr); return; }
    sendResult(200, true, nullptr, nullptr, nullptr);
  });

  server.on("/api/wifi", HTTP_POST, [] {
    String s = server.arg("ssid"), p = server.arg("pass");
    s.trim();
    if (!s.length() || s.length() > 32) { sendResult(400, false, "WiFi名称不合法", nullptr, nullptr); return; }
    // 候选凭据先验证、成功才写入 NVS；失败保留旧配置，设备仍能回连原网络
    char candSsid[33], candPass[64];
    snprintf(candSsid, sizeof(candSsid), "%s", s.c_str());
    snprintf(candPass, sizeof(candPass), "%s", p.c_str());
    bool ok = tryConnect(candSsid, candPass, 15000, portalMode);   // 测试期间保持热点存活
    if (ok) {
      snprintf(cfgSsid, sizeof(cfgSsid), "%s", candSsid);
      snprintf(cfgPass, sizeof(cfgPass), "%s", candPass);
      bool saved = saveConfig();
      if (portalMode) { exitPortal(); server.begin(); onWifiReady(); }
      else onWifiReady();
      sendResult(200, true, saved ? nullptr : "已连接但NVS保存失败，重启后需重新配置",
                 WiFi.localIP().toString().c_str(), nullptr);
    } else {
      if (portalMode) enterAPMode();                               // 恢复热点，旧凭据未动，可重试
      else tryConnect(cfgSsid, cfgPass, 6000, false);              // 回连原网络，恢复联网
      sendResult(200, false, "连接失败，已保留原WiFi配置，请检查名称密码后重试", nullptr, nullptr);
    }
    Serial.printf("WiFi切换尝试: %s -> %s\n", candSsid, ok ? "成功" : "失败");
  });

  server.on("/api/scan", HTTP_GET, [] {
    JsonDocument doc;
    if (!portalMode) { doc.to<JsonArray>(); String out; serializeJson(doc, out); server.send(200, "application/json", out); return; }
    int n = WiFi.scanNetworks();
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < n && arr.size() < 15; i++) {
      if (!WiFi.SSID(i).length()) continue;   // 跳过隐藏网络（空名在下拉里无意义）
      JsonObject o = arr.add<JsonObject>();
      o["s"] = WiFi.SSID(i);
      o["q"] = WiFi.RSSI(i);
    }
    WiFi.scanDelete();
    String out; serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/locate", HTTP_POST, [] {
    if (!wifiReady || portalMode) { sendResult(400, false, "无网络，先连接WiFi", nullptr, nullptr); return; }
    static uint32_t lastLocateMs = 0;               // 高德免费档限流保护：60s 最小间隔
    if (lastLocateMs && millis() - lastLocateMs < 60000) {
      sendResult(429, false, "定位过于频繁，请一分钟后再试", nullptr, nullptr); return;
    }
    lastLocateMs = millis();
    bool ok = autoLocate();
    pendingRefetch = ok;
    if (ok) sendResult(200, true, nullptr, nullptr, cfgCity);
    else sendResult(200, false, "定位失败，稍后重试", nullptr, nullptr);
  });

  // 场景预览（演示用）：v=0晴 1多云 2阴 3雨 4雪 5夜；v=auto 恢复自动联动
  server.on("/api/scene", HTTP_POST, [] {
    String v = server.arg("v"); v.trim();
    if (v == "auto" || !v.length()) {
      sceneOverride = -1;
    } else {
      int n = v.toInt();
      if (n < 0 || n > 5) { sendResult(400, false, "取值 0-5 或 auto", nullptr, nullptr); return; }
      sceneOverride = n;
    }
    updateScene(true);
    sendResult(200, true, nullptr, nullptr, nullptr);
  });

  server.on("/api/portal", HTTP_POST, [] {
    startPortal();
    sendResult(200, true, nullptr, nullptr, nullptr);
  });

  server.on("/api/reboot", HTTP_POST, [] {
    sendResult(200, true, nullptr, nullptr, nullptr);
    delay(300);
    ESP.restart();
  });

  server.onNotFound([] {
    if (portalMode) {
      server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
      server.send(302, "text/plain", "");
    } else server.send(404, "text/plain", "not found");
  });
}

// ============ 初始化 ============
void setup() {
  Serial.begin(115200);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(C_BG);
  drawCNText(tft, 100, 100, "启动中", C_FG, C_BG);

  oled.init();
  oled.writeCommand(0xA1);   // 段重映射，纠正板载 OLED 左右镜像
  oled.clear();
  oled.setFont(&lgfx::fonts::Font2);
  oled.setCursor(0, 0);
  oled.print("TWEN51 booting...");

  loadConfig();
  ledcAttach(18, 5000, 8);   // BLK 背光 PWM 5kHz 8bit
  applyBrightness();
  bandOK = (band.createSprite(320, 40) != nullptr);   // 场景带缓冲 25.6KB
  randomSeed(esp_random());
  precipInit();

  setupServerRoutes();   // 只注册路由；server.begin() 必须等网络接口就绪后再调

  uint32_t t0 = millis();
  WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
    if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
      Serial.printf("[WiFi事件] STA断开 reason=%d\n", info.wifi_sta_disconnected.reason);
    else if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED)
      Serial.println("[WiFi事件] STA已关联");
    else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP)
      Serial.printf("[WiFi事件] 获得IP %s\n", WiFi.localIP().toString().c_str());
  });
  if (tryConnect(cfgSsid, cfgPass, 12000, false)) {
    wifiReady = true;
    Serial.printf("WiFi: OK IP=%s\n", WiFi.localIP().toString().c_str());
    server.begin();        // STA 网络接口已就绪，安全
    onWifiReady();
    updateScene(true);     // 渲染场景底图（内含文字补画）
    drawOled();
    // 首次天气拉取由 loop 在 NTP 同步（timeValid）后执行——证书有效期校验依赖系统时间
  } else {
    Serial.println("WiFi: FAIL, 进入配网模式");
    startPortal();
  }
}

void loop() {
  if (portalMode) dns.processNextRequest();
  server.handleClient();

  static uint32_t lastTick = 0;
  if (millis() - lastTick >= 1000) {
    lastTick = millis();
    // 掉线诚实化：SDK 自动重连负责恢复链路，这里让 wifiReady/显示如实反映连接状态
    if (wifiReady && WiFi.status() != WL_CONNECTED) { wifiReady = false; uiDirty = true; }
    else if (!wifiReady && !portalMode && WiFi.status() == WL_CONNECTED) {
      wifiReady = true; uiDirty = true;
      onWifiReady();             // 重连成功：重新对时并安排天气刷新
    }
    applyBrightness();           // 夜间自动调光逐秒生效（生效值=手动值，22:00-6:00 上限 40）
    updateScene(false);          // 天气文字/昼夜切换 → 场景联动
    struct tm t;
    if (getLocalTime(&t, 0)) {
      if (!timeValid) { timeValid = true; uiDirty = true; }  // 首次同步成功，整屏补日期
      static int lastSec = -1;
      if (t.tm_sec != lastSec) {
        lastSec = t.tm_sec;
        if (!portalMode) {
          drawClock();
          if (t.tm_sec == 0) { drawDate(); drawStatus(); }
          if (t.tm_min == 0 && t.tm_sec == 0)
            configTzTime("CST-8", "ntp.aliyun.com", "ntp1.aliyun.com", "time1.cloud.tencent.com");
        }
      }
    }
    drawOled();   // 每 1s 刷新状态屏（配网/离线模式也要刷）
  }

  if (pendingRefetch && wifiReady && !portalMode && timeValid) {   // 时钟就绪才拉：证书校验依赖系统时间
    pendingRefetch = false;
    if (fetchWeather()) { drawWeatherPanel(); drawStatus(); }
  }

  // 每 10 分钟刷新天气；失败 30 秒重试（按最近一次尝试的结果选间隔，
  // weatherReady 只表示缓存可用，不参与调度）；时钟未同步前不拉
  if (wifiReady && !portalMode && timeValid &&
      millis() - lastFetchTryMs > (fetchErr[0] ? 30000UL : 600000UL)) {
    if (fetchWeather()) { drawWeatherPanel(); drawStatus(); }
  }

  // 配网模式下每 2 分钟自动重试已存热点（keepAP：重试期间热点保持可用，手机不掉线）
  static uint32_t lastPortalRetry = 0;
  if (portalMode && millis() - lastPortalRetry >= 120000) {
    lastPortalRetry = millis();
    Serial.println("配网模式: 重试已存热点...");
    if (tryConnect(cfgSsid, cfgPass, 8000, true)) {
      exitPortal();
      server.begin();      // STA 网络接口就绪后重新监听
      onWifiReady();
      Serial.println("重试成功，退出配网模式");
    } else {
      enterAPMode();       // tryConnect 把模式切到了 STA，恢复热点
    }
  }

  // 云漂移：每 2s 整场重绘（renderScene 内含文字补画）
  static uint32_t lastDrift = 0;
  if (!portalMode && bandOK && millis() - lastDrift >= 2000) {
    lastDrift = millis();
    if (curScene != SC_NIGHT) { driftStep++; renderScene(); }
  }
  // 雨雪粒子 100ms
  static uint32_t lastPrecip = 0;
  if (!portalMode && (curScene == SC_RAIN || curScene == SC_SNOW) && millis() - lastPrecip >= 100) {
    lastPrecip = millis();
    precipTick();
  }
  // 星星闪烁 900ms
  static uint32_t lastStar = 0;
  if (!portalMode && curScene == SC_NIGHT && millis() - lastStar >= 900) {
    lastStar = millis();
    starTwinkle();
  }

  if (uiDirty && !portalMode) {
    uiDirty = false;
    updateScene(true);                 // 全量重绘（可能刚从配网页面切回）
    drawOled();
  }
  delay(50);
}
