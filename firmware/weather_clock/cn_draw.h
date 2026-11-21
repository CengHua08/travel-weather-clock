#pragma once
// ============ 中文文本绘制（ASCII+字模混合，通用绘制目标）============
// 字模表按码点升序排列（全 3 字节 UTF-8，字节序=码点序），二分查找
#include <LovyanGFX.hpp>
#include "font_cn16.h"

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

// 不透明背景版（整字块覆盖，用于状态屏/纯色底）
inline int16_t drawCNText(lgfx::LGFX_Device& g, int16_t x, int16_t y,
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
inline int16_t drawCNTextT(lgfx::LGFX_Device& g, int16_t x, int16_t y,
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
