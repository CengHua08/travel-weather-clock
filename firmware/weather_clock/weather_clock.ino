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

// ============ 首次开机默认值（之后以 NVS 保存的为准）============
const char* DEF_SSID  = "test";
const char* DEF_PASS  = "YOUR_WIFI_PASSWORD";
const char* DEF_CITY  = "湘潭";
const char* API_KEY   = "YOUR_SENIVERSE_KEY";   // 心知天气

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
uint8_t cfgBright    = 80;          // 0-100
bool    portalMode   = false;
bool    wifiReady    = false;
bool    timeValid    = false;
bool    uiDirty      = true;
bool    pendingRefetch = false;

char  wText[24] = "--";
int   wTemp = 0, wCode = 0;
char  wCity[24] = "湘潭";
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
  cfgBright = prefs.getUChar("bright", 80);
  prefs.end();
  if (!cfgSsid[0])  snprintf(cfgSsid, sizeof(cfgSsid), "%s", DEF_SSID);
  if (!cfgPass[0])  snprintf(cfgPass, sizeof(cfgPass), "%s", DEF_PASS);
  if (!cfgCity[0])  snprintf(cfgCity, sizeof(cfgCity), "%s", DEF_CITY);
}
void saveConfig() {
  prefs.begin("wclock", false);
  prefs.putString("ssid", cfgSsid);
  prefs.putString("pass", cfgPass);
  prefs.putString("city", cfgCity);
  prefs.putUChar("bright", cfgBright);
  prefs.end();
}

void applyBrightness() {
  uint8_t duty = cfgBright * 255 / 100;   // Q2 低边驱动：duty 越大越亮
  ledcWrite(18, duty);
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
  WiFiClientSecure sec; sec.setInsecure();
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
        strncpy(wCity, cfgCity, sizeof(wCity) - 1);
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

// ============ IP 自动定位（ip-api.com 中文城市名）============
bool autoLocate() {
  HTTPClient http;
  http.begin("http://ip-api.com/json/?lang=zh-CN");
  http.setTimeout(8000);
  bool ok = false;
  int code = http.GET();
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString().c_str())) {
      JsonVariant vc = doc["city"];
      if (!vc.isNull()) {
        const char* city = vc.as<const char*>();
        if (city[0] && strlen(city) <= 20) {
          snprintf(cfgCity, sizeof(cfgCity), "%s", city);
          snprintf(wCity, sizeof(wCity), "%s", city);
          saveConfig();
          ok = true;
          Serial.printf("定位成功: %s\n", city);
        }
      }
    }
  }
  http.end();
  Serial.printf("定位 %s HTTP%d\n", ok ? "OK" : "失败", code);
  return ok;
}

// ============ 大屏布局 ============
void drawWeatherPanel() {
  tft.fillRect(196, 0, 124, 192, C_BG);
  if (portalMode) {
    drawCNText(tft, 204, 10, "配网模式", C_WARN, C_BG);
    return;
  }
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

void drawClock() {
  tft.setFont(&lgfx::fonts::Font7);
  tft.setTextColor(C_FG, C_BG);
  tft.setCursor(8, 8);
  struct tm t;
  if (timeValid && getLocalTime(&t, 0)) {
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    tft.print(buf);
    tft.setFont(&lgfx::fonts::Font4);
    tft.setTextColor(C_ACCENT, C_BG);
    tft.setCursor(160, 32);
    tft.printf("%02d", t.tm_sec);
    return;
  }
  tft.print("--:--");
}

void drawDate() {
  struct tm t;
  if (!timeValid || !getLocalTime(&t, 0)) return;
  char d[16];
  strftime(d, sizeof(d), "%Y-%m-%d", &t);
  const char* wk = "日一二三四五六";
  int off = (t.tm_wday % 7) * 3;
  char day[4];
  memcpy(day, wk + off, 3);
  day[3] = 0;
  char wd[12];
  snprintf(wd, sizeof(wd), "星期%s", day);
  int x = drawCNText(tft, 8, 72, d, C_DIM, C_BG);
  drawCNText(tft, x + 8, 72, wd, C_DIM, C_BG);
}

void drawStatus() {
  tft.fillRect(0, 214, 320, 26, C_BG);
  char buf[48];
  if (portalMode) {
    drawCNText(tft, 8, 218, "手机连接热点后访问 192.168.4.1", C_WARN, C_BG);
    return;
  }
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
  oled.clear();
  char b[48];
  if (portalMode) {
    snprintf(b, sizeof(b), "AP %s", WiFi.softAPSSID().c_str());
    drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 16, "pass 12345678", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 32, "http://192.168.4.1", TFT_WHITE, TFT_BLACK);
    drawCNText(oled, 0, 48, "配网模式 等待手机", TFT_WHITE, TFT_BLACK);
    return;
  }
  snprintf(b, sizeof(b), "IP %s", wifiReady ? WiFi.localIP().toString().c_str() : "----");
  drawCNText(oled, 0, 0, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "RSSI %d dBm", WiFi.RSSI());
  drawCNText(oled, 0, 16, b, TFT_WHITE, TFT_BLACK);
  uint32_t up = millis() / 1000;
  snprintf(b, sizeof(b), "up %02lu:%02lu heap %luK",
           (unsigned long)(up / 3600), (unsigned long)((up / 60) % 60),
           (unsigned long)(ESP.getFreeHeap() / 1024));
  drawCNText(oled, 0, 32, b, TFT_WHITE, TFT_BLACK);
  snprintf(b, sizeof(b), "天气 %s %dC %s", weatherReady ? wText : "--",
           weatherReady ? wTemp : 0, portalMode ? "AP" : (wifiReady ? "" : "off"));
  drawCNText(oled, 0, 48, b, TFT_WHITE, TFT_BLACK);
}

void redrawAll() {
  drawClock();
  drawDate();
  drawWeatherPanel();
  drawStatus();
  drawOled();
}

// ============ WiFi 连接与配网门户 ============
bool tryConnect(uint32_t ms) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(cfgSsid, cfgPass);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < ms) delay(100);
  wifiReady = (WiFi.status() == WL_CONNECTED);
  return wifiReady;
}

void startPortal() {
  portalMode = true;
  wifiReady = false;        // STA 已断开，状态归零
  uiDirty = true;
  uint64_t m = ESP.getEfuseMac();
  char apName[40];
  snprintf(apName, sizeof(apName), "WeatherClock-%04X", (uint16_t)(m >> 24));
  WiFi.mode(WIFI_AP_STA);
  WiFi.disconnect();
  WiFi.softAP(apName, "12345678");
  dns.start(53, "*", WiFi.softAPIP());
  Serial.printf("配网热点: %s pass=12345678 ip=%s\n",
                apName, WiFi.softAPIP().toString().c_str());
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
  struct tm t;
  timeValid = getLocalTime(&t, 10000);
  if (!timeValid) Serial.println("NTP 同步失败");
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
<div class="card"><input id="cityIn" placeholder="城市名（中文）">
<button onclick="setCity()">保存城市</button>
<button class="orange" onclick="locate()">自动定位</button></div>

<h2>背光亮度</h2>
<div class="card"><div class="row"><input type="range" id="br" min="0" max="100">
<span id="brv"></span><button onclick="setBright()">应用</button></div></div>

<h2>WiFi 配置（换环境用）</h2>
<div class="card">
<button class="gray" onclick="scan()">扫描周边WiFi</button>
<input id="ssid" placeholder="WiFi名称" list="ssids"><datalist id="ssids"></datalist>
<input id="pass" type="password" placeholder="WiFi密码">
<button onclick="setWifi()">连接并保存</button>
<small>保存后设备自动重启连接新WiFi</small></div>

<h2>其他</h2>
<div class="card"><button class="gray" onclick="portal()">进入配网模式(断开WiFi开热点)</button>
<button class="gray" onclick="reboot()">重启设备</button></div>

<script>
const $=id=>document.getElementById(id);
async function st(){try{const r=await fetch('/api/status');const d=await r.json();
$('city').textContent=d.city||'-';$('weather').textContent=(d.weather||'-')+' '+(d.temp??'?')+'℃';
$('rssi').textContent=d.rssi+'dBm';$('heap').textContent=d.heap+'K';$('up').textContent=d.up;
$('ip').textContent=d.ip;$('br').value=d.bright;$('brv').textContent=d.bright+'%';
$('cityIn').value=d.city||'';$('mode').textContent=d.mode=='ap'?'● 配网模式（无网络）':(d.online?'● 在线':'● 离线');}catch(e){}}
async function post(u,d){const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(d)});return r.json()}
async function setCity(){const r=await post('/api/city',{city:$('cityIn').value});alert(r.ok?'已保存，正在刷新天气':'失败: '+(r.msg||''));st()}
async function locate(){const r=await post('/api/locate',{});alert(r.ok?'定位到: '+r.city:'定位失败'+(r.msg?': '+r.msg:''));st()}
async function setBright(){$('brv').textContent=$('br').value+'%';await post('/api/bright',{v:$('br').value})}
async function setWifi(){if(!$('ssid').value)return alert('请输入WiFi名称');
const r=await post('/api/wifi',{ssid:$('ssid').value,pass:$('pass').value});
alert(r.ok?'已连接 '+r.ip:'连接失败'+(r.msg?': '+r.msg:'，请检查名称密码后重试'));st()}
async function scan(){const r=await fetch('/api/scan');const d=await r.json();
$('ssids').innerHTML=d.map(s=>`<option value="${s.s}">${s.s} (${s.q})</option>`).join('');
alert('扫描到 '+d.length+' 个WiFi，WiFi名称输入框下拉可选')}
async function portal(){if(confirm('将断开当前WiFi并开启配网热点，继续？')){await post('/api/portal',{});location.href='http://192.168.4.1/'}}
async function reboot(){if(confirm('重启设备？')){await post('/api/reboot',{})}}
$('br').addEventListener('input',()=>{$('brv').textContent=$('br').value+'%'});
st();setInterval(st,3000);
</script></body></html>)rawliteral";

void setupServerRoutes() {
  server.on("/", HTTP_GET, [] { server.send(200, "text/html", INDEX_HTML); });

  server.on("/api/status", HTTP_GET, [] {
    JsonDocument doc;
    doc["mode"]   = portalMode ? "ap" : "sta";
    doc["online"] = wifiReady;
    doc["city"]   = cfgCity;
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
    String c = server.arg("city");
    c.trim();
    if (!c.length() || c.length() > 20) { server.send(400, "application/json", "{\"ok\":0,\"msg\":\"城市名为1-7个汉字\"}"); return; }
    snprintf(cfgCity, sizeof(cfgCity), "%s", c.c_str());
    saveConfig();
    pendingRefetch = true;
    server.send(200, "application/json", "{\"ok\":1}");
  });

  server.on("/api/bright", HTTP_POST, [] {
    int v = server.arg("v").toInt();
    if (v < 0 || v > 100) { server.send(400, "application/json", "{\"ok\":0,\"msg\":\"0-100\"}"); return; }
    cfgBright = v;
    saveConfig();
    applyBrightness();
    server.send(200, "application/json", "{\"ok\":1}");
  });

  server.on("/api/wifi", HTTP_POST, [] {
    String s = server.arg("ssid"), p = server.arg("pass");
    s.trim();
    if (!s.length() || s.length() > 32) { server.send(400, "application/json", "{\"ok\":0,\"msg\":\"WiFi名称不合法\"}"); return; }
    snprintf(cfgSsid, sizeof(cfgSsid), "%s", s.c_str());
    snprintf(cfgPass, sizeof(cfgPass), "%s", p.c_str());
    saveConfig();
    server.send(200, "application/json", "{\"ok\":1,\"msg\":\"正在连接\"}");
    if (tryConnect(15000)) {
      if (portalMode) exitPortal();
      onWifiReady();
      Serial.printf("WiFi已切换: %s\n", cfgSsid);
    } else {
      Serial.printf("WiFi连接失败: %s\n", cfgSsid);
    }
  });

  server.on("/api/scan", HTTP_GET, [] {
    JsonDocument doc;
    if (!portalMode) { doc.to<JsonArray>(); String out; serializeJson(doc, out); server.send(200, "application/json", out); return; }
    int n = WiFi.scanNetworks();
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < n && i < 15; i++) {
      JsonObject o = arr.add<JsonObject>();
      o["s"] = WiFi.SSID(i);
      o["q"] = WiFi.RSSI(i);
    }
    WiFi.scanDelete();
    String out; serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/locate", HTTP_POST, [] {
    if (!wifiReady || portalMode) { server.send(400, "application/json", "{\"ok\":0,\"msg\":\"无网络，先连接WiFi\"}"); return; }
    bool ok = autoLocate();
    pendingRefetch = ok;
    String r = ok ? String("{\"ok\":1,\"city\":\"") + cfgCity + "\"}"
                  : "{\"ok\":0,\"msg\":\"定位失败，稍后重试\"}";
    server.send(200, "application/json", r);
  });

  server.on("/api/portal", HTTP_POST, [] {
    startPortal();
    server.send(200, "application/json", "{\"ok\":1}");
  });

  server.on("/api/reboot", HTTP_POST, [] {
    server.send(200, "application/json", "{\"ok\":1}");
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

  setupServerRoutes();
  server.begin();

  uint32_t t0 = millis();
  if (tryConnect(12000)) {
    wifiReady = true;
    Serial.printf("WiFi: OK IP=%s\n", WiFi.localIP().toString().c_str());
    onWifiReady();
    tft.fillScreen(C_BG);
    tft.fillRect(192, 0, 2, 192, C_DIM);
    redrawAll();
    fetchWeather();
    drawWeatherPanel();
    drawStatus();
    drawOled();
    pendingRefetch = false;   // setup 已直接拉取，避免 loop 再补一次重复请求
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
    struct tm t;
    if (getLocalTime(&t, 0)) {
      if (!timeValid) { timeValid = true; uiDirty = true; }  // 首次同步成功，整屏补日期
      static int lastSec = -1;
      if (t.tm_sec != lastSec) {
        lastSec = t.tm_sec;
        if (!portalMode) {
          drawClock();
          if (t.tm_sec == 0) { drawDate(); drawStatus(); }
          if (t.tm_min == 0 && t.tm_sec == 0) configTzTime("CST-8", "ntp.aliyun.com");
        }
      }
    }
    drawOled();   // 每 1s 刷新状态屏（配网/离线模式也要刷）
  }

  if (pendingRefetch && wifiReady && !portalMode) {
    pendingRefetch = false;
    if (fetchWeather()) { drawWeatherPanel(); drawStatus(); }
  }

  // 每 10 分钟刷新天气；失败 30 秒重试
  if (wifiReady && !portalMode && millis() - lastFetchTryMs > (weatherReady ? 600000UL : 30000UL)) {
    if (fetchWeather()) { drawWeatherPanel(); drawStatus(); }
  }

  if (uiDirty && !portalMode) {
    uiDirty = false;
    tft.fillScreen(C_BG);              // 全量重绘（可能刚从配网页面切回）
    tft.fillRect(192, 0, 2, 192, C_DIM);
    redrawAll();
  }
  delay(50);
}
