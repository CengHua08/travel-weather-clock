#pragma once
// ============ 显示硬件层：双屏对象、背光、初始化 ============
// 大屏接线: SCLK=0 MOSI=1 CS=3 DC=4 RES=10 BLK=18 VCC=3V3
// I2C(板载OLED): SDA=5 SCL=6
#include <LovyanGFX.hpp>
#include "app_state.h"
#include "cn_draw.h"

// 大屏 2.4" ST7789 SPI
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

// 板载 OLED SSD1306 I2C
class LGFX_OLED : public lgfx::LGFX_Device {
  lgfx::Panel_SSD1306 _panel;
  lgfx::Bus_I2C _bus;
public:
  LGFX_OLED() {
    auto bc = _bus.config();
    bc.i2c_port = 0; bc.i2c_addr = 0x3C;
    // OLED I2C 400kHz：此前「反复黑白屏」实为 server.begin 时序死锁导致的重启循环（已修复），
    // 非频率问题——400kHz 实测稳定（40min 长跑 + 目视），勿再降频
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

extern LGFX tft;
extern LGFX_OLED oled;

// 自动调光：BH1750 有效时按环境光设亮度上限——全黑/微光(<5lx) 20%、暗(<20lx) 45%、
// 其余放开到手动值；传感器失败时退回时间近似（22:00-6:00 上限 40），功能不依赖传感器
inline uint8_t effectiveBright() {
  uint8_t v = cfg.bright;
  if (sen.bhOk && sen.lux >= 0) {
    uint8_t lim = sen.lux < 5 ? 20 : (sen.lux < 20 ? 45 : 100);
    if (lim < v) v = lim;
  } else {
    struct tm t;
    if (net.timeValid && getLocalTime(&t, 0) && (t.tm_hour >= 22 || t.tm_hour < 6))
      v = v < 40 ? v : 40;
  }
  return v;
}

inline void applyBrightness() {
  uint8_t duty = effectiveBright() * 255 / 100;   // Q2 低边驱动：duty 越大越亮
  ledcWrite(18, duty);
}

inline void initDisplay() {
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(0x1063);

  oled.init();
  oled.writeCommand(0xA1);   // 段重映射，纠正板载 OLED 左右镜像
  oled.clear();
  oled.setFont(&lgfx::fonts::Font2);
  oled.setCursor(0, 0);
  oled.print("TWEN51 booting...");
}
