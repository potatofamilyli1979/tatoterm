#!/bin/bash
# 私有 sshd + 私有 ssh-agent，验证 SshWorker 的 agent 转发。
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
BIN=${BIN:-/tmp/agent_forwarding_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/build_against_app.sh tools/ssh-agent-tests/agent_forwarding.cpp $BIN" >&2
    exit 2
fi
SSHD=/usr/sbin/sshd
[ -x "$SSHD" ] || { echo "没有 $SSHD" >&2; exit 2; }

WORK=$(mktemp -d /tmp/tatoterm-agent-fwd.XXXXXX) || exit 1
cleanup() {
    [ -f "$WORK/sshd.pid" ] && kill "$(cat "$WORK/sshd.pid")" 2>/dev/null
    [ -n "${AGENT_PID:-}" ] && kill "$AGENT_PID" 2>/dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT

PORT=$(python3 - <<'PY'
import socket
s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1]); s.close()
PY
) || exit 1

ssh-keygen -q -t ed25519 -f "$WORK/hostkey" -N ''
ssh-keygen -q -t ed25519 -f "$WORK/clientkey" -N ''
cp "$WORK/clientkey.pub" "$WORK/authorized_keys"
chmod 600 "$WORK/authorized_keys"
mkdir -p "$WORK/home/.ssh" "$WORK/data" "$WORK/config"
: > "$WORK/known_hosts"

cat >"$WORK/sshd_config" <<EOF
Port $PORT
ListenAddress 127.0.0.1
HostKey $WORK/hostkey
AuthorizedKeysFile $WORK/authorized_keys
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
AllowAgentForwarding yes
StrictModes no
UsePAM no
PidFile $WORK/sshd.pid
LogLevel VERBOSE

EOF
"$SSHD" -f "$WORK/sshd_config" -E "$WORK/sshd.log" || { cat "$WORK/sshd.log" >&2; exit 2; }

AGENT_SOCK="$WORK/agent.sock"
eval "$(ssh-agent -a "$AGENT_SOCK" -s)" >/dev/null
AGENT_PID=$SSH_AGENT_PID
SSH_AUTH_SOCK="$AGENT_SOCK" ssh-add "$WORK/clientkey" >/dev/null 2>&1 || { echo "ssh-add 失败" >&2; exit 2; }

READY=0
for _ in $(seq 1 100); do
    if ssh -i "$WORK/clientkey" -p "$PORT" -o BatchMode=yes -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR "$(id -un)@127.0.0.1" true 2>/dev/null; then
        READY=1; break
    fi
    sleep 0.1
done
[ "$READY" = 1 ] || { echo "sshd 没就绪" >&2; cat "$WORK/sshd.log" >&2; exit 2; }

export HOME="$WORK/home" XDG_DATA_HOME="$WORK/data" XDG_CONFIG_HOME="$WORK/config"
export SSH_AUTH_SOCK="$AGENT_SOCK" QT_QPA_PLATFORM=offscreen
"$BIN" "$PORT" "$(id -un)" "$WORK/clientkey" "$WORK/known_hosts"
