#!/bin/bash
# 跑一次终端共享端到端测试。单独写成脚本，是为了让"我用的到底是哪个二进制、
# 在哪个环境里跑"这两件事不再靠调用方一串 &&/cd/重定向去拼。
#
# 用法：run_e2e.sh <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>
# 先把测试编出来：build_against_app.sh tools/assist-tests/share_e2e.cpp /tmp/share_e2e
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
export QT_QPA_PLATFORM=offscreen
BIN=${BIN:-/tmp/share_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/assist-tests/build_against_app.sh tools/assist-tests/share_e2e.cpp $BIN" >&2
    exit 2
fi
echo "二进制: $BIN ($(stat -c %y "$BIN" | cut -d. -f1), md5 $(md5sum "$BIN" | cut -c1-8))"
echo "cwd: $(pwd)"
echo "系统代理环境变量: ${http_proxy:-<未设置>} ${https_proxy:-<未设置>}"
rm -f /tmp/share_e2e.log
timeout 240 "$BIN" "$@" > /tmp/share_e2e.log 2>&1
echo "退出码=$? 日志字节数=$(wc -c < /tmp/share_e2e.log)"
cat /tmp/share_e2e.log