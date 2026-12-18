#pragma once
// ============ 场景引擎：昼夜+天气正交组合 / 磨砂卡片底 / 粒子与闪电 ============
// 分层渲染：320x40 带状精灵（25.6KB）分条带合成底图、动效与文字后推送，零闪烁
#include <math.h>
#include <LovyanGFX.hpp>
#include "app_state.h"
#include "display_panel.h"

void drawBandText(lgfx::LovyanGFX& g, int y0);

#define RGB565(r,g,b) ((((uint32_t)(r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)>>3))

// ---------- 场景枚举（与 /api/scene 兼容：0-5 保持原义，6=雷雨 7=雾霾）----------
enum Scene {
  SC_SUNNY = 0, SC_CLOUDY = 1, SC_OVERCAST = 2,
  SC_RAIN = 3, SC_SNOW = 4, SC_NIGHT = 5,
  SC_THUNDER = 6, SC_HAZE = 7
};

enum class DayPhase : uint8_t { DAY, DAWN, DUSK, NIGHT };
enum class WeatherKind : uint8_t { CLEAR, CLOUDY, OVERCAST, RAIN, SNOW, THUNDER, HAZE };

Scene       curScene = SC_CLOUDY;
DayPhase    curDay   = DayPhase::DAY;
WeatherKind curWx    = WeatherKind::CLOUDY;
int         sceneOverride = -1;   // >=0 手动预览（0-7），-1 自动联动

// 共享调色板
uint16_t skyTop, skyBot, gGround, gHill, gCloud, gCloudD, gSun, gCity, gWin, gRain, gFg, gAcc, gShadow;
uint16_t gCardTint, gCardBorder, gCardFg, gCardDim, gCardAcc, gTempCol;
uint8_t  gCardAlpha = 148;

// 磨砂天气卡片几何（右侧 118x202 圆角卡片）
constexpr int CARD_X = 198;
constexpr int CARD_Y = 6;
constexpr int CARD_W = 118;
constexpr int CARD_H = 202;
constexpr int SCENE_W = 198;      // 左侧场景有效宽度

LGFX_Sprite band(&tft);
bool bandOK = false;
int  driftStep = 0;

// 闪电状态（雷阵雨时偶发）
uint8_t lightningFrames = 0;
uint32_t nextLightningMs = 0;

// 城市建筑：{x, w, h}（基线 y=200，全部在 x<192 避开右侧卡片）
const int16_t buildings[][3] = {
  {4,20,30},{30,14,50},{50,22,34},{78,16,58},{100,20,38},
  {126,14,28},{146,18,44},{170,22,32},
};

// 星星（12颗，落在净空天区 y88..136，避开楼顶 y>=142 与日期区 y66..84 与月亮）
const int16_t stars[][2] = {
  {18,92},{46,106},{74,90},{102,114},{128,94},{150,124},
  {30,130},{62,124},{88,104},{116,134},{140,108},{184,116}
};

// 雨雪粒子（20个，含景深层与落地水花）
constexpr int DROP_COUNT = 20;
struct Drop {
  int16_t x, y;
  int8_t  v;
  uint8_t layer;     // 0=远景暗慢 1=近景亮快
  int16_t splashX, splashY;
  uint8_t splashTtl;
};
Drop drops[DROP_COUNT];
int  dropTick = 0;

inline uint16_t lerp565(uint16_t a, uint16_t b, uint8_t t) {
  int r1 = (a >> 11) & 0x1F, g1 = (a >> 5) & 0x3F, b1 = a & 0x1F;
  int r2 = (b >> 11) & 0x1F, g2 = (b >> 5) & 0x3F, b2 = b & 0x1F;
  return ((r1 + ((r2 - r1) * t) / 255) << 11)
       | ((g1 + ((g2 - g1) * t) / 255) << 5)
       | (b1 + ((b2 - b1) * t) / 255);
}

inline uint16_t skyColor(int y) {
  if (y < 0) y = 0;
  if (y >= 200) return gGround;
  return lerp565(skyTop, skyBot, (y * 255) / 199);
}

inline uint16_t cardColor(int y) {
  return lerp565(skyColor(y), gCardTint, gCardAlpha);
}

// 磨砂卡片第 y 行的左右内缩（实现 8px 圆角）
inline int cardCornerInset(int y) {
  int d = -1;
  if (y < CARD_Y + 6) d = (CARD_Y + 6) - y;
  else if (y > CARD_Y + CARD_H - 7) d = y - (CARD_Y + CARD_H - 7);
  if (d <= 0) return 0;
  if (d <= 2) return 1;
  if (d <= 4) return 2;
  return 4;
}

// 通用矩形补天空色（供秒数字局部擦除用）
inline void paintSkyRectClip(lgfx::LovyanGFX& g, int x, int y, int w, int h, int ytop, int ybot) {
  int a = y > ytop ? y : ytop;
  int e = y + h;
  int b = e < ybot ? e : ybot;
  if (b > 200) b = 200;
  for (int yy = a; yy < b; yy++)
    g.fillRect(x, yy - ytop, w, 1, skyColor(yy));
}
inline void paintSkyRectTo(lgfx::LovyanGFX& g, int x, int y, int w, int h, int y0) {
  paintSkyRectClip(g, x, y, w, h, y0, y0 + 40);
}

// 卡片内部局部补磨砂底（供 5s 传感器局部刷新与天气面板使用；bandH=40 条带 / 240 全屏）
inline void paintCardRectTo(lgfx::LovyanGFX& g, int x, int y, int w, int h, int y0, int bandH = 40) {
  int a = y > y0 ? y : y0;
  int b = (y + h) < (y0 + bandH) ? (y + h) : (y0 + bandH);
  if (a < CARD_Y) a = CARD_Y;
  if (b > CARD_Y + CARD_H) b = CARD_Y + CARD_H;
  for (int yy = a; yy < b; yy++) {
    int ins = cardCornerInset(yy);
    int lx = CARD_X + ins + 1;
    int rx = CARD_X + CARD_W - ins - 1;
    int x0 = x > lx ? x : lx;
    int x1 = (x + w) < rx ? (x + w) : rx;
    if (x1 > x0) g.fillRect(x0, yy - y0, x1 - x0, 1, cardColor(yy));
  }
}

// 在条带或全屏内绘制右侧磨砂卡片底板 + 细圆角描边
inline void drawFrostedCardBg(lgfx::LovyanGFX& g, int y0, int bandH = 40) {
  int a = y0 > CARD_Y ? y0 : CARD_Y;
  int b = (y0 + bandH) < (CARD_Y + CARD_H) ? (y0 + bandH) : (CARD_Y + CARD_H);
  for (int yy = a; yy < b; yy++) {
    int ins = cardCornerInset(yy);
    int cx = CARD_X + ins;
    int cw = CARD_W - ins * 2;
    g.fillRect(cx, yy - y0, cw, 1, cardColor(yy));
    if (yy == CARD_Y || yy == CARD_Y + CARD_H - 1) {
      g.fillRect(cx, yy - y0, cw, 1, gCardBorder);
    } else {
      g.drawPixel(cx, yy - y0, gCardBorder);
      g.drawPixel(cx + cw - 1, yy - y0, gCardBorder);
    }
  }
}

// ---------- 表面轮廓碰撞（建筑屋顶 + 两座山丘 + 地面）----------
inline int hillTopAt(int x) {
  int top = 200;
  int dx1 = x - 55;
  if (dx1 >= -48 && dx1 <= 48) {
    int y1 = 216 - (int)sqrtf((float)(48 * 48 - dx1 * dx1));
    if (y1 < top) top = y1;
  }
  int dx2 = x - 150;
  if (dx2 >= -36 && dx2 <= 36) {
    int y2 = 214 - (int)sqrtf((float)(36 * 36 - dx2 * dx2));
    if (y2 < top) top = y2;
  }
  return top;
}

inline int buildingTopAt(int x) {
  int top = 200;
  for (auto& b : buildings)
    if (x >= b[0] && x < b[0] + b[1] && 200 - b[2] < top) top = 200 - b[2];
  return top;
}

inline int sceneSurfaceTopAt(int x) {
  int bt = buildingTopAt(x);
  int ht = hillTopAt(x);
  return bt < ht ? bt : ht;
}

// ---------- 调色板：按 DayPhase × WeatherKind 组合 ----------
void applyPalette() {
  bool night = (curDay == DayPhase::NIGHT);

  // 先按昼夜定基准色
  if (curDay == DayPhase::DAY) {
    skyTop = RGB565(52,138,224);  skyBot = RGB565(182,224,248);
    gGround = RGB565(74,156,104); gHill = RGB565(50,122,82);
    gCloud = RGB565(255,255,255); gCloudD = RGB565(222,235,246);
    gSun = RGB565(255,208,68);    gCity = RGB565(68,94,118);
    gFg = RGB565(16,38,64);       gAcc = RGB565(24,74,132);
    gShadow = RGB565(150,196,228);
  } else if (curDay == DayPhase::DAWN) {
    skyTop = RGB565(74,104,172);  skyBot = RGB565(246,184,132);
    gGround = RGB565(68,124,88);  gHill = RGB565(48,96,72);
    gCloud = RGB565(255,232,216); gCloudD = RGB565(226,188,176);
    gSun = RGB565(255,180,82);    gCity = RGB565(62,64,86);
    gFg = RGB565(255,248,240);    gAcc = RGB565(255,214,150);
    gShadow = RGB565(54,48,74);
  } else if (curDay == DayPhase::DUSK) {
    skyTop = RGB565(54,62,126);   skyBot = RGB565(236,134,94);
    gGround = RGB565(54,84,72);   gHill = RGB565(38,62,56);
    gCloud = RGB565(248,196,174); gCloudD = RGB565(186,128,136);
    gSun = RGB565(255,148,66);    gCity = RGB565(42,40,62);
    gFg = RGB565(255,244,236);    gAcc = RGB565(255,200,132);
    gShadow = RGB565(36,30,58);
  } else {
    skyTop = RGB565(8,14,34);     skyBot = RGB565(26,42,78);
    gGround = RGB565(14,20,30);   gHill = RGB565(10,14,22);
    gCloud = RGB565(62,74,96);    gCloudD = RGB565(46,56,76);
    gSun = RGB565(236,240,248);   gCity = RGB565(8,10,16);
    gFg = RGB565(234,242,252);    gAcc = RGB565(124,186,232);
    gShadow = RGB565(4,8,18);
  }

  gWin  = RGB565(255,198,74);
  gRain = night ? RGB565(150,180,214) : RGB565(184,212,236);

  // 再按天气现象叠加氛围调制
  switch (curWx) {
    case WeatherKind::CLEAR:
      break;
    case WeatherKind::CLOUDY:
      if (curDay == DayPhase::DAY) {
        skyTop = RGB565(98,144,190); skyBot = RGB565(202,218,234);
        gGround = RGB565(88,146,102); gHill = RGB565(64,114,86);
      }
      break;
    case WeatherKind::OVERCAST:
      if (night) {
        skyTop = RGB565(18,24,38); skyBot = RGB565(38,48,66);
        gCloud = RGB565(72,82,98); gCloudD = RGB565(54,62,76);
      } else {
        skyTop = RGB565(118,128,140); skyBot = RGB565(192,200,208);
        gGround = RGB565(102,112,120); gHill = RGB565(80,90,98);
        gCloud = RGB565(172,182,192); gCloudD = RGB565(144,154,166);
        gCity = RGB565(56,66,78);
        gFg = RGB565(24,34,46); gAcc = RGB565(52,86,120);
        gShadow = RGB565(152,162,172);
      }
      break;
    case WeatherKind::RAIN:
      if (night) {
        skyTop = RGB565(12,18,32); skyBot = RGB565(28,40,60);
        gCloud = RGB565(44,54,70); gCloudD = RGB565(32,40,54);
        gGround = RGB565(18,24,34); gHill = RGB565(12,18,26);
      } else {
        skyTop = RGB565(64,78,96); skyBot = RGB565(112,128,146);
        gCloud = RGB565(48,58,72); gCloudD = RGB565(36,44,56);
        gGround = RGB565(48,58,68); gHill = RGB565(36,44,54);
        gCity = RGB565(30,38,48);
        gFg = RGB565(234,242,250); gAcc = RGB565(132,192,238);
        gShadow = RGB565(26,34,46);
      }
      break;
    case WeatherKind::THUNDER:
      if (night) {
        skyTop = RGB565(8,12,24); skyBot = RGB565(22,30,48);
        gCloud = RGB565(36,42,58); gCloudD = RGB565(24,30,42);
      } else {
        skyTop = RGB565(42,50,64); skyBot = RGB565(78,88,104);
        gCloud = RGB565(38,44,56); gCloudD = RGB565(28,32,42);
        gGround = RGB565(36,44,52); gHill = RGB565(26,32,40);
        gCity = RGB565(22,28,36);
        gFg = RGB565(238,244,252); gAcc = RGB565(255,214,96);
        gShadow = RGB565(16,20,28);
      }
      break;
    case WeatherKind::SNOW:
      gRain = RGB565(244,248,255);
      if (night) {
        skyTop = RGB565(18,26,46); skyBot = RGB565(46,60,86);
        gCloud = RGB565(84,96,116); gCloudD = RGB565(64,76,96);
        gGround = RGB565(96,108,126); gHill = RGB565(68,80,98);
      } else {
        skyTop = RGB565(126,142,162); skyBot = RGB565(190,200,212);
        gCloud = RGB565(224,230,236); gCloudD = RGB565(198,208,218);
        gGround = RGB565(204,212,222); gHill = RGB565(156,168,182);
        gCity = RGB565(88,98,112);
        gFg = RGB565(26,36,50); gAcc = RGB565(56,96,144);
        gShadow = RGB565(170,180,192);
      }
      break;
    case WeatherKind::HAZE:
      if (night) {
        skyTop = RGB565(32,34,42); skyBot = RGB565(58,56,54);
        gCloud = RGB565(80,78,74); gCloudD = RGB565(64,62,60);
      } else {
        skyTop = RGB565(146,144,128); skyBot = RGB565(208,198,174);
        gCloud = RGB565(196,188,168); gCloudD = RGB565(172,164,146);
        gGround = RGB565(116,114,98); gHill = RGB565(94,92,80);
        gCity = RGB565(86,84,74);
        gFg = RGB565(34,36,42); gAcc = RGB565(120,86,44);
        gShadow = RGB565(178,170,150);
      }
      break;
  }

  // 右侧磨砂卡片统一采用深蓝半透明玻璃底，保证任何天色下对比度与一致性
  gCardTint   = night ? RGB565(14,24,46) : RGB565(12,26,48);
  gCardAlpha  = night ? 168 : 148;
  gCardBorder = night ? RGB565(76,108,154) : RGB565(118,162,208);
  gCardFg     = RGB565(244,248,255);
  gCardDim    = RGB565(172,196,222);
  gCardAcc    = RGB565(108,212,248);
  gTempCol    = RGB565(255,198,74);
}

// ---------- 云与粒子条带合批辅助 ----------
inline int cloudX(int baseX, int rx, int speed) {
  int span = SCENE_W + rx * 2;
  return ((baseX + driftStep * speed) % span) - rx;
}

inline void drawCloudS(LGFX_Sprite& g, int yoff, int x, int y, int rx, int ry, uint16_t c) {
  g.fillEllipse(x, y - yoff, rx, ry, c);
  g.fillEllipse(x - rx / 2, y - yoff - ry / 2, rx * 3 / 5, ry * 7 / 10, c);
  g.fillEllipse(x + rx / 2, y - yoff - ry / 3, rx / 2, ry * 2 / 3, c);
  g.fillRect(x - rx, y - yoff, rx * 2, ry / 2, c);
}

inline bool hasClouds() {
  return curWx != WeatherKind::CLEAR;
}

inline bool hasPrecip() {
  return curWx == WeatherKind::RAIN || curWx == WeatherKind::SNOW || curWx == WeatherKind::THUNDER;
}

inline bool isNightStars() {
  return curDay == DayPhase::NIGHT && (curWx == WeatherKind::CLEAR || curWx == WeatherKind::CLOUDY);
}

inline void drawDropsTo(LGFX_Sprite& g, int yoff) {
  if (!hasPrecip()) return;
  bool snow = (curWx == WeatherKind::SNOW);
  for (int i = 0; i < DROP_COUNT; i++) {
    const auto& d = drops[i];
    if (d.y + 8 < yoff || d.y > yoff + 40) continue;
    uint16_t col = d.layer ? gRain : lerp565(skyColor(d.y), gRain, 130);
    if (snow) {
      int yy = d.y - yoff;
      if (d.layer) {
        g.drawFastHLine(d.x - 1, yy, 3, col);
        g.drawFastVLine(d.x, yy - 1, 3, col);
      } else {
        g.fillRect(d.x, yy, 2, 2, col);
      }
    } else {
      int len = d.layer ? 7 : 5;
      int dx  = d.layer ? 2 : 1;
      g.drawLine(d.x, d.y - yoff, d.x - dx, d.y + len - yoff, col);
    }
  }
}

void drawSceneShapes(LGFX_Sprite& g, int yoff) {
  // 先画满屏底边（y=200..240）与山丘、城市，再严格裁剪到左侧 x<198 画天体与云
  g.setClipRect(0, 0, SCENE_W, 40);

  // 星星（仅晴朗/少云夜晚）
  if (isNightStars()) {
    for (int i = 0; i < 12; i++) {
      int sy = stars[i][1] - yoff;
      if (sy < -2 || sy >= 42) continue;
      uint16_t sc = (i % 3 == 0) ? RGB565(225,238,255) : ((i % 3 == 1) ? RGB565(170,196,240) : RGB565(110,136,184));
      g.fillRect(stars[i][0], sy, 2, 2, sc);
    }
  }

  // 天体（太阳光晕+动态短射线 / 弯月），置于 y=54 避开时钟与秒数字
  bool showSun = (curDay != DayPhase::NIGHT) && (curWx == WeatherKind::CLEAR || curWx == WeatherKind::CLOUDY);
  bool showMoon = (curDay == DayPhase::NIGHT) && (curWx == WeatherKind::CLEAR || curWx == WeatherKind::CLOUDY);
  if (showSun) {
    int sx = 172, sy = 54 - yoff;
    g.fillCircle(sx, sy, 18, lerp565(skyColor(54), gSun, 75));
    g.fillCircle(sx, sy, 14, lerp565(skyColor(54), gSun, 155));
    g.fillCircle(sx, sy, 10, gSun);
    // 随 driftStep 呼吸交替的 8 条短射线
    bool odd = (driftStep & 1);
    for (int a = 0; a < 8; a++) {
      float rad = (a * 45 + (odd ? 12 : 0)) * 0.017453f;
      int r1 = 13, r2 = (a % 2 == (odd ? 1 : 0)) ? 18 : 16;
      g.drawLine(sx + (int)(cosf(rad) * r1), sy + (int)(sinf(rad) * r1),
                 sx + (int)(cosf(rad) * r2), sy + (int)(sinf(rad) * r2), gSun);
    }
  } else if (showMoon) {
    int mx = 172, my = 54 - yoff;
    g.fillCircle(mx, my, 15, lerp565(skyColor(54), gSun, 45));
    g.fillCircle(mx, my, 12, gSun);
    g.fillCircle(mx + 5, my - 4, 10, skyColor(54));
  }

  // 山丘与城市（先于云雾下层）
  g.fillCircle(55, 216 - yoff, 48, gHill);
  g.fillCircle(150, 214 - yoff, 36, gHill);
  for (auto& b : buildings)
    g.fillRect(b[0], 200 - b[2] - yoff, b[1], b[2], gCity);

  // 夜晚或雷雨/阴雨暗天都点亮城市暖窗
  if (curDay == DayPhase::NIGHT || curDay == DayPhase::DUSK ||
      curWx == WeatherKind::RAIN || curWx == WeatherKind::THUNDER) {
    for (auto& b : buildings)
      for (int wy = 200 - b[2] + 5; wy < 196; wy += 8)
        for (int px = b[0] + 3; px < b[0] + b[1] - 3; px += 6)
          if ((px * 7 + wy * 13) % 5 < 2)
            g.fillRect(px, wy - yoff, 2, 3, gWin);
  }

  // 雾霾/薄雾：城市腰部的低空漂浮雾带
  if (curWx == WeatherKind::HAZE) {
    uint16_t mist1 = lerp565(skyBot, gCloud, 150);
    uint16_t mist2 = lerp565(skyBot, gCloudD, 120);
    int mx1 = cloudX(30, 50, 1);
    int mx2 = cloudX(120, 44, 2);
    g.fillRoundRect(mx1, 156 - yoff, 100, 7, 3, mist1);
    g.fillRoundRect(mx2, 174 - yoff, 88,  6, 3, mist2);
    g.fillRect(0, 188 - yoff, SCENE_W, 12, lerp565(gCity, gCloud, 90));
  }

  // 云层（严格在左侧 0..198 循环滑入滑出，y=78..104，底部不超 110）
  uint16_t cHi = (lightningFrames > 0) ? RGB565(220,230,255) : gCloud;
  uint16_t cLo = (lightningFrames > 0) ? RGB565(130,145,180) : gCloudD;
  switch (curWx) {
    case WeatherKind::CLEAR:
      break;
    case WeatherKind::CLOUDY:
      drawCloudS(g, yoff, cloudX(40,  26, 2), 92, 26, 10, cHi);
      drawCloudS(g, yoff, cloudX(132, 22, 1), 82, 22, 9,  cLo);
      break;
    case WeatherKind::OVERCAST:
      drawCloudS(g, yoff, cloudX(24,  32, 1), 82, 32, 12, cLo);
      drawCloudS(g, yoff, cloudX(108, 28, 2), 94, 28, 11, cHi);
      drawCloudS(g, yoff, cloudX(170, 24, 1), 76, 24, 10, cLo);
      break;
    case WeatherKind::RAIN:
    case WeatherKind::THUNDER:
      drawCloudS(g, yoff, cloudX(30,  34, 2), 82, 34, 12, cLo);
      drawCloudS(g, yoff, cloudX(120, 28, 3), 92, 28, 11, cHi);
      break;
    case WeatherKind::SNOW:
      drawCloudS(g, yoff, cloudX(36,  32, 1), 84, 32, 11, cHi);
      drawCloudS(g, yoff, cloudX(128, 26, 2), 94, 26, 10, cLo);
      break;
    case WeatherKind::HAZE:
      drawCloudS(g, yoff, cloudX(60,  30, 1), 88, 30, 10, cLo);
      break;
  }

  // 雷阵雨闪电（仅在触发帧绘制）
  if (curWx == WeatherKind::THUNDER && lightningFrames > 0) {
    uint16_t bolt = RGB565(255,248,176);
    g.drawLine(86, 100 - yoff, 76, 118 - yoff, bolt);
    g.drawLine(76, 118 - yoff, 85, 118 - yoff, bolt);
    g.drawLine(85, 118 - yoff, 71, 140 - yoff, bolt);
    g.drawLine(87, 100 - yoff, 77, 118 - yoff, bolt);
  }

  // 雨雪粒子在条带内同步合成，云飘动重绘时粒子不闪灭
  drawDropsTo(g, yoff);

  g.clearClipRect();

  // 地表（y>=200 全宽铺底，状态栏在 214..240）
  g.fillRect(0, 200 - yoff, 320, 40, gGround);
  g.fillRect(0, 200 - yoff, 320, 2, gHill);
}

// 核心条带渲染：maxY=240 全屏；maxY=200 仅刷场景动画区（保留底栏不动）
inline void renderBands(int maxY) {
  if (!bandOK) return;
  for (int y0 = 0; y0 < maxY; y0 += 40) {
    for (int i = 0; i < 40; i++) {
      int y = y0 + i;
      if (y >= 240) break;
      uint16_t sc = skyColor(y);
      if (lightningFrames > 0 && y < 200) sc = lerp565(sc, RGB565(180,196,230), 70);
      band.fillRect(0, i, 320, 1, sc);
    }
    drawSceneShapes(band, y0);
    drawFrostedCardBg(band, y0);
    drawBandText(band, y0);
    band.pushSprite(0, y0);
  }
}

void renderScene()     { renderBands(240); }
void renderAnimFrame() { renderBands(200); }

// 天气文本 + wx.code → WeatherKind
inline WeatherKind resolveWeatherKind() {
  if (!wx.hasData) return WeatherKind::CLOUDY;
  // 优先用数字现象码（心知天气标准 0..38）
  switch (wx.code) {
    case 0: case 1: case 2: case 3: return WeatherKind::CLEAR;
    case 4: case 5: case 6: case 7: case 8: return WeatherKind::CLOUDY;
    case 9: return WeatherKind::OVERCAST;
    case 11: case 12: return WeatherKind::THUNDER;
    case 10: case 13: case 14: case 15: case 16: case 17: case 18: case 19: case 20:
      return WeatherKind::RAIN;
    case 21: case 22: case 23: case 24: case 25:
      return WeatherKind::SNOW;
    case 26: case 27: case 28: case 29: case 30: case 31:
      return WeatherKind::HAZE;
    default: break;
  }
  if (strstr(wx.text, "雷")) return WeatherKind::THUNDER;
  if (strstr(wx.text, "雪")) return WeatherKind::SNOW;
  if (strstr(wx.text, "雨")) return WeatherKind::RAIN;
  if (strstr(wx.text, "雾") || strstr(wx.text, "霾") || strstr(wx.text, "沙") || strstr(wx.text, "尘"))
    return WeatherKind::HAZE;
  if (strstr(wx.text, "阴")) return WeatherKind::OVERCAST;
  if (strstr(wx.text, "云")) return WeatherKind::CLOUDY;
  if (strstr(wx.text, "晴")) return WeatherKind::CLEAR;
  return WeatherKind::CLOUDY;
}

inline Scene summaryScene(DayPhase dp, WeatherKind wk) {
  if (wk == WeatherKind::THUNDER) return SC_THUNDER;
  if (wk == WeatherKind::HAZE)    return SC_HAZE;
  if (wk == WeatherKind::SNOW)    return SC_SNOW;
  if (wk == WeatherKind::RAIN)    return SC_RAIN;
  if (dp == DayPhase::NIGHT)      return SC_NIGHT;
  if (wk == WeatherKind::OVERCAST) return SC_OVERCAST;
  if (wk == WeatherKind::CLOUDY)  return SC_CLOUDY;
  return SC_SUNNY;
}

inline int activeSceneId() {
  return (sceneOverride >= 0) ? sceneOverride : (int)curScene;
}

// 天气 + 昼夜联动更新
void updateScene(bool force) {
  if (net.portal) return;  // 配网引导独占主屏，退出时 uiDirty 会全量重绘
  DayPhase wantDay = DayPhase::DAY;
  struct tm t;
  if (net.timeValid && getLocalTime(&t, 0)) {
    if (t.tm_hour >= 19 || t.tm_hour < 6) wantDay = DayPhase::NIGHT;
    else if (t.tm_hour == 6)              wantDay = DayPhase::DAWN;
    else if (t.tm_hour == 18)             wantDay = DayPhase::DUSK;
  }
  WeatherKind wantWx = resolveWeatherKind();

  if (sceneOverride >= 0) {
    wantDay = DayPhase::DAY;
    switch (sceneOverride) {
      case SC_SUNNY:    wantWx = WeatherKind::CLEAR;    break;
      case SC_CLOUDY:   wantWx = WeatherKind::CLOUDY;   break;
      case SC_OVERCAST: wantWx = WeatherKind::OVERCAST; break;
      case SC_RAIN:     wantWx = WeatherKind::RAIN;     break;
      case SC_SNOW:     wantWx = WeatherKind::SNOW;     break;
      case SC_NIGHT:    wantDay = DayPhase::NIGHT; wantWx = WeatherKind::CLEAR; break;
      case SC_THUNDER:  wantDay = DayPhase::NIGHT; wantWx = WeatherKind::THUNDER; break;
      case SC_HAZE:     wantWx = WeatherKind::HAZE;     break;
    }
  }

  Scene wantSc = summaryScene(wantDay, wantWx);
  if (force || wantDay != curDay || wantWx != curWx || wantSc != curScene) {
    curDay = wantDay;
    curWx  = wantWx;
    curScene = wantSc;
    applyPalette();
    renderScene();
  }
}

void sceneInit() {
  bandOK = (band.createSprite(320, 40) != nullptr);
  applyPalette();
}

void precipInit() {
  for (int i = 0; i < DROP_COUNT; i++) {
    auto& d = drops[i];
    d.x = random(4, 192);
    d.y = random(110, 145);
    d.layer = i & 1;
    d.v = d.layer ? random(6, 9) : random(4, 6);
    d.splashTtl = 0;
  }
}

// 按斜线方向逐像素用 skyColor(py) 精确恢复渐变底色（只擦除 y>=110 纯净空域）
inline void eraseDrop(const Drop& d, bool snow) {
  if (snow) {
    int y0 = d.layer ? d.y - 1 : d.y;
    int y1 = d.layer ? d.y + 1 : d.y + 1;
    int x0 = d.layer ? d.x - 1 : d.x;
    int x1 = d.layer ? d.x + 1 : d.x + 1;
    for (int py = y0; py <= y1; py++) {
      if (py < 110 || py >= 200) continue;
      for (int px = x0; px <= x1; px++) {
        if (px >= 0 && px < SCENE_W && py < sceneSurfaceTopAt(px))
          tft.drawPixel(px, py, skyColor(py));
      }
    }
    return;
  }
  int len = d.layer ? 7 : 5;
  int dx  = d.layer ? 2 : 1;
  for (int s = 0; s <= len; s++) {
    int px = d.x - (dx * s) / len;
    int py = d.y + s;
    if (px >= 0 && px < SCENE_W && py >= 110 && py < sceneSurfaceTopAt(px))
      tft.drawPixel(px, py, skyColor(py));
  }
}

void precipTick() {
  if (!hasPrecip()) return;
  bool snow = (curWx == WeatherKind::SNOW);
  int len = snow ? 2 : 7;
  dropTick++;
  for (int i = 0; i < DROP_COUNT; i++) {
    auto& d = drops[i];
    if (d.splashTtl > 0) {
      d.splashTtl--;
      if (d.splashTtl == 0 && d.splashY >= 110 && d.splashY < sceneSurfaceTopAt(d.splashX)) {
        tft.drawPixel(d.splashX - 1, d.splashY, skyColor(d.splashY));
        tft.drawPixel(d.splashX + 1, d.splashY, skyColor(d.splashY));
      }
    }
    eraseDrop(d, snow);
    d.y += d.v;
    if (snow) {
      static const int8_t sway[8] = { -1, 0, 1, 1, 0, -1, 0, 1 };
      d.x += sway[(dropTick / 2 + i) & 7];
    } else {
      d.x -= (d.layer ? 1 : 0);
    }
    if (d.x < 4) d.x = 190;
    if (d.x > 192) d.x = 4;

    int limit = sceneSurfaceTopAt(d.x);
    int limitL = sceneSurfaceTopAt(d.x - 2);
    if (limitL < limit) limit = limitL;

    if (d.y + len >= limit) {
      if (!snow && d.layer && limit >= 114 && limit < 200) {
        d.splashX = d.x;
        d.splashY = limit - 1;
        d.splashTtl = 2;
        tft.drawPixel(d.splashX - 1, d.splashY, gRain);
        tft.drawPixel(d.splashX + 1, d.splashY, gRain);
      }
      d.x = random(6, 192);
      d.y = 110;
      d.v = snow ? (d.layer ? random(2, 4) : 2) : (d.layer ? random(6, 9) : random(4, 6));
    }
    uint16_t col = d.layer ? gRain : lerp565(skyColor(d.y), gRain, 130);
    if (snow) {
      if (d.layer) {
        tft.drawFastHLine(d.x - 1, d.y, 3, col);
        tft.drawFastVLine(d.x, d.y - 1, 3, col);
      } else {
        tft.fillRect(d.x, d.y, 2, 2, col);
      }
    } else {
      int slen = d.layer ? 7 : 5;
      int sdx  = d.layer ? 2 : 1;
      tft.drawLine(d.x, d.y, d.x - sdx, d.y + slen, col);
    }
  }
}

void starTwinkle() {
  if (!isNightStars()) return;
  static uint16_t tw = 0;
  tw++;
  for (int i = 0; i < 12; i++) {
    uint8_t phase = (tw + i * 5) % 9;
    uint16_t c = (phase < 2) ? RGB565(245,250,255)
               : (phase < 5) ? RGB565(170,198,242)
                             : RGB565(92,118,166);
    tft.fillRect(stars[i][0], stars[i][1], 2, 2, c);
  }
}

void thunderTick() {
  if (curWx != WeatherKind::THUNDER) {
    lightningFrames = 0;
    return;
  }
  uint32_t now = millis();
  if (lightningFrames > 0) {
    lightningFrames--;
    renderAnimFrame();
    if (lightningFrames == 0) nextLightningMs = now + random(4500, 9500);
    return;
  }
  if (!nextLightningMs) nextLightningMs = now + 3000;
  if ((int32_t)(now - nextLightningMs) >= 0) {
    lightningFrames = 2;
    renderAnimFrame();
  }
}
