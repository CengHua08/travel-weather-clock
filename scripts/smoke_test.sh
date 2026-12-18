#!/usr/bin/env bash
# 保留原有 Bash 入口。用 Python 标准库处理 UTF-8、JSON、超时与清理。
set -eu
if command -v python3 >/dev/null && python3 -I -c 'import sys; sys.exit(sys.version_info < (3, 8))' 2>/dev/null; then
  exec python3 -I "$(dirname "$0")/smoke_test.py" "$@"
fi
exec python -I "$(dirname "$0")/smoke_test.py" "$@"
