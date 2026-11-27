# 生成 16x16 中文字模头文件（宋体 simsun.ttc，像素级对齐）
# 用法: python -I gen_font_cn16.py [额外字符 ...]
# 输出: firmware/weather_clock/font_cn16.h
# 覆盖: GB2312 一级常用字 3755 字（任何中国地名/常见汉字）+ 固定词表 + 命令行额外字符
# 表按 Unicode 码点升序排列，固件用二分查找（全部为 3 字节 UTF-8，字节序=码点序）
import sys, os
from PIL import Image, ImageFont, ImageDraw

FONT = "C:/Windows/Fonts/simsun.ttc"
OUT = os.path.join(os.path.dirname(__file__), "..", "firmware", "weather_clock", "font_cn16.h")

# P0 固定词表（星期/天气现象/温湿度/提示语/特殊符号，部分不在 GB2312 一级区）
# 注意：一级字区 B0-D7 不含二级字，"浏"（浏览）在二级区 0xE4AF，必须显式列出
DEFAULT_CHARS = (
    "星期一二三四五六日周"
    "晴多云阴雨雪雾霾冻冰雹雷阵沙尘暴浮扬强特大热带"
    "温湿室内更时本地"
    "新启动中未配置连接失败解析等待"
    "浏"
    "℃"
)

# GB2312 一级字库：区位 B0A1-D7F9，按拼音排列的 3755 个常用汉字
gb1 = []
for hi in range(0xB0, 0xD8):
    for lo in range(0xA1, 0xFF):
        try:
            gb1.append(bytes([hi, lo]).decode("gb2312"))
        except UnicodeDecodeError:
            pass

chars = []
for ch in DEFAULT_CHARS + "".join(gb1) + "".join(sys.argv[1:]):
    if ch not in chars:
        chars.append(ch)
chars.sort(key=ord)  # 码点升序 → 支持二分查找

font = ImageFont.truetype(FONT, 16)
glyphs = []
for ch in chars:
    img = Image.new("L", (16, 16), 0)
    d = ImageDraw.Draw(img)
    d.text((0, 0), ch, fill=255, font=font)
    px = img.load()
    bits = []
    for r in range(16):
        b0 = b1 = 0
        for c in range(8):
            if px[c, r] > 96: b0 |= 0x80 >> c
            if px[8 + c, r] > 96: b1 |= 0x80 >> c
        bits += [b0, b1]
    glyphs.append((ch, bits))

with open(OUT, "w", encoding="utf-8") as f:
    f.write("#pragma once\n")
    f.write("// 自动生成：scripts/gen_font_cn16.py（宋体16px 1bpp，行优先 MSB在前）—— 勿手改\n")
    f.write("// GB2312 一级常用字 + 固定词表，按 Unicode 码点升序排列（固件二分查找）\n")
    f.write(f"#define CN_GLYPH_COUNT {len(glyphs)}\n")
    f.write("struct CnGlyph { const char *utf8; uint8_t bits[32]; };\n")
    f.write("static const CnGlyph cnGlyphs[CN_GLYPH_COUNT] = {\n")
    for ch, bits in glyphs:
        body = ",".join(f"0x{b:02X}" for b in bits)
        f.write(f'  {{"{ch}",{{{body}}}}},\n')
    f.write("};\n")
print(f"生成 {len(glyphs)} 个字模（GB2312 一级 {len(gb1)} 字）-> {os.path.abspath(OUT)}")

# 调试：抽样打印几个字验证
for ch in ["星", "湘", "潭", "℃"]:
    if ch not in chars: continue
    bits = glyphs[chars.index(ch)][1]
    print(f"--- {ch} ---")
    for r in range(16):
        print("".join("#" if bits[r*2 + (c//8)] & (0x80 >> (c % 8)) else "." for c in range(16)))
