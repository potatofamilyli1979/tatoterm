#!/bin/bash
# 端口转发规则持久化（P1-1）的端到端测试：起一个私有 sshd，隔离 HOME /
# XDG，把 host key 预先写进 known_hosts（SshSession 走的是真实的主机指纹
# 校验，不会弹确认框），然后跑 tunnel_e2e。
#
# 用法：
#   tools/build_against_app.sh tools/tunnel-tests/tunnel_e2e.cpp /tmp/tunnel_e2e
#   tools/tunnel-tests/run_tunnel_e2e.sh
#
# 依赖：/usr/sbin/sshd、/usr/lib/openssh/sftp-server、ssh-keygen、
# ssh-keyscan、python3。
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
BIN=${BIN:-/tmp/tunnel_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/build_against_app.sh tools/tunnel-tests/tunnel_e2e.cpp $BIN" >&2
    exit 2
fi

SSHD=/usr/sbin/sshd
SFTP_SERVER=/usr/lib/openssh/sftp-server
if [ ! -x "$SSHD" ] || [ ! -x "$SFTP_SERVER" ]; then
    echo "缺少 sshd / openssh-sftp-server" >&2
    exit 2
fi

WORK=$(mktemp -d /tmp/tatoterm-tunnel-e2e.XXXXXX) || exit 1
cleanup() {
    if [ -f "$WORK/sshd.pid" ]; then
        kill "$(cat "$WORK/sshd.pid")" 2>/dev/null
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

PORT=$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
) || exit 1

ssh-keygen -q -t ed25519 -f "$WORK/hostkey" -N ''
ssh-keygen -q -t ed25519 -f "$WORK/clientkey" -N ''
cp "$WORK/clientkey.pub" "$WORK/authorized_keys"
chmod 600 "$WORK/authorized_keys"
mkdir -p "$WORK/home/.ssh" "$WORK/data" "$WORK/config"

cat >"$WORK/sshd_config" <<EOF
Port $PORT
ListenAddress 127.0.0.1
HostKey $WORK/hostkey
AuthorizedKeysFile $WORK/authorized_keys
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
StrictModes no
UsePAM no
PidFile $WORK/sshd.pid
Subsystem sftp $SFTP_SERVER
AllowTcpForwarding yes
GatewayPorts no
LogLevel VERBOSE
EOF

"$SSHD" -f "$WORK/sshd_config" -E "$WORK/sshd.log" || {
    echo "sshd 起不来：" >&2
    cat "$WORK/sshd.log" >&2
    exit 2
}

READY=0
for _ in $(seq 1 100); do
    if ssh -i "$WORK/clientkey" -p "$PORT" -o BatchMode=yes -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$(id -un)@127.0.0.1" true 2>/dev/null; then
        READY=1
        break
    fi
    sleep 0.1
done
if [ "$READY" != 1 ]; then
    echo "sshd 没在 10 秒内就绪：" >&2
    cat "$WORK/sshd.log" >&2
    exit 2
fi

# 客户端环境隔离。known_hosts 要预先写好：SshSession 的指纹确认是阻塞式
# 弹窗，测试里没人点，未记录的主机会直接把测试挂死。
export HOME="$WORK/home"
export XDG_DATA_HOME="$WORK/data"
export XDG_CONFIG_HOME="$WORK/config"
export QT_QPA_PLATFORM=offscreen
ssh-keyscan -p "$PORT" -t ed25519 127.0.0.1 >"$HOME/.ssh/known_hosts" 2>/dev/null || {
    echo "ssh-keyscan 失败" >&2
    exit 2
}

echo "二进制: $BIN ($(stat -c %y "$BIN" | cut -d. -f1), md5 $(md5sum "$BIN" | cut -c1-8))"
echo "测试 sshd: 127.0.0.1:$PORT（临时 HOME=$HOME）"

LOG="$WORK/test.log"
timeout 120 "$BIN" "$PORT" "$(id -un)" "$WORK/clientkey" >"$LOG" 2>&1
RC=$?
echo "退出码=$RC 日志字节数=$(wc -c <"$LOG")"
cat "$LOG"
APP_LOG=$(find "$WORK/data" -name tatoterm.log 2>/dev/null | head -1)
if [ -n "$APP_LOG" ]; then
    echo "--- 应用日志"
    tail -60 "$APP_LOG"
fi
exit $RC
