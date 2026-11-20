//  天气时钟 —— 2.4" ST7789 240x320 点屏测试
// 板卡: 天问 twen51 ESP32C3-Pro v1.0 (Arduino 板型选 ESP32C3 Dev Module)
// 接线: SCLK=GPIO0  MOSI=GPIO1  CS=GPIO3  DC=GPIO4  RES=GPIO10  BLK=GPIO18
//       VCC=3V3(绝不接5V/VBUS)  GND=GND

#include <LovyanGFX.hpp>

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_SPI _bus;

public:
  LGFX() {
    { // SPI 总线配置
      auto cfg = _bus.config();
      cfg.spi_host    = SPI2_HOST;   // C3 用户可用只有 SPI2
      cfg.spi_mode    = 0;
      cfg.freq_write  = 40000000;    // 先 40MHz 稳定，之后可试 80MHz
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.pin_sclk    = 0;
      cfg.pin_mosi    = 1;
      cfg.pin_miso    = -1;          // 8针屏无 MISO
      cfg.pin_dc      = 4;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    { // 面板配置
      auto cfg = _panel.config();
      cfg.pin_cs           = 3;
      cfg.pin_rst          = 10;
      cfg.pin_busy         = -1;
      cfg.panel_width      = 240;
      cfg.panel_height     = 320;
      cfg.memory_width     = 240;
      cfg.memory_height    = 320;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = false;
      cfg.invert           = false;  // 黑白颠倒就改 true
      cfg.rgb_order        = false;  // 红蓝互换就改 true
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = false;
      _panel.config(cfg);
    }
    setPanel(&_panel);
  }
};

// 板载 0.96" OLED（SDA=5 / SCL=6, 地址 0x3C，免接线）
class LGFX_OLED : public lgfx::LGFX_Device {
  lgfx::Panel_SSD1306 _panel;
  lgfx::Bus_I2C _bus;

public:
  LGFX_OLED() {
    auto cfg = _bus.config();
    cfg.i2c_port   = 0;
    cfg.i2c_addr   = 0x3C;
    cfg.freq_write = 100000;   // 400kHz 边缘失联，降速求稳
    cfg.freq_read  = 100000;
    cfg.pin_sda    = 5;
    cfg.pin_scl    = 6;
    _bus.config(cfg);
    _panel.setBus(&_bus);

    auto pcfg = _panel.config();
    pcfg.panel_width  = 128;
    pcfg.panel_height = 64;
    _panel.config(pcfg);
    setPanel(&_panel);
  }
};

LGFX tft;
LGFX_OLED oled;

void setup() {
  Serial.begin(115200);

  // 板载 OLED：验证 I2C 通路 + 板子本身是活的
  bool ok = oled.init();
  Serial.printf("OLED init: %s\n", ok ? "OK" : "FAIL");
  oled.writeCommand(0xA1);   // 段重映射：纠正板载 OLED 左右镜像
  oled.clear();
  oled.setTextColor(TFT_WHITE, TFT_BLACK);
  oled.setCursor(0, 0);
  oled.println("TWEN51 OLED OK");
  oled.println("SDA=5 SCL=6");
  oled.println("0x3C @400kHz");

  pinMode(18, OUTPUT);       // BLK 背光（模块上 Q2/S8050 低边驱动）
  digitalWrite(18, HIGH);    // 高=亮；若背光不亮改 LOW

  tft.init();
  tft.setRotation(1);        // 转 320x240 横屏
  tft.fillScreen(TFT_BLACK);

  // 6 色条：验证颜色顺序是否正确
  const uint16_t cols[6] = {TFT_BLACK, TFT_RED, TFT_GREEN, TFT_BLUE, TFT_YELLOW, TFT_WHITE};
  for (int i = 0; i < 6; i++) {
    tft.fillRect(i * 40, 0, 40, 60, cols[i]);
  }

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(10, 80);
  tft.println("ST7789 2.4in OK");
  tft.printf("Rotation1: %dx%d\n", tft.width(), tft.height());

  Serial.println("screen test running");
}

void loop() {
  // 大屏边框闪烁：确认持续刷新稳定
  static uint8_t s = 0;
  tft.drawRect(0, 0, tft.width(), tft.height(),
               (s++ >> 3) & 1 ? TFT_GREEN : TFT_BLACK);

  // OLED 轮播运行秒数：确认 I2C 持续刷新没问题
  oled.setCursor(0, 48);
  oled.printf("uptime %3lus", millis() / 1000);
  delay(100);
}
