#!/usr/bin/env bash
# 稳定性长跑（批次 C）：每 60s 采样 /api/status 存 CSV。
# 达标判据：up 字段单调递增（无重启）、heap 无持续下滑、wxPhase 周期性 ok。
# 用法: bash scripts/soak_test.sh <设备IP> [时长秒=7200] [输出文件=soak.csv]
#   支持分片接力：多次调用传同一个输出文件即连续追加（会话工具单次上限 10 分钟时用 600 一片）。
set -u
BASE="${1:-10.239.70.99}"
DUR="${2:-7200}"
OUT="${3:-soak.csv}"
[ -f "$OUT" ] || echo "wall,up,heap_kb,wx_phase,rssi" > "$OUT"
START=$(date +%s)
while [ $(( $(date +%s) - START )) -lt "$DUR" ]; do
  S=$(curl -s --noproxy '*' --max-time 5 "http://$BASE/api/status")
  UP=$(echo "$S"     | grep -oE '"up":"[0-9:]+"'   | cut -d'"' -f4)
  HP=$(echo "$S"     | grep -oE '"heap":[0-9]+'    | cut -d: -f2)
  WP=$(echo "$S"     | grep -oE '"wxPhase":"[a-z]+"' | cut -d'"' -f4)
  RS=$(echo "$S"     | grep -oE '"rssi":-?[0-9]+'  | cut -d: -f2)
  echo "$(date +%H:%M:%S),${UP:-DOWN},${HP:-0},${WP:-?},${RS:-?}" | tee -a "$OUT"
  sleep 55
done
echo "本片结束：$OUT（累计 $(wc -l < "$OUT") 行）"
