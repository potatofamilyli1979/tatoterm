#!/bin/bash
# 跑"界面全链路"那个端到端测试。
#
# 它必须**两个进程**：这个项目里"我是谁"有一处是进程级全局的
# （TeamStore::currentUserEmail()），一个进程同时演主人和协助方会让那个全局值被
# 覆盖，于是"邀请对话框里列出来的成员"就错了（实测撞上：主人那边列出来的是主人
# 自己）。真实部署里一个进程就是一个人，这里也照这个来。
#
# 用法：run_dialogs.sh <serverUrl> <teamId> <ownerEmail> <helperEmail> <password>
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO"
export QT_QPA_PLATFORM=offscreen
BIN=${BIN:-/tmp/dialogs_e2e}
if [ ! -x "$BIN" ]; then
    echo "找不到 $BIN ——先跑 tools/assist-tests/build_against_app.sh tools/assist-tests/dialogs_e2e.cpp $BIN" >&2
    exit 2
fi

# **协助方必须先起来并连上通知口**：邀请只推给此刻在线的通知口，对方不在线时
# 服务端只是把它落到消息中心（拉取式兜底，见设计 §13），推送本身不会补发。第一版
# 脚本先跑主人再起协助方，结果邀请推进了空气里——测试自己撞上了那条设计取舍。
"$BIN" helper "$@" > /tmp/dialogs_helper.log 2>&1 &
HELPER_PID=$!
for _ in $(seq 1 120); do
    grep -q "团队数据同步完成" /tmp/dialogs_helper.log 2>/dev/null && break
    sleep 0.5
done
sleep 2 # 团队同步完不等于通知口已经 join 进组，留一点余量（它是在登录后立刻连的）

"$BIN" owner "$@" > /tmp/dialogs_owner.log 2>&1
OWNER_RC=$?
wait "$HELPER_PID"
HELPER_RC=$?

echo "===== 主人端（退出码 $OWNER_RC）====="
cat /tmp/dialogs_owner.log
echo "===== 协助方端（退出码 $HELPER_RC）====="
cat /tmp/dialogs_helper.log
[ "$OWNER_RC" = 0 ] && [ "$HELPER_RC" = 0 ]
