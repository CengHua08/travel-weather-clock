// I2C 总线诊断 —— 三器件共总线：板载 OLED 0x3C + BH1750 0x23 + SHT30 0x44
// SDA=5 SCL=6。刷入后打开串口监视器 115200，把输出发回来。
// 含：①空闲电平/互短检测 ②总线解锁（9 个 SCL 脉冲）③100k/400k 双速率扫描
//     ④SHT30 状态/序列号/测量 全部带 CRC 校验（SHT3x 命令集，勿用 SHT4x 的 0xFD/0x89）
#include <Wire.h>

static const uint8_t ADDR_OLED = 0x3C, ADDR_BH = 0x23, ADDR_SHT = 0x44;

// Sensirion CRC-8: poly 0x31, init 0xFF（SHT3x/SHT4x 通用）
static uint8_t crc8(const uint8_t* d, int n) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

static bool probe(uint8_t a) {
  Wire.beginTransmission(a);
  return Wire.endTransmission() == 0;
}
static uint8_t wr(uint8_t a, uint8_t v) {
  Wire.beginTransmission(a);
  Wire.write(v);
  return Wire.endTransmission();
}
static uint8_t wr2(uint8_t a, uint8_t c1, uint8_t c2) {
  Wire.beginTransmission(a);
  Wire.write(c1);
  Wire.write(c2);
  return Wire.endTransmission();
}

// 电气连续性：空闲必须双高；拉低一条线时另一条必须仍为高，否则两线互短
static void lineDiag() {
  pinMode(5, INPUT_PULLUP); pinMode(6, INPUT_PULLUP);
  delay(2);
  int idleSda = digitalRead(5), idleScl = digitalRead(6);

  pinMode(5, OUTPUT); digitalWrite(5, LOW); delay(2);
  int sclWhileSdaLow = digitalRead(6);
  pinMode(5, INPUT_PULLUP); delay(2);

  pinMode(6, OUTPUT); digitalWrite(6, LOW); delay(2);
  int sdaWhileSclLow = digitalRead(5);
  pinMode(6, INPUT_PULLUP); delay(2);

  Serial.printf("[LINE] idle SDA=%d SCL=%d  (both must be 1)\n", idleSda, idleScl);
  Serial.printf("[LINE] SDA low -> SCL=%d ; SCL low -> SDA=%d  (both must be 1 = no short)\n",
                sclWhileSdaLow, sdaWhileSclLow);
}

// 传感器（尤其 SHT3x 时钟拉伸被打断时）可能把 SCL 拉低不放，导致整条总线超时。
// 释放 SDA，给 SCL 打 9 个脉冲，再补一个 STOP 条件即可解锁。
static void i2cRecover() {
  pinMode(5, INPUT_PULLUP); pinMode(6, INPUT_PULLUP);
  delay(2);
  for (int i = 0; i < 9; i++) {
    pinMode(6, OUTPUT); digitalWrite(6, LOW); delayMicroseconds(5);
    pinMode(6, INPUT_PULLUP); delayMicroseconds(5);
  }
  pinMode(5, OUTPUT); digitalWrite(5, LOW); delayMicroseconds(5);
  digitalWrite(5, HIGH); delayMicroseconds(5);
  pinMode(5, INPUT_PULLUP);
  delay(2);
  Serial.printf("[LINE] bus recovery done, idle SDA=%d SCL=%d\n", digitalRead(5), digitalRead(6));
}

static void scanBus() {
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    if (probe(a)) {
      const char* tag = a == ADDR_OLED ? "OLED" : a == ADDR_BH ? "BH1750" : a == ADDR_SHT ? "SHT30" : "?";
      Serial.printf("  ACK @ 0x%02X (%s)\n", a, tag);
      found++;
    }
  }
  Serial.printf("== 扫描完成, %d 个设备 ==\n", found);
}

// ---------- SHT30 / SHT3x 系列 ----------
// 0x30A2 软复位 | 0xF32D 读状态 | 0x3780 读序列号 | 0x2400 单次高重复性(无时钟拉伸)
static bool shtReadWords(uint8_t c1, uint8_t c2, uint8_t waitMs, uint16_t* w1, uint16_t* w2, bool* crcOk) {
  if (wr2(ADDR_SHT, c1, c2) != 0) return false;
  delay(waitMs);
  if (Wire.requestFrom((uint8_t)ADDR_SHT, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  *crcOk = crc8(b, 2) == b[2] && crc8(b + 3, 2) == b[5];
  *w1 = ((uint16_t)b[0] << 8) | b[1];
  *w2 = ((uint16_t)b[3] << 8) | b[4];
  return true;
}

static bool shtMeasure(float* tc, float* rh, bool* crcOk) {
  uint16_t st = 0, sr = 0;
  if (!shtReadWords(0x24, 0x00, 20, &st, &sr, crcOk)) return false;   // 无拉伸，max 15ms
  *tc = -45.0f + 175.0f * st / 65535.0f;
  *rh = 100.0f * sr / 65535.0f;                                        // SHT3x 公式
  return true;
}

// ---------- BH1750 ----------
static bool bhStart() {
  if (wr(ADDR_BH, 0x01) != 0) return false;   // power on
  delay(10);
  return wr(ADDR_BH, 0x10) == 0;              // 连续高分辨率模式
}
static bool bhLux(float* lux) {
  if (Wire.requestFrom((uint8_t)ADDR_BH, (uint8_t)2) != 2) return false;
  uint16_t raw = ((uint16_t)Wire.read() << 8) | Wire.read();
  *lux = raw / 1.2f;
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n== I2C diag: SDA=5 SCL=6, OLED 0x3C / BH1750 0x23 / SHT30 0x44 ==");

  lineDiag();
  i2cRecover();          // 清掉上次调试可能残留的 SCL 拉死
  Wire.begin(5, 6);

  Wire.setClock(100000);
  Serial.println("-- 100kHz --");
  scanBus();

  Wire.setClock(400000);
  Serial.println("-- 400kHz --");
  scanBus();

  // --- SHT30 身份与数据校验 ---
  wr2(ADDR_SHT, 0x30, 0xA2);   // 软复位
  delay(10);
  uint16_t w1 = 0, w2 = 0; bool ck = false;
  // 状态寄存器只回 3 字节（MSB, LSB, CRC），与 6 字节的序列号/测量不同
  if (wr2(ADDR_SHT, 0xF3, 0x2D) == 0) {
    delay(2);
    if (Wire.requestFrom((uint8_t)ADDR_SHT, (uint8_t)3) == 3) {
      uint8_t b[3];
      for (int i = 0; i < 3; i++) b[i] = Wire.read();
      Serial.printf("[SHT30] status=0x%02X%02X crc=%s (bit4=reset detected after 0x30A2 is normal)\n",
                    b[0], b[1], crc8(b, 2) == b[2] ? "ok" : "BAD");
    } else Serial.println("[SHT30] status read FAIL");
  } else Serial.println("[SHT30] status cmd FAIL");
  if (shtReadWords(0x37, 0x80, 2, &w1, &w2, &ck))
    Serial.printf("[SHT30] serial=0x%04X%04X crc=%s (all-0/all-F or BAD => bad contact)\n", w1, w2, ck ? "ok" : "BAD");
  else
    Serial.println("[SHT30] serial read FAIL");

  float tc = 0, rh = 0;
  bool mOk = shtMeasure(&tc, &rh, &ck);
  Serial.printf("[SHT30] measure %s T=%.2fC RH=%.2f%% crc=%s\n", mOk ? "ok " : "FAIL", tc, rh, ck ? "ok" : "BAD");

  Serial.printf("[BH1750] power-on+cont-H: %s\n", bhStart() ? "ok" : "FAIL");
  delay(180);

  // --- 板载 OLED 写读测试 ---
  Wire.beginTransmission(ADDR_OLED);
  Wire.write(0x00);
  Wire.write(0xAF);
  Serial.printf("0x3C 写 0xAF: %d (0=成功,2=地址无应答,4=其他错)\n", Wire.endTransmission());
  uint8_t v = 0;
  Wire.beginTransmission(ADDR_OLED);
  Wire.write(0x03);
  Wire.endTransmission(false);
  int n = Wire.requestFrom((uint8_t)ADDR_OLED, (uint8_t)1);
  if (n == 1 && Wire.available()) v = Wire.read();
  Serial.printf("0x3C 读: %d 字节, 值=0x%02X\n", n, v);
}

void loop() {
  static uint32_t t = 0;
  static uint32_t shtErr = 0, bhErr = 0, dead = 0;
  if (millis() - t < 2000) return;
  t = millis();

  int a3c = probe(ADDR_OLED) ? 1 : 0;
  int a23 = probe(ADDR_BH) ? 1 : 0;
  int a44 = probe(ADDR_SHT) ? 1 : 0;

  // 全死 = 总线被拉死，自动解锁一次并重扫
  if (!a3c && !a23 && !a44) {
    dead++;
    Serial.println("[WARN] all devices gone -> bus recovery");
    i2cRecover();
    Wire.begin(5, 6);
    Wire.setClock(400000);
    scanBus();
    a3c = probe(ADDR_OLED) ? 1 : 0;
    a23 = probe(ADDR_BH) ? 1 : 0;
    a44 = probe(ADDR_SHT) ? 1 : 0;
  }

  float tc = 0, rh = 0, lux = -1;
  bool crcOk = false;
  bool shtOk = shtMeasure(&tc, &rh, &crcOk);
  bool bhOk = bhLux(&lux);
  if (!shtOk || !crcOk) shtErr++;
  if (!bhOk) bhErr++;

  Serial.printf("t=%3lus | 3C=%d 23=%d 44=%d | SHT30 %s T=%.2fC RH=%.2f%% crc=%s | BH1750 %s lux=%.1f | err(sht=%lu bh=%lu dead=%lu)\n",
                (unsigned long)(millis() / 1000), a3c, a23, a44,
                shtOk ? "ok  " : "FAIL", tc, rh, crcOk ? "ok" : "BAD",
                bhOk ? "ok  " : "FAIL", lux,
                (unsigned long)shtErr, (unsigned long)bhErr, (unsigned long)dead);
}