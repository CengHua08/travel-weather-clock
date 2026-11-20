// I2C 总线诊断 —— 判断板载 OLED (0x3C, SDA=5/SCL=6) 电气状态
// 刷入后打开串口监视器 115200，把输出发回来
#include <Wire.h>

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("== I2C diag: SDA=5 SCL=6 @100kHz ==");
  Wire.begin(5, 6);
  Wire.setClock(100000);

  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  ACK @ 0x%02X\n", a);
      found++;
    }
  }
  Serial.printf("== 扫描完成, %d 个设备 ==\n", found);

  // 手动向 0x3C 发 SSD1306 "显示开" 命令（AF）
  Wire.beginTransmission(0x3C);
  Wire.write(0x00);
  Wire.write(0xAF);
  Serial.printf("0x3C 写 0xAF: %d (0=成功,2=地址无应答,4=数据错)\n", Wire.endTransmission());

  // 读测试（LovyanGFX 初始化会先读一次）
  uint8_t v = 0;
  Wire.beginTransmission(0x3C);
  Wire.write(0x03);
  Wire.endTransmission(false);
  int n = Wire.requestFrom((uint8_t)0x3C, (uint8_t)1);
  if (n == 1 && Wire.available()) v = Wire.read();
  Serial.printf("0x3C 读: %d 字节, 值=0x%02X\n", n, v);
}

void loop() {
  // 每 2 秒探测一次 0x3C 应答，方便观察是否间歇性失联
  static uint32_t t = 0;
  if (millis() - t > 2000) {
    t = millis();
    Wire.beginTransmission(0x3C);
    Serial.printf("0x3C 应答: %d (0=在,2=不在)\n", Wire.endTransmission());
  }
}
