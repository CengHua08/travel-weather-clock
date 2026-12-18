# 旅行天气时钟

基于 **天问 ESP32C3-Pro** 的桌面天气时钟：WiFi 联网获取真实天气，2.4 寸屏上的场景随**真实天气 + 昼夜**实时联动；手机浏览器可远程查看状态、换城市、调亮度、换 WiFi；板载 OLED 滚动显示 IP / RSSI / 运行时间 / 天气摘要；SHT30 + BH1750 提供室内温湿度与环境光。

> 本仓库只包含固件、构建与测试脚本；设计报告、PPT 等文档不在仓库内。

## 功能

- **WiFi 联网与配网**：凭据存 NVS；连不上自动开 AP 配网门户（Captive DNS）；换网时先验证再落盘，失败回退原网络；异步扫描锁定最强 BSSID，10s 快速重连 + 30s 全量扫描两级自愈。
- **实时天气**：心知天气 API，10 分钟刷新；高德 IP 定位自动识别城市；HTTPS 内置根证书校验（NTP 未同步前暂缓校验）。
- **天气场景联动**：晴 / 多云 / 阴 / 雨 / 雪 / 夜 / 雷雨 / 雾霾，由天气文本与时刻共同驱动，支持手动预览后恢复自动。
- **双屏状态**：ST7789 主屏（时钟、日期、天气、室内外对比）+ 板载 OLED 状态滚动条。
- **Web 控制页**：单页控制台 + 9 个 REST 接口，3 秒轮询设备状态。
- **环境感知**：SHT30 室内温湿度、BH1750 光照；光照低时自动降背光。

## 硬件

| 器件 | 说明 |
|---|---|
| 天问 twen51 ESP32C3-Pro | 主控，ESP32-C3，4MB Flash |
| 2.4" ST7789 240×320 SPI 屏（8 针） | 主显示，LovyanGFX 驱动 |
| 0.96" SSD1306 OLED（I2C 0x3C） | 板载状态屏 |
| SHT30（I2C 0x44） | 室内温湿度 |
| BH1750（I2C 0x23） | 环境光 |

### 接线

主屏 ST7789（SPI）：

| 屏幕 | ESP32C3-Pro |
|---|---|
| SCLK | GPIO0 |
| MOSI | GPIO1 |
| CS | GPIO3 |
| DC | GPIO4 |
| RST | GPIO10 |
| BLK | GPIO18 |
| VCC | 3V3 |
| GND | GND |

I2C 总线（板载 OLED、SHT30、BH1750 共用，400kHz）：

| 信号 | ESP32C3-Pro |
|---|---|
| SDA | GPIO5 |
| SCL | GPIO6 |

接线示意见 [`docs/figures/fig3_wiring.png`](docs/figures/fig3_wiring.png)。

## 软件结构

```
firmware/
├── weather_clock/          # 主工程（Arduino sketch）
│   ├── weather_clock.ino   # 对象定义、初始化与主循环调度
│   ├── app_state.h         # 共享状态结构与单写者约定
│   ├── config_store.h      # NVS 配置读写
│   ├── display_panel.h     # 双屏 LGFX 配置与初始化
│   ├── cn_draw.h           # 中文字模绘制
│   ├── scene_engine.h      # 场景调色板 / 底图 / 粒子
│   ├── display_ui.h        # 时钟、日期、面板、状态行
│   ├── net_service.h       # WiFi 状态机 + 天气/定位后台任务
│   ├── web_portal.h        # 控制页与 REST 路由
│   ├── sensor.h            # SHT30 / BH1750 采集与恢复
│   ├── root_ca.h           # TLS 根证书
│   └── secrets.example.h   # 凭据模板（复制为 secrets.h）
├── i2c_scan/               # I2C 总线诊断（OLED / SHT30 / BH1750）
└── screen_test/            # 屏幕点亮与颜色测试
scripts/
├── fetch_esp32_tools.py    # 板包工具链下载辅助
├── gen_font_cn16.py        # 16×16 中文字模生成
├── smoke_test.sh           # Bash 兼容入口
├── smoke_test.py           # 联网/天气/场景/定位接口冒烟测试
├── test_smoke.py           # 离线检查冒烟测试的配置恢复逻辑
└── soak_test.sh            # 长时间运行稳定性测试（heap/RSSI/uptime）
```

架构与流程见 [`docs/figures/fig1_flow.png`](docs/figures/fig1_flow.png)、[`docs/figures/fig2_block.png`](docs/figures/fig2_block.png)、[`docs/figures/fig4_software.png`](docs/figures/fig4_software.png)。

## 编译与烧录

依赖：

- Arduino-ESP32 core 3.x（`esp32:esp32`），本次也已用 4.0.0 编译通过
- [LovyanGFX](https://github.com/lovyan03/LovyanGFX)
- [ArduinoJson](https://arduinojson.org/)（7.x）

```bash
arduino-cli core install esp32:esp32
arduino-cli lib install "LovyanGFX" "ArduinoJson"

# 1) 配置凭据（secrets.h 已被 .gitignore 忽略）
cp firmware/weather_clock/secrets.example.h firmware/weather_clock/secrets.h
#    编辑 secrets.h，填入心知天气与高德 Web 服务 Key

# 2) 编译：必须选 Huge APP (3MB No OTA) 分区；build 路径用 ASCII，避免中文路径链接失败
arduino-cli compile \
  --fqbn esp32:esp32:esp32c3:PartitionScheme=huge_app \
  --build-path C:/build/wclock \
  firmware/weather_clock

# 3) 烧录（Windows 下串口形如 COM5）
arduino-cli upload -p COM5 \
  --fqbn esp32:esp32:esp32c3:PartitionScheme=huge_app \
  --input-dir C:/build/wclock \
  firmware/weather_clock
```

> 用 Arduino IDE 时：开发板选 ESP32C3 Dev Module，Partition Scheme 选 **Huge APP (3MB No OTA/1MB SPIFFS)**。

不填 `secrets.h` 也能编译运行，只是天气/定位接口会返回空数据。

## 首次使用

1. 上电后若没有已保存的 WiFi，屏幕会显示配网提示并开启热点 `WeatherClock-XXXX`（密码 `12345678`）。
2. 手机连接该热点，浏览器打开 <http://192.168.4.1>（Captive Portal 通常会自动弹出）。
3. 在"WiFi 配置"里扫描并选择热点、输入密码，点"连接并保存"。
4. 连接成功后设备重启网络栈，主屏开始显示时间与天气；同一局域网内可用设备 IP 访问控制页。

### 手机无法访问设备时换网

校园网、酒店网等可能隔离客户端或限制网段之间的访问。即使时钟显示 Wi-Fi 在线，手机也可能打不开控制页。

1. 等时钟完成启动后，长按板载 **BOOT** 键约 **2 秒**，看到主屏配网二维码后松手。请在设备已经启动时操作。
2. 手机扫码或手动加入屏幕显示的 `WeatherClock-XXXX` 热点，然后打开 <http://192.168.4.1>。
3. 扫描或手动填入新 Wi-Fi，点击“连接并保存”。手动开启的配网热点会保持可用，直到新网络连接成功或设备重启。进入配网时会断开原网络，已保存的凭据仍可用于重启后的连接。

如果热点启动失败，OLED 会提示重试。可以松开 BOOT 后重新长按。首次配网时设备会自动重试开启热点，之前已联网的设备会尝试恢复原网络。

固件兼容旧版已保存的 WiFi 配置。换网成功后，SSID 和密码作为一条 NVS 记录保存。`/api/status` 的 `wifiOp` 为 `ok` 时表示已连接并保存，`unsaved` 表示仅本次连接成功，重启后仍读取上次保存的配置。`locating` 表示定位请求尚未处理完毕。

控制页接口：

| 方法 | 路径 | 作用 |
|---|---|---|
| GET | `/api/status` | 设备/天气/传感器状态 |
| POST | `/api/city` | 修改天气城市 |
| POST | `/api/bright` | 背光亮度 0–100 |
| POST | `/api/wifi` | 切换 WiFi（先验证后保存） |
| GET | `/api/scan` | 扫描周边热点 |
| POST | `/api/locate` | 高德 IP 定位（60s 限流） |
| POST | `/api/scene` | 场景预览 / `auto` 恢复自动 |
| POST | `/api/portal` | 进入配网模式 |
| POST | `/api/reboot` | 重启 |

## 测试

冒烟测试使用 Python 3.8+ 标准库。请等待设备联网并首次成功获取天气，确保电脑能访问设备 IP。测试会临时切换场景、修改城市并调用定位，结束或收到中断信号时会尝试恢复原城市、显示名和场景，并核对设备返回的状态。测试期间请勿同时修改设置。设备断电或网络中断可能阻止恢复，请在重新联网后检查设置。

```bash
# 离线检查测试脚本，不访问设备
python -B scripts/test_smoke.py

# 实机测试，也可直接运行 python scripts/smoke_test.py 192.168.1.123
bash scripts/smoke_test.sh 192.168.1.123

# 长跑采样，输出 soak.csv
bash scripts/soak_test.sh 192.168.1.123
```

`firmware/i2c_scan/` 可烧录到板子上独立运行，用于确认 OLED / SHT30 / BH1750 三个地址是否在线。

## 说明

- 本项目在开发过程中使用了 AI 辅助编程（需求拆解、代码生成、评审与回归），所有上板行为均经实机验证。
- 仓库不包含任何 WiFi 密码或 API Key；运行时凭据只存在于设备 NVS 与本地 `secrets.h`。

## License

[MIT](LICENSE) © 2026 Mingwei Ceng
