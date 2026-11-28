#pragma once
// ============ 传感器层：SHT30 (0x44) 温湿度 + BH1750 (0x23) 光照 ============
// 与板载 OLED (0x3C) 共用 I2C：SDA=5 SCL=6，400kHz（实测三地址在 100k/400k 均稳定）。
//
// 顺序红线：sensorInit() 必须先于 oled.init()。Wire 先占住 I2C 端口，LovyanGFX 1.3
// 检测到 foreign bus 后走共享路径（逐事务保存/恢复寄存器）；两边只能交替、不能并发。
// 本文件的读取都在主循环里同步执行，OLED 绘制也在主循环，天然不并发。
//
// SHT30 属 SHT3x 系列，命令字与 SHT4x 完全不同（给 SHT30 发 0xFD/0x89 会读回
// 0x0000/0xFFFF 假数据、CRC 全错，还可能把芯片打进时钟拉伸状态拖死整条总线）：
//   0x30A2 软复位 | 0x3780 读序列号（6 字节两段 CRC）| 0x2400 单次测量高重复性（无时钟拉伸）
//   T = -45 + 175*S_T/65535 ; RH = 100*S_RH/65535
// 实测这块模块不支持周期模式 0x2236（写入后读不到数据），故用单次 0x2400：
// 命令与取数分两段，相隔 30ms，主循环零阻塞。
//
// BH1750：0x01 上电 | 0x10 连续高分辨率模式（约 120ms 一次）| 读 2 字节 / 1.2 = lux
#include <Wire.h>
#include "app_state.h"

static const uint8_t SEN_SHT = 0x44, SEN_BH = 0x23;
static const int     SEN_SDA = 5, SEN_SCL = 6;

// Sensirion CRC-8: poly 0x31, init 0xFF
static uint8_t senCrc8(const uint8_t* d, int n) {
  uint8_t crc = 0xFF;
  for (int i = 0; i < n; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

// 返回 endTransmission 码：0=成功 2=地址无应答 3=数据错 4=其他（总线被拉死等）
// 只有 >=4 才算"总线级"故障；2/3 只是器件不在或接触不良，不该触发总线解锁
static bool senBusStuck = false;
static uint8_t shtWriteCode(uint8_t c1, uint8_t c2) {
  Wire.beginTransmission(SEN_SHT);
  Wire.write(c1);
  Wire.write(c2);
  uint8_t e = Wire.endTransmission();
  if (e >= 4) senBusStuck = true;     // 超时/其他错误：总线可疑
  else if (e == 0) senBusStuck = false;
  return e;
}
static bool shtWrite(uint8_t c1, uint8_t c2) { return shtWriteCode(c1, c2) == 0; }

// 读 6 字节（T,CRC,RH,CRC），两段 CRC 均须正确
static bool shtReadWords(uint16_t* st, uint16_t* sr) {
  if (Wire.requestFrom((uint8_t)SEN_SHT, (uint8_t)6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  if (senCrc8(b, 2) != b[2] || senCrc8(b + 3, 2) != b[5]) return false;
  *st = ((uint16_t)b[0] << 8) | b[1];
  *sr = ((uint16_t)b[3] << 8) | b[4];
  return true;
}

// 通信自检：读序列号（与测量命令无关，最能反映接触/供电问题）
static bool shtProbe() {
  uint8_t e = shtWriteCode(0x37, 0x80);
  delay(5);
  int n = Wire.requestFrom((uint8_t)SEN_SHT, (uint8_t)6);
  if (e != 0 || n != 6) {
    Serial.printf("[传感器] SHT30 自检失败 wr=%d n=%d\n", e, n);
    return false;
  }
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  bool ok = senCrc8(b, 2) == b[2] && senCrc8(b + 3, 2) == b[5];
  uint32_t sn = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[3] << 8) | b[4];
  Serial.printf("[传感器] SHT30 自检 %s SN=0x%08lX crc=%s raw=%02X %02X %02X %02X %02X %02X\n",
                ok ? "OK" : "FAIL", (unsigned long)sn, ok ? "ok" : "BAD",
                b[0], b[1], b[2], b[3], b[4], b[5]);
  return ok;
}

static bool shtStart() {
  if (!shtWrite(0x30, 0xA2)) return false;   // 软复位
  delay(10);
  if (shtProbe()) return true;
  // 可能停留在周期测量模式（上一版固件/掉电残留）：先 BREAK 退出，再复位重试
  shtWrite(0x30, 0x93);
  delay(5);
  shtWrite(0x30, 0xA2);
  delay(15);
  return shtProbe();
}

static bool bhStart() {
  Wire.beginTransmission(SEN_BH);
  Wire.write(0x01);                          // 上电
  if (Wire.endTransmission() != 0) return false;
  delay(10);
  Wire.beginTransmission(SEN_BH);
  Wire.write(0x10);                          // 连续高分辨率
  return Wire.endTransmission() == 0;
}

// 器件把 SCL 拉低不放时整条总线（含 OLED）会超时：释放 SDA，SCL 打 9 个脉冲，
// 补一个 STOP，再重开 Wire 并重初始化两个传感器
static void sensorBusRecover() {
  Wire.end();
  pinMode(SEN_SDA, INPUT_PULLUP);
  pinMode(SEN_SCL, INPUT_PULLUP);
  delayMicroseconds(50);
  for (int i = 0; i < 9; i++) {
    pinMode(SEN_SCL, OUTPUT); digitalWrite(SEN_SCL, LOW);  delayMicroseconds(5);
    pinMode(SEN_SCL, INPUT_PULLUP);                        delayMicroseconds(5);
  }
  pinMode(SEN_SDA, OUTPUT); digitalWrite(SEN_SDA, LOW);    delayMicroseconds(5);
  digitalWrite(SEN_SDA, HIGH);                             delayMicroseconds(5);
  pinMode(SEN_SDA, INPUT_PULLUP);
  Wire.begin(SEN_SDA, SEN_SCL);
  Wire.setClock(400000);
  Wire.setTimeOut(20);
  delay(2);
  Serial.printf("[传感器] 总线解锁后 SDA=%d SCL=%d\n", digitalRead(SEN_SDA), digitalRead(SEN_SCL));
  shtStart();
  bhStart();
}

inline void sensorInit() {
  Wire.begin(SEN_SDA, SEN_SCL);      // 必须先于 oled.init()
  Wire.setClock(400000);
  Wire.setTimeOut(20);

  bool s = shtStart();
  bool b = bhStart();
  delay(180);                        // BH1750 首次转换
  Serial.printf("[传感器] 初始化 SHT30=%s BH1750=%s\n", s ? "OK" : "FAIL", b ? "OK" : "FAIL");
}

// 主循环每次调用（约 50ms 粒度），内部自己控节奏，零阻塞
inline void sensorTick() {
  static uint32_t shtLastCmdMs = 0, shtCmdMs = 0, bhLastMs = 0;
  static bool     shtPending = false;
  static uint32_t shtRetryMs = 0, bhRetryMs = 0, lastRecoverMs = 0;
  uint32_t now = millis();

  // —— SHT30 单次测量两段式：1Hz 发命令，30ms 后取数 ——
  if (!shtPending) {
    if (now - shtLastCmdMs >= 1000) {
      shtLastCmdMs = now;
      uint8_t e = shtWriteCode(0x24, 0x00);        // 单次，高重复性，无时钟拉伸
      if (e == 0) {
        shtPending = true;
        shtCmdMs = now;
      } else {
        sen.shtOk = false;
        // 重初始化 10s 退避：器件没接时每秒 reset+probe 会白占 15ms 主循环
        if (++sen.shtErr >= 3 && now - shtRetryMs >= 10000) {
          sen.shtErr = 0; shtRetryMs = now;
          Serial.printf("[传感器] SHT30 命令失败(%d)，重初始化\n", e);
          shtStart();
        }
      }
    }
  } else if (now - shtCmdMs >= 30) {
    shtPending = false;
    uint16_t st = 0, sr = 0;
    if (shtReadWords(&st, &sr)) {
      sen.tempC = -45.0f + 175.0f * st / 65535.0f;
      sen.rh    = 100.0f * sr / 65535.0f;
      if (sen.rh < 0) sen.rh = 0;
      if (sen.rh > 100) sen.rh = 100;
      sen.shtOk = true;
      sen.shtErr = 0;
      sen.lastOkMs = now;
    } else {
      sen.shtOk = false;
      if (++sen.shtErr >= 3 && now - shtRetryMs >= 10000) {
        sen.shtErr = 0; shtRetryMs = now;
        Serial.println("[传感器] SHT30 读数失败，重初始化");
        shtStart();
      }
    }
  }

  // —— BH1750 连续模式：250ms 采一次（高分辨率本身约 120ms 才更新一次）——
  // 旧版每 50ms 读一次，且把"没采到"算进全失败，是 150ms 抖屏的一半原因
  if (now - bhLastMs >= 250) {
    bhLastMs = now;
    if (Wire.requestFrom((uint8_t)SEN_BH, (uint8_t)2) == 2) {
      uint16_t raw = ((uint16_t)Wire.read() << 8) | Wire.read();
      sen.lux = raw / 1.2f;
      sen.bhOk = true;
      sen.bhErr = 0;
      sen.lastOkMs = now;
      senBusStuck = false;
    } else {
      sen.bhOk = false;
      if (++sen.bhErr >= 3 && now - bhRetryMs >= 10000) {
        sen.bhErr = 0; bhRetryMs = now;
        Serial.println("[传感器] BH1750 连续失败，重新初始化");
        bhStart();
      }
    }
  }

  // 两个都失败 → 只有"总线级错误"才解锁：传感器没接/接触不良是地址无应答(NACK)，
  // 每 150ms 就 Wire.end()+重开一次会把板载 OLED 一起拖进闪屏，纯属自伤
  static uint8_t both = 0;
  if (!shtPending && !sen.shtOk && !sen.bhOk) {
    if (++both >= 3) {
      both = 0;
      if (senBusStuck && (lastRecoverMs == 0 || now - lastRecoverMs >= 30000)) {
        lastRecoverMs = now;   // 首次立即解锁，之后 30s 冷却（避免反复重绘）
        senBusStuck = false;
        Serial.println("[传感器] 总线级错误，执行 I2C 解锁");
        sensorBusRecover();
        uiDirty = true;
      }
    }
  } else {
    both = 0;
  }

  // 调试快照（每 5s 一行，确认融合后三器件共存时读数正常）
  static uint32_t lastDbg = 0;
  if (now - lastDbg >= 5000) {
    lastDbg = now;
    Serial.printf("[传感器] T=%.2fC RH=%.1f%% lux=%.1f sht=%d bh=%d err=%d/%d\n",
                  sen.tempC, sen.rh, sen.lux, sen.shtOk, sen.bhOk, sen.shtErr, sen.bhErr);
  }
}