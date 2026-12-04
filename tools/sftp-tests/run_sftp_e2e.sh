#!/bin/bash
# 起一个**私有** sshd（非 root、临时 host key / authorized_keys、随机端口），
# 跑 SFTP 端到端测试。不动系统 sshd，也不碰用户的 ~/.ssh：
#   - HOME / XDG_DATA_HOME 都指到临时目录，known_hosts、ssh config、续传账本
#     全落在那里；
#   - 测试结束 sshd 和临时目录一起清掉。
#
# 用法：
#   tools/build_against_app.sh tools/sftp-tests/sftp_e2e.cpp /tmp/sftp_e2e
#   tools/sftp-tests/run_sftp_e2e.sh
#
# 依赖：/usr/sbin/sshd、openssh-sftp-server、ssh-keygen、python3。
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
BIN=${BIN:-/tmp/sftp_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/build_against_app.sh tools/sftp-tests/sftp_e2e.cpp $BIN" >&2
    exit 2
fi

SSHD=/usr/sbin/sshd
SFTP_SERVER=/usr/lib/openssh/sftp-server
if [ ! -x "$SSHD" ]; then
    echo "没有 $SSHD ——这个测试需要一个能跑起来的 sshd（不需要 root）" >&2
    exit 2
fi
if [ ! -x "$SFTP_SERVER" ]; then
    echo "没有 $SFTP_SERVER ——缺 openssh-sftp-server" >&2
    exit 2
fi

WORK=$(mktemp -d /tmp/tatoterm-sftp-e2e.XXXXXX) || exit 1
cleanup() {
    if [ -f "$WORK/sshd.pid" ]; then
        kill "$(cat "$WORK/sshd.pid")" 2>/dev/null
    fi
    rm -rf "$WORK"
}
trap cleanup EXIT

# 让内核挑一个空闲端口，再交给 sshd。中间有极小的抢占窗口，真撞上会在这里
# 起不来并打印 sshd 日志，重跑一次即可。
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
mkdir -p "$WORK/remote" "$WORK/home/.ssh" "$WORK/data" "$WORK/config"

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

# 从这里开始隔离客户端环境。**必须在 sshd 起来之后**：sshd 的会话 HOME 来自
# passwd，不受影响；客户端这边则一根毛都写不到用户目录里。
export HOME="$WORK/home"
export XDG_DATA_HOME="$WORK/data"
export XDG_CONFIG_HOME="$WORK/config"
export QT_QPA_PLATFORM=offscreen

echo "二进制: $BIN ($(stat -c %y "$BIN" | cut -d. -f1), md5 $(md5sum "$BIN" | cut -c1-8))"
echo "测试 sshd: 127.0.0.1:$PORT（临时 HOME=$HOME）"

LOG="$WORK/test.log"
timeout 300 "$BIN" "$PORT" "$(id -un)" "$WORK/clientkey" "$WORK/remote" >"$LOG" 2>&1
RC=$?
echo "退出码=$RC 日志字节数=$(wc -c <"$LOG")"
cat "$LOG"
exit $RC
