#!/usr/bin/env bash
# 冒烟测试：对运行中的天气时钟做联网流程断言（批次 C / 上板验证工具）
# 用法: bash scripts/smoke_test.sh <设备IP>
#   STA 模式传局域网 IP（串口日志 "WiFi: OK IP=" 打印的那个）；
#   配网模式传 192.168.4.1。PC 需与设备同网段，建议加 --noproxy 绕过代理。
set -u
BASE="${1:-192.168.4.1}"
pass=0; fail=0

ck() { # ck <描述> <期望子串(ERE)> <实际输出>
  if echo "$3" | grep -qE "$2"; then echo "PASS  $1"; pass=$((pass+1));
  else echo "FAIL  $1 | got: $(echo "$3" | head -c 300)"; fail=$((fail+1)); fi
}
ck_not() { # ck_not <描述> <不应出现的子串> <实际输出>
  if echo "$3" | grep -q "$2"; then echo "FAIL  $1 | got: $(echo "$3" | head -c 300)"; fail=$((fail+1));
  else echo "PASS  $1"; pass=$((pass+1)); fi
}
# 中文 body 必须用百分号编码：Windows 下 curl argv 中文会被转成 GBK 直发（已踩坑），
# 百分号编码经 WebServer urlDecode 后还原为 UTF-8，与手机浏览器行为一致
get()  { curl -s --noproxy '*' --max-time 6 "http://$BASE$1"; }
post() { curl -s --noproxy '*' --max-time 8 -X POST "http://$BASE$1" -d "$2"; }

echo "== 1. 状态页可达与在线状态 =="
S=$(get /api/status)
ck "status 返回 JSON"        '^\{"'            "$S"
ck "wifiPhase=online"        '"wifiPhase":"online"'    "$S"
ck "城市字段存在"            '"city":"'        "$S"

echo "== 2. 天气已拉取（证书校验+NTP 门控链路） =="
ck "wxPhase=ok（首次拉取成功）" '"wxPhase":"ok"' "$S"
ck_not "temp 非 -99 占位"       '"temp":-99'      "$S"

echo "== 3. 场景预览 =="
R=$(post /api/scene "v=3");           ck "切到雨(3)"        '"ok":1' "$R"
R=$(post /api/scene "v=5");           ck "切到夜(5)"        '"ok":1' "$R"
R=$(post /api/scene "v=9");           ck "非法值被拒 400"   '"ok":0' "$R"
R=$(post /api/scene "v=auto");        ck "恢复自动联动"     '"ok":1' "$R"

echo "== 4. 城市变更（cfgVer 过期丢弃链路） =="
R=$(post /api/city "city=%E5%8C%97%E4%BA%AC");  ck "改城市(北京)被受理"  '"ok":1' "$R"
sleep 12                              # 等天气任务按新城市拉取（证书+NTP 已就绪）
S=$(get /api/status)
ck "status 反映新城市"                $'"city":"\xe5\x8c\x97\xe4\xba\xac"' "$S"
ck "新城市天气拉取成功（UTF-8 链路）"  '"wxPhase":"ok"'     "$S"
R=$(post /api/city "city=%E6%B9%98%E6%BD%AD");  ck "改回湘潭"            '"ok":1' "$R"
sleep 12

echo "== 5. 定位限流（60s 窗口内第二次必被拒） =="
R=$(post /api/locate "");             ck "首次定位受理"     '"ok":1' "$R"
R=$(post /api/locate "");             ck "60s 内第二次被限流" '"ok":0' "$R"

echo ""
echo "结果: PASS=$pass FAIL=$fail"
[ "$fail" -eq 0 ] && echo "冒烟测试全部通过" || echo "存在失败项，检查串口日志"
exit "$fail"
