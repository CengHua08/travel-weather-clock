#pragma once
// ============ 场景引擎：天空渐变/日月星/云/山丘/城市/地表/粒子 ============
// 分层渲染：320x40 带状精灵整屏分 8 条推送；文字由 display_ui 在其上补画
#include <LovyanGFX.hpp>
#include "app_state.h"
#include "display_panel.h"

// 条带文字合批：把与本带相交的文字画进条带精灵（y0 = 本带顶端屏幕 y）
void drawBandText(lgfx::LovyanGFX& g, int y0);

#define RGB565(r,g,b) ((((uint32_t)(r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)>>3))

// ---------- 调色板与共享色 ----------
enum Scene { SC_SUNNY, SC_CLOUDY, SC_OVERCAST, SC_RAIN, SC_SNOW, SC_NIGHT };
Scene curScene = SC_CLOUDY;

uint16_t skyTop, skyBot, gGround, gHill, gCloud, gCloudD, gSun, gCity, gWin, gRain, gFg, gAcc;

LGFX_Sprite band(&tft);   // 320x40 带状精灵，整屏分 8 条推送
bool bandOK = false;
int  driftStep = 0;

// 云的实际走势在 drawSceneShapes() 里按场景 + driftStep 现算，这里不再保留静态位置表
// 城市建筑：{x, w, h}（基线 y=200，控制在 x<192 避开天气面板区）
const int16_t buildings[][3] = {
  {4,20,30},{30,14,50},{50,22,34},{78,16,58},{100,20,38},
  {126,14,28},{146,18,44},{170,22,32},
};
// 星星位置（夜）：只放净空天区 y96-134。最高楼顶在 142、日期区到 y92，
// 旧表有 3 颗（102,166 / 132,178 / 38,150）落在楼体内部，夜景时楼墙正中会闪点
const int16_t stars[][2] = { {24,96},{66,112},{118,96},{150,126},{84,102},{184,112},{38,134},{132,120} };
// 雨雪粒子
struct Drop { int x, y, v; };
Drop drops[14];
int  dropTick = 0;

inline uint16_t lerp565(uint16_t a, uint16_t b, uint8_t t) {
  int r1 = (a >> 11) & 0x1F, g1 = (a >> 5) & 0x3F, b1 = a & 0x1F;
  int r2 = (b >> 11) & 0x1F, g2 = (b >> 5) & 0x3F, b2 = b & 0x1F;
  return ((r1 + ((r2 - r1) * t) / 255) << 11) | ((g1 + ((g2 - g1) * t) / 255) << 5) | (b1 + ((b2 - b1) * t) / 255);
}
inline uint16_t skyColor(int y) {
  if (y >= 200) return gGround;
  return lerp565(skyTop, skyBot, (y * 255) / 199);
}

// 文字区补天空底色：只画 [ytop, ybot) 与矩形相交的可见行，y 坐标按 ytop 归一
inline void paintSkyRectClip(lgfx::LovyanGFX& g, int x, int y, int w, int h, int ytop, int ybot) {
  int a = y > ytop ? y : ytop;
  int e = y + h;
  int b = e < ybot ? e : ybot;
  if (b > 200) b = 200;
  for (int yy = a; yy < b; yy++)
    g.fillRect(x, yy - ytop, w, 1, skyColor(yy));
}
inline void paintSkyRect(int x, int y, int w, int h) {   // 全屏直绘版本
  paintSkyRectClip(tft, x, y, w, h, 0, 240);
}
inline void paintSkyRectTo(lgfx::LovyanGFX& g, int x, int y, int w, int h, int y0) {  // 条带版本
  paintSkyRectClip(g, x, y, w, h, y0, y0 + 40);
}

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

inline void drawCloudS(LGFX_Sprite& g, int yoff, int x, int y, int rx, int ry, uint16_t c) {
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
        for (int px = b[0] + 3; px < b[0] + b[1] - 3; px += 6)
          if ((px * 7 + wy * 13) % 5 < 2)
            g.fillRect(px, wy - yoff, 2, 3, gWin);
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
    drawBandText(band, y0);      // 文字在本带推送前合入条带：不再有"擦掉再补"的闪动
    band.pushSprite(0, y0);
  }
}

// 场景预览覆盖（演示用）：>=0 强制选择对应场景，-1 恢复天气/昼夜自动联动
int sceneOverride = -1;

// 天气/昼夜 → 场景选择
void updateScene(bool force) {
  bool night = false;
  struct tm t;
  if (net.timeValid && getLocalTime(&t, 0)) night = (t.tm_hour >= 18 || t.tm_hour < 6);
  Scene want = SC_OVERCAST;
  if (night) want = SC_NIGHT;
  else if (!wx.hasData) want = SC_CLOUDY;   // 有历史数据就用旧数据驱动场景（刷新中/失败不清）
  else if (strstr(wx.text, "雪")) want = SC_SNOW;
  else if (strstr(wx.text, "雨")) want = SC_RAIN;
  else if (strstr(wx.text, "云")) want = SC_CLOUDY;
  else if (strstr(wx.text, "晴")) want = SC_SUNNY;
  if (sceneOverride >= 0) want = (Scene)sceneOverride;   // 手动预览优先
  if (force || want != curScene) {
    curScene = want;
    applyPalette();
    renderScene();
  }
}

void sceneInit() {
  bandOK = (band.createSprite(320, 40) != nullptr);   // 场景带缓冲 25.6KB
  applyPalette();
}

// 该 x 列的建筑顶边 y（无建筑 = 地表 200）：雨雪落到屋顶即复位，
// 否则擦除时按天空色涂抹会直接在楼体上抠出一个个方块洞
inline int buildingTopAt(int x) {
  int top = 200;
  for (auto& b : buildings)
    if (x >= b[0] && x < b[0] + b[1] && 200 - b[2] < top) top = 200 - b[2];
  return top;
}

void precipInit() {
  for (auto& d : drops) {
    d.x = random(4, 186);
    d.y = random(112, 128);      // 云底最高在 y110，且不越过最高楼顶(142)
    d.v = 6;
  }
}

void precipTick() {   // 100ms 一次：雨/雪（只在云下净空区，避开云层/楼体/山丘）
  bool snow = (curScene == SC_SNOW);
  int w = snow ? 3 : 2, h = snow ? 3 : 7;
  dropTick++;
  for (int i = 0; i < 14; i++) {
    auto& d = drops[i];
    tft.fillRect(d.x, d.y, w, h, skyColor(d.y));   // 擦旧位置：该处必为天空（见下方不变量）
    d.y += d.v;
    if (snow) d.x += (dropTick / 3 + i) % 3 - 1;   // 雪花横向摆动
    if (d.x < 2) d.x = 2;
    if (d.x > 186) d.x = 186;
    int limit = buildingTopAt(d.x);                 // 落到屋顶
    if (limit > buildingTopAt(d.x + w - 1)) limit = buildingTopAt(d.x + w - 1);
    if (limit > 163) limit = 163;                   // 原活动区下限，避开 y168 起的山丘
    if (d.y + h > limit) {                          // 落地：回云下重下
      d.x = random(4, 186);
      d.y = 112;
      d.v = snow ? random(2, 4) : random(6, 10);
    }
    tft.fillRect(d.x, d.y, w, h, gRain);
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
