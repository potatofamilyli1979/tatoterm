# 远程协助的验证脚手架

这里的东西**不参与打包**，是 `docs/REMOTE_ASSIST.md` 那套功能（尤其是终端共享）
的验证用代码。放在仓库里而不是 /tmp，是因为它们确实抓到过东西（见下），下次改
这块代码时值得原样再跑一遍。

## 四个测试

### 1. `snapshot_test.cpp` —— 快照往返（不需要服务端）

`TermWidget::snapshotAnsi()` 是"协助方中途加入时能看到主人那一屏"的唯一来源，
而且是一坨手写的 ANSI 拼装：行尾多写一个换行会滚屏、宽字符第二格重复写会出乱码、
带背景色的空格被裁掉会丢整条状态栏、光标位置差一格下一步两边就错开——**这些错
都不会崩**，只会让协助方看到一屏"差不多但就是对不上"的东西。

测试做法：A 里喂进一段画面 → 导出快照 → 喂给 B → 断言两边 `debugScreenText()`
逐行相同（外加颜色标记、光标定位的定点断言）。覆盖：普通文本、颜色/粗体、中文
宽字符、背景色空格、满屏滚屏、备用屏幕、重连补屏（清掉旧画面）、光标位置（裸 LF
保留列位置 / CR LF 回到行首）。

```bash
tools/build_against_app.sh tools/assist-tests/snapshot_test.cpp /tmp/snapshot_test
QT_QPA_PLATFORM=offscreen /tmp/snapshot_test
```

### 2. `share_e2e.cpp` —— 终端共享端到端（需要服务端 + 两个账号）

主人侧 `AssistHost` + 协助方 `AssistViewerSession`，中间是**真实的** Django/ASGI
服务端、真实 REST（登录、邀请、接受、改权限/控制权、结束）与真实 WebSocket。
两个客户端在同一个进程里，但彼此之间**只有网络这一条路**，没有任何进程内捷径。

```bash
# 1) 起服务端（dev 设置，ASGI 才带 WebSocket）——在 tatoterm-server 仓库根目录
./.venv/bin/python manage.py runserver 127.0.0.1:8811 --settings=config.settings.dev --noreload &

# 2) 准备固定装置：两个用户 + 一个团队 + 双方偏好，末尾打印 JSON
#    （脚本在服务端仓库：tatoterm-server/scripts/assist_e2e_setup.py）
./.venv/bin/python manage.py shell --settings=config.settings.dev < scripts/assist_e2e_setup.py

# 3) 跑（参数用上一步打印出来的 team/邮箱，密码固定是 e2e-assist-2026）
tools/build_against_app.sh tools/assist-tests/share_e2e.cpp /tmp/share_e2e
tools/assist-tests/run_e2e.sh http://127.0.0.1:8811 <teamId> e2e-owner@tatoterm.test e2e-helper@tatoterm.test e2e-assist-2026
```

**请用 `run_e2e.sh` 跑**，不要自己拼 `cd ... && QT_QPA_PLATFORM=... > log`：这个
测试的失败信息全在标准输出里，而它一开始的失败现象是"连接被拒绝"这种看不出原因
的一句话，脚本会把实际连的地址、跑到第几步、完整日志一起打出来。

覆盖的断言（25 条）：
1. 两端登录（真 REST）
2. 主人在自己终端里先打一行标记 —— **此时还没有协助方**
3. 邀请 / 接受
4. 两端数据口都连上（服务端 `both_online`）
5. 协助方屏幕上出现上面那行标记（**快照补屏生效**）
6. 两端网格一致 + 屏幕文本逐行一致
7. 主人打字 → 协助方看得到
8. 移交控制权 → 协助方状态变、**主人本地输入被锁**、被锁期间主人敲键进不了自己
   的 shell
9. 协助方打字 → 真的进主人的 shell 执行，结果回流，两端屏幕最终仍然一致
10. 收回控制权 → 主人本地输入恢复、协助方敲键进不去、状态栏给出说明
11. 降级只读 → 控制权同时收回主人、状态栏显示"只读"
12. 协助方离开 → 主人收到结束、本地输入解锁

### 3. `notify_e2e.cpp` —— 邀请推送（需要服务端 + 两个账号）

账号级通知口（`/ws/notify/`）+ REST 兜底：JWT 认证、主人发起邀请后协助方**秒收到**
推送、同一条邀请在 `/requests/incoming/` 里也在（WS 掉线时的兜底）。UI 上整套
"发起/接受"都压在它上面，而它以前**从没被跑过**——第一次跑就抓到一个真 bug（见下表）。

```bash
tools/build_against_app.sh tools/assist-tests/notify_e2e.cpp /tmp/notify_e2e
BIN=/tmp/notify_e2e tools/assist-tests/run_e2e.sh <同样的五个参数>
```

### 4. `dialogs_e2e.cpp` —— 界面全链路（**两个进程**，需要服务端 + 两个账号）

真的建出 `AssistInviteDialog` 与 `AssistIncomingDialog`、真的点按钮：团队数据同步 →
选团队/成员/权限 → 点"发送邀请" → 通知口推送 → 点"接受并加入" → 用返回的会话建
`AssistViewerSession`；消息中心里那条协助消息（类别、"接受并加入"入口、分类筛选）；
两边各跑一遍审计对话框（方向那一列在两端应当相反）。

**为什么必须两个进程**：这个项目里"我是谁"有一处是**进程级全局**的
（`TeamStore::currentUserEmail()` 的静态存储）——一个进程同时演主人和协助方，那个
全局值会被后加入的那一方覆盖，于是主人那边的成员列表里会列出**他自己**（实测撞上，
且因为两个 SyncClient 的 identity 同步顺序不确定而**时灵时不灵**）。真实部署一个
进程就是一个人，测试也照这个来。

```bash
tools/build_against_app.sh tools/assist-tests/dialogs_e2e.cpp /tmp/dialogs_e2e
bash tools/assist-tests/run_dialogs.sh <同样的五个参数>   # 它拉起两个进程并收拢输出
```

顺序也是硬的：**协助方必须先起来并连上通知口**（脚本会等它同步完再起主人）。
邀请只推给"发出去那一刻在线"的通知口，反过来的话邀请就推进了空气里——第一版脚本
就是这么写的，测试直接翻车，反倒把"离线邀请送不到"这个真问题撞了出来（见下表）。

> 三个端到端测试都靠 `run_e2e.sh` 的第一条环境准备（登录/固定装置）；
> `assist_e2e_setup.py` 已经挪到服务端仓库（`tatoterm-server/scripts/`），
> 它会把上一轮留下的邀请清掉，跑测试前建议先在服务端仓库跑它一遍。

## 这套东西抓到过什么（都是"不崩但对不上"的那一类）

| 现象 | 根因 |
|---|---|
| 邀请永远不会"秒到"（要等下一次拉取） | 服务端把 REST 里带上来的会话 JSON 直接 `json.dumps` 推送，里面有 UUID（team）→ 抛 `TypeError` → **整条推送静默丢掉**。改用 `DjangoJSONEncoder`（`consumers.py` 的 `json_payload()`）。`notify_e2e` 就是冲它写的，Django 侧也补了一条断言 |
| 协助方掉线后，主人发现自己的终端再也敲不进字 | `AssistHost` 处理"重连也放弃"那条路时只置了 `m_active=false`，没有解锁本地输入门控 |
| 降级成只读之后，协助方状态栏还挂着"请让主人移交控制权" | 那句临时提示没有在权限变化时收掉 |
| 主人拖动窗口后两端画面错位 | 本地 pty 模式下 `resizeRequested` 不发，协助方的网格停在旧尺寸上 |
| 邀请对话框里一个成员都没有 | 客户端的 membership 拿不到别人的邮箱（服务端会清空 `invite_email`）；服务端补 `user_email`/`user_nickname`，邀请改按 user id |
| 对方**不在线**时收到的邀请永远送不到他面前 | 推送只发给"发出去那一刻在线"的通知口，离线就丢；客户端连上通知口时不会去补拉。`AssistInviteController` 现在每次连上都补拉一次 `/requests/incoming/` |

测试里也有三处是**测试自己写错/前提不对**被纠正的，记在这里免得以后又"修"回去：
- 裸 LF **不回到行首**（列位置保留），所以期望的光标位置是 `3;14` 而不是 `3;3`；
- 两端的状态是服务端广播过来才变的，两条 WS 各自独立，**协助方收到不等于主人也
  收到了**，所以主人的门控要单独等，不能拿协助方的状态当代理；
- **一个进程里不能同时演两个人**（见上面 `dialogs_e2e` 那段：`currentUserEmail()`
  是进程级全局的）；
- 不能拿 `findChildren()` 的顺序认控件（表/按钮的顺序猜错了，断言会一直等一个永远
  不会有数据的控件）——按表头/按钮文字认。

## `build_against_app.sh`

把测试源文件编成可执行文件时，**复用 `build/CMakeFiles/tatoterm.dir/` 里的编译与
链接参数**（`flags.make` / `link.txt`），只把 `main.cpp.o` 换成测试自己的 main。
这样链接的是同一份目标代码，不存在"测试里编的是另一份源码"这种假通过，也不用在
这里再维护一份 `find_package`/源文件清单。

前提：先跑过一次 `cmake --build build`（要那份 `link.txt`）。
