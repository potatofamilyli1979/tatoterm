#!/bin/bash
# 多主机批量执行的端到端测试：起一个私有 sshd（测试里 3 个目标都指向它，
# 只是名字不同），隔离 HOME/XDG 并把 host key 预先写进 known_hosts。
#
# 用法：
#   tools/build_against_app.sh tools/batch-tests/batch_e2e.cpp /tmp/batch_e2e
#   tools/batch-tests/run_batch_e2e.sh
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
BIN=${BIN:-/tmp/batch_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/build_against_app.sh tools/batch-tests/batch_e2e.cpp $BIN" >&2
    exit 2
fi
SSHD=/usr/sbin/sshd
SFTP_SERVER=/usr/lib/openssh/sftp-server
if [ ! -x "$SSHD" ] || [ ! -x "$SFTP_SERVER" ]; then
    echo "缺少 sshd / openssh-sftp-server" >&2
    exit 2
fi

WORK=$(mktemp -d /tmp/tatoterm-batch-e2e.XXXXXX) || exit 1
cleanup() {
    if [ -f "$WORK/sshd.pid" ]; then kill "$(cat "$WORK/sshd.pid")" 2>/dev/null; fi
    rm -rf "$WORK"
}
trap cleanup EXIT

PORT=$(python3 - <<'PY'
import socket
s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()
PY
) || exit 1

ssh-keygen -q -t ed25519 -f "$WORK/hostkey" -N ''
ssh-keygen -q -t ed25519 -f "$WORK/clientkey" -N ''
cp "$WORK/clientkey.pub" "$WORK/authorized_keys"
chmod 600 "$WORK/authorized_keys"
mkdir -p "$WORK/home/.ssh" "$WORK/data" "$WORK/config"

cat >"$WORK/sshd_config" <<CONF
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
LogLevel VERBOSE
CONF

"$SSHD" -f "$WORK/sshd_config" -E "$WORK/sshd.log" || { cat "$WORK/sshd.log" >&2; exit 2; }
READY=0
for _ in $(seq 1 100); do
    if ssh -i "$WORK/clientkey" -p "$PORT" -o BatchMode=yes -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$(id -un)@127.0.0.1" true 2>/dev/null; then
        READY=1; break
    fi
    sleep 0.1
done
if [ "$READY" != 1 ]; then cat "$WORK/sshd.log" >&2; exit 2; fi

export HOME="$WORK/home"
export XDG_DATA_HOME="$WORK/data"
export XDG_CONFIG_HOME="$WORK/config"
export QT_QPA_PLATFORM=offscreen
ssh-keyscan -p "$PORT" -t ed25519 127.0.0.1 >"$HOME/.ssh/known_hosts" 2>/dev/null || exit 2

echo "二进制: $BIN ($(stat -c %y "$BIN" | cut -d. -f1), md5 $(md5sum "$BIN" | cut -c1-8))"
echo "测试 sshd: 127.0.0.1:$PORT（临时 HOME=$HOME）"
LOG="$WORK/test.log"
timeout 120 "$BIN" "$PORT" "$(id -un)" "$WORK/clientkey" >"$LOG" 2>&1
RC=$?
echo "退出码=$RC 日志字节数=$(wc -c <"$LOG")"
cat "$LOG"
exit $RC
