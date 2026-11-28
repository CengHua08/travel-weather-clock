#pragma once
// ============ 中文文本绘制（ASCII+字模混合，通用绘制目标）============
// 字模表按码点升序排列（全 3 字节 UTF-8，字节序=码点序），二分查找
#include <LovyanGFX.hpp>
#include "font_cn16.h"

// UTF-8 首字节 → 该字符字节长度（续字节/非法首字节按 1 处理，避免整串错位）
inline int utf8Len(uint8_t c) {
  if (c >= 0xF0) return 4;      // 4 字节（生僻字/Emoji）：无字模，按缺字画框
  if (c >= 0xE0) return 3;      // 汉字（本项目字库范围）
  if (c >= 0xC0) return 2;
  return 1;
}

// 码点数（一个 4 字节字符计 1）：网页按"字"校验长度，不能按字节数（汉字 3 字节）
inline int utf8Chars(const char* s) {
  int n = 0;
  while (s && *s) {
    int l = utf8Len((uint8_t)*s);
    for (int i = 0; i < l && *s; i++) s++;   // 按 \0 停步：尾部半个多字节字符不再越界
    n++;
  }
  return n;
}

// 按码点截断：最多保留 maxChars 个完整字符，写入 out（容量 outSz，含结尾 0）
inline void utf8Trunc(char* out, size_t outSz, const char* s, int maxChars) {
  if (outSz == 0) return;
  size_t w = 0;
  int n = 0;
  while (s && *s && n < maxChars) {
    int l = utf8Len((uint8_t)*s);
    if (w + (size_t)l >= outSz) break;          // 留结尾 0 的位置
    for (int i = 0; i < l && *s; i++) out[w++] = *s++;
    n++;
  }
  out[w] = 0;
}

// 混排行宽估算：ASCII 用当前字体 textWidth（与绘制推进一致），汉字按 16px。
// 用于给固定宽度的窄面板（128px OLED / 106px 右面板）裁字，避免温度被挤出屏
inline int cnTextWidth(lgfx::LovyanGFX& g, const char* s) {
  int w = 0;
  g.setFont(&lgfx::fonts::Font2);
  while (*s) {
    uint8_t c = (uint8_t)*s;
    if (c < 0x80) { char t[2] = { (char)c, 0 }; w += g.textWidth(t); s++; }
    else { int l = utf8Len(c); for (int i = 0; i < l && *s; i++) s++; w += 16; }
  }
  return w;
}

inline const CnGlyph* findGlyph(const char* utf8) {
  int lo = 0, hi = CN_GLYPH_COUNT - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    int c = strcmp(cnGlyphs[mid].utf8, utf8);
    if (c == 0) return &cnGlyphs[mid];
    if (c < 0) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

// 单字 16x16 字模绘制复用 helper（opaque=true 为不透明块覆盖，false 为透明键跳点）
inline void drawGlyph16(lgfx::LovyanGFX& g, int16_t x, int16_t y,
                        const CnGlyph* gl, uint16_t fg, uint16_t bgOrKey, bool opaque) {
  static uint16_t buf[256];
  if (!gl) {
    g.drawRect(x, y, 16, 16, fg);
    return;
  }
  for (int i = 0; i < 256; i++) {
    bool on = gl->bits[(i >> 4) * 2 + ((i & 15) >> 3)] & (0x80 >> (i & 7));
    buf[i] = on ? fg : bgOrKey;
  }
  if (opaque) g.pushImage(x, y, 16, 16, buf);
  else        g.pushImage(x, y, 16, 16, buf, bgOrKey);
}

#define CN_T_MAGIC 0x0000

// 统一实现：opaque=true 使用 bg；opaque=false 跳过透明键并可选绘制 1px 暗影
inline int16_t drawCNTextImpl(lgfx::LovyanGFX& g, int16_t x, int16_t y,
                              const char* s, uint16_t fg, uint16_t bg, bool opaque,
                              int maxChars, bool shadow, uint16_t shadowCol) {
  if (!s) return x;
  // 透明键与前景/暗影冲突时自动错开，防止字形隐身
  const uint16_t key = (fg == CN_T_MAGIC) ? (uint16_t)0x0001 : (uint16_t)CN_T_MAGIC;
  const uint16_t skey = (shadowCol == CN_T_MAGIC) ? (uint16_t)0x0001 : (uint16_t)CN_T_MAGIC;
  g.setFont(&lgfx::fonts::Font2);
  int n = 0;
  while (*s && (maxChars <= 0 || n < maxChars)) {
    uint8_t c = (uint8_t)*s;
    if (c < 0x80) {
      char t[2] = { (char)c, 0 };
      if (opaque) {
        g.setTextColor(fg, bg);
        g.setCursor(x, y);
        g.print(t);
      } else {
        if (shadow) {
          g.setTextColor(shadowCol);
          g.setCursor(x + 1, y + 1);
          g.print(t);
        }
        g.setTextColor(fg);
        g.setCursor(x, y);
        g.print(t);
      }
      x += g.textWidth(t);
      s++;
      n++;
      continue;
    }
    int len = utf8Len(c);
    char ch[5]; int got = 0;
    for (int i = 0; i < len && *s; i++) { ch[i] = *s++; got++; }
    if (got < len) break;
    ch[len] = 0;
    const CnGlyph* gl = findGlyph(ch);
    if (!opaque && shadow) {
      drawGlyph16(g, x + 1, y + 1, gl, shadowCol, skey, false);
    }
    drawGlyph16(g, x, y, gl, fg, opaque ? bg : key, opaque);
    x += 16;
    n++;
  }
  return x;
}

// 不透明背景版（整字块覆盖，用于状态屏/纯色底）
inline int16_t drawCNText(lgfx::LovyanGFX& g, int16_t x, int16_t y,
                          const char* s, uint16_t fg, uint16_t bg, int maxChars = 0) {
  return drawCNTextImpl(g, x, y, s, fg, bg, true, maxChars, false, 0);
}

// 透明背景版：只画字形，可选 1px 暗影（叠加在动态场景上用）
inline int16_t drawCNTextT(lgfx::LovyanGFX& g, int16_t x, int16_t y,
                           const char* s, uint16_t fg, int maxChars = 0,
                           bool shadow = false, uint16_t shadowCol = 0) {
  return drawCNTextImpl(g, x, y, s, fg, 0, false, maxChars, shadow, shadowCol);
}
