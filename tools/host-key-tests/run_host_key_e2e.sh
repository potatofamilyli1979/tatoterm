#!/bin/bash
# 主机指纹变化 e2e：先起 sshd A 并记录指纹，再用 host key B 在同一端口起
# sshd，known_hosts 仍是 A，验证 SshWorker 报 Changed + 旧/新指纹。
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
BIN=${BIN:-/tmp/host_key_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/build_against_app.sh tools/host-key-tests/host_key_e2e.cpp $BIN" >&2
    exit 2
fi
SSHD=/usr/sbin/sshd
[ -x "$SSHD" ] || { echo "缺少 sshd" >&2; exit 2; }
WORK=$(mktemp -d /tmp/tatoterm-host-key-e2e.XXXXXX) || exit 1
SSHD_PID=
cleanup() {
    if [ -n "$SSHD_PID" ]; then kill "$SSHD_PID" 2>/dev/null; fi
    rm -rf "$WORK"
}
trap cleanup EXIT
PORT=$(python3 - <<'PY'
import socket
s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()
PY
) || exit 1
ssh-keygen -q -t ed25519 -f "$WORK/hostkey1" -N ''
ssh-keygen -q -t ed25519 -f "$WORK/hostkey2" -N ''
ssh-keygen -q -t ed25519 -f "$WORK/clientkey" -N ''
cp "$WORK/clientkey.pub" "$WORK/authorized_keys"
chmod 600 "$WORK/authorized_keys"
mkdir -p "$WORK/home/.ssh" "$WORK/data" "$WORK/config"
cat >"$WORK/sshd_config" <<CONF
Port $PORT
ListenAddress 127.0.0.1
HostKey $WORK/hostkey_use
AuthorizedKeysFile $WORK/authorized_keys
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
StrictModes no
UsePAM no
PidFile $WORK/sshd.pid
LogLevel VERBOSE
CONF
start_sshd() {
    cp "$1" "$WORK/hostkey_use"
    "$SSHD" -f "$WORK/sshd_config" -E "$WORK/sshd.log" || { cat "$WORK/sshd.log" >&2; exit 2; }
    SSHD_PID=$(cat "$WORK/sshd.pid")
    for _ in $(seq 1 100); do
        if ssh -i "$WORK/clientkey" -p "$PORT" -o BatchMode=yes -o StrictHostKeyChecking=no \
            -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$(id -un)@127.0.0.1" true 2>/dev/null; then
            return 0
        fi
        sleep 0.1
    done
    cat "$WORK/sshd.log" >&2
    return 1
}
start_sshd "$WORK/hostkey1" || exit 2
ssh-keyscan -p "$PORT" -t ed25519 127.0.0.1 >"$WORK/known_hosts" 2>/dev/null || exit 2
echo "已记录 host key A: $(ssh-keygen -lf "$WORK/hostkey1")"
kill "$SSHD_PID" 2>/dev/null
wait "$SSHD_PID" 2>/dev/null
SSHD_PID=
sleep 0.3
start_sshd "$WORK/hostkey2" || exit 2
echo "sshd 已换成 host key B: $(ssh-keygen -lf "$WORK/hostkey2")"
export HOME="$WORK/home"
export XDG_DATA_HOME="$WORK/data"
export XDG_CONFIG_HOME="$WORK/config"
export QT_QPA_PLATFORM=offscreen
LOG="$WORK/test.log"
timeout 60 "$BIN" "$PORT" "$(id -un)" "$WORK/clientkey" "$WORK/known_hosts" >"$LOG" 2>&1
RC=$?
echo "退出码=$RC 日志字节数=$(wc -c <"$LOG")"
cat "$LOG"
exit $RC
