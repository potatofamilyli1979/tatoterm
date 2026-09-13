# 团队远程协助（Remote Assist）详细设计

> 状态：设计稿（2026-09-13），**P1 开工中**。
> 已拍板的四件事：① 实时通道引入 redis + 服务端换成 ASGI 进程；② 共享粒度＝按 tab 勾选；
> ③ 远程桌面走**画面转播**（不是把连接配置给协助方）；④ 会话录制/回放做成**可选项**。
> 2026-09-13 追加确认：⑤ 客户端用 **Qt6 WebSockets**（6.10.2 已装）；⑥ 控制权**互斥**
> （一次只有一方能输入，不是“主人优先”）。
> 相关文档：[ARCHITECTURE.md](ARCHITECTURE.md)（客户端）、[SERVER_ARCHITECTURE.md](SERVER_ARCHITECTURE.md)（服务端）。

## 0. 一句话概括

协助方**不连目标机、不拿任何凭据**——他连的是"被协助方那个 tab 的输入输出"。终端是字节管道，
远程桌面是画面帧 + 输入事件，都由我们自己的服务端中继转发。

这么选的理由（比"把连接配置分享给协助方、让他自己连"强在哪）：

1. **帮忙的人不需要能连上目标机**。境外服务器只有被协助方那条 SOCKS5 代理能通，协助方直连大概率
   连不上——转播方案里这个问题不存在。
2. **零凭据外泄**：中继只走会话 I/O（终端字节 / 画面帧 / 输入事件），keychain 里的密码、私钥、
   代理密码一个字节都不出本机。共享连接配置则等于把凭据给了对方。
3. 对远端服务器来说只有一条连接、一次认证，不会出现"两个人各自的会话看到的东西不一样"。

## 1. 目标与非目标

**目标**

- 团队成员之间发起/接受"远程协助"，被协助方**逐个 tab 勾选**要共享的会话（本地终端 / SSH /
  RDP / SPICE / VNC）。
- 协助方在自己的 TatoTerm 里以新 tab 的形式看到被共享的会话，**可看可操作**（权限分两档）。
- 全程可中断、可收回、有醒目提示、有审计。
- 会话内容可选录制，事后可回放。

**非目标（明确不做）**

- ❌ 共享整个应用窗口 / 对话框 / 其它未勾选的 tab（那等于 OS 级屏幕共享，带宽与实现都是另一个量级，
  而且会把"新建连接"里的密码框一起播出去）。
- ❌ 协助方通过中继拿 shell 或新建到任意地址的连接（中继不是通用隧道，见 §9）。
- ❌ 把连接密码/私钥/代理密码同步给协助方。
- ❌ 跨团队/跨组织协助（v1 只允许同 team 成员）。
- ❌ 在被协助方离线时"留言后代为操作"（会话必须正在被协助方打开着）。

## 2. 术语

| 术语 | 含义 |
|---|---|
| 主人 / 被协助方 / host | 发起求助、拥有那个 tab 的人 |
| 协助方 / helper | 受邀进来帮忙的人 |
| 协助会话（AssistSession） | 一次"某人正在看/操作另一人的某几个 tab"的记录，有生命周期与 scope |
| 目标会话（shared session） | 被共享的那个 tab（本地终端/SSH/RDP/SPICE/VNC 之一） |
| scope | `view`（只读）或 `control`（可输入）；可由主人随时降级/升级 |
| 中继（relay） | 服务端那个只做转发的 Channels consumer，不落内容 |

## 3. 总体架构

```mermaid
flowchart LR
  subgraph owner["主人（TatoTerm A）"]
    OS["目标会话<br/>本地终端/SSH/RDP/SPICE/VNC"]
    AH["AssistHost<br/>tap 输出 / 注入输入 / 编码 / 录制"]
    OS --- AH
  end
  subgraph helper["协助方（TatoTerm B）"]
    AV["AssistViewerSession<br/>（新 tab）"]
  end
  subgraph server["server/（Django + Channels）"]
    REST["REST：邀请/接受/收回/审计<br/>/api/assist/*"]
    WS["WS 中继：/ws/assist/&lt;token&gt;/<br/>AssistConsumer"]
    REDIS[("redis<br/>channel layer")]
    REST --- WS --- REDIS
  end
  AH <-->|"WSS：输出帧/字节 ↓<br/>输入事件 ↑"| WS
  AV <-->|"WSS"| WS
  M["消息中心<br/>teams.Message(category=assist)"] --- REST
```

关键点：**两端都是 TatoTerm 客户端**，服务端只转发，不需要理解 SPICE/RDP/VNC 协议。

## 4. 数据模型

### 4.1 服务端（新增 app `server/assist/`）

```python
class AssistSession(models.Model):
    id            = UUIDField(primary_key=True)
    team          = FK(teams.Team, on_delete=CASCADE)
    owner         = FK(User, related_name="assist_as_owner")     # 被协助方
    helper        = FK(User, related_name="assist_as_helper")    # 协助方
    status        = CharField(choices=[requested, active, ended, declined, expired])
    requested_scope = CharField(choices=[view, control], default="view")
    granted_scope   = CharField(choices=[view, control], blank=True)  # 主人实际授予的
    # 共享了哪几个 tab —— 只存"标签"，不存任何连接内容
    target_labels = JSONField(default=list)      # ["prod-web-01 (SSH)", "本地终端"]
    target_kinds  = JSONField(default=list)      # ["ssh", "local", "rdp", ...]
    recording     = BooleanField(default=False)  # 主人是否开了录制（仅告知，文件在主人本机）
    requested_at / started_at / ended_at / updated_at
    end_reason    = CharField(blank=True)        # owner_revoked / helper_left / token_expired / error
    client_ip_owner / client_ip_helper = GenericIPAddressField(null=True)  # 审计
```

- **不存任何会话内容**（画面/字节不落库、不落盘）；`target_labels` 只是为了审计和消息里能说清
  "共享了什么"，用主人本机起的标签（连接名），不存 host/端口/凭据。
- 与现有 `teams` 模块同范式（UUID 主键 + `updated_at`）。

### 4.2 客户端（本地）

- 复用 `ProfileStore` 那个 SQLite，新增一张 **只读审计**表：

```sql
CREATE TABLE assist_audit (
  id INTEGER PRIMARY KEY,
  session_server_id TEXT,      -- 服务端 AssistSession.id（UUID 字符串）
  role TEXT,                   -- host / helper
  peer_email TEXT,             -- 对方账号（自己的本机记录，便于离线查看）
  target_labels TEXT,          -- JSON 数组，同上
  scope TEXT,                  -- view / control
  recording_path TEXT,         -- 录制文件路径（没录就是空）
  started_at INTEGER, ended_at INTEGER,
  end_reason TEXT
);
```

- 发起协助前的"最近一次选择"（团队/权限/是否录制）放 `QSettings`（`assist/*`），跟其它设置页
  一个套路。
- 新账号级开关（`QSettings` + 可选同步到服务端偏好）：
  - `assist/allowBeingAssisted`（默认 **false**：别人不能向我发起，除非我打开）
  - `assist/allowAssistingOthers`（默认 true）
  - `assist/defaultScope`（默认 `view`）
  - `assist/recordByDefault`（默认 false）

## 5. REST 接口（`/api/assist/...`）

沿用现有约定：DRF `APIView` + `JWTAuthentication` + `DeviceNotRevoked` 权限、返回 JSON、pull/push 式
增量（`?since=`）。所有接口都校验"双方是同 team 的 active 成员"。

| 方法 | 路径 | 谁调 | 说明 |
|---|---|---|---|
| POST | `/api/assist/requests/` | 主人 | body: `team`, `helper`(user id 或 email), `requested_scope`, `target_labels/kinds`, `recording`, `ttl_minutes`。落 `AssistSession(status=requested)` + 给对方建一条 `teams.Message(category="assist", …)`（消息中心能看到、能点"接受"），同时经 WS 实时推给对方（在线时秒到）。返回 `{id, expires_at}` |
| GET | `/api/assist/requests/incoming/` | 协助方 | 待我处理的邀请（WS 掉线时的兜底） |
| POST | `/api/assist/requests/<id>/accept/` | 协助方 | 返回 `{ws_url, ws_token, expires_at}`（见 §6.1）；状态 → `active` |
| POST | `/api/assist/requests/<id>/decline/` | 协助方 | 状态 → `declined`，主人收到 WS/消息通知 |
| POST | `/api/assist/sessions/<id>/scope/` | 主人 | `{scope: view|control}` 会话中变更权限，服务端写库并经 WS 通知协助方 |
| POST | `/api/assist/sessions/<id>/end/` | 双方 | `{reason}`；写 `ended_at/end_reason`，WS 断开两端 |
| GET | `/api/assist/sessions/?since=` | 双方 | 历史 + 审计列表（消息中心/审计对话框用） |

审计：每个接口在服务端记一行（谁、什么时候、对哪个 session 做了什么）；`accept` 校验
`allowBeingAssisted` 之类偏好（v1 先只查 team 成员 + 状态机合法）。

## 6. WebSocket 协议

### 6.1 认证：一次性短时 token，**不放 URL 里**

`accept` 时服务端用 `django.core.signing.TimestampSigner` 签一个 token：

```
payload = {assist_id, user_id, role(host|helper), scope, exp}
```

- 有效期 = `min(ttl_minutes, 4h)`，且 `exp` 与服务端 `AssistSession` 状态双重校验（会话 ended 直接拒）。
- token 通过**连上后的第一条消息**（`hello`）提交，而不是 query string——URL 会进 nginx/gunicorn
  日志和各级代理日志，凭据不该出现在那里。
- 客户端提前 5 分钟用 REST 换新 token（长会话接力）。

### 6.2 帧格式

同一个 WS 上混两种帧：

- **文本帧 = 控制/小消息（JSON）**：
  ```json
  {"t":"hello","token":"…","proto":1}
  {"t":"ready"}                                  // 两端都到齐，主人可以开始送流
  {"t":"meta","kinds":["ssh"],"tabs":["prod-web-01"],"cols":120,"rows":32,"frame":[1280,800]}
  {"t":"input","ev":"key","key":16777235,"text":"","mods":0,"down":true,"autoRepeat":false}
  {"t":"input","ev":"mouse","x":640,"y":400,"buttons":1,"wheel":0}
  {"t":"scope","scope":"control"}                // 主人改权限（view/control）
  {"t":"control","holder":"helper"|"owner"}      // 控制权移交（互斥模型，见 §9.2）
  {"t":"stats","fps":8,"kbps":900}               // 协助方上报，主人用来调档
  {"t":"bye","reason":"owner_revoked"}
  {"t":"ping"}
  ```
  键盘用 **Qt 的语义**（`Qt::Key` + modifiers + text）而不是协议扫描码：主人侧合成 `QKeyEvent`
  投递给自己那个 view，RDP 的扫描码表、SPICE 的 XT scancode、VNC 的 keysym 转换**一行都不用重写**。
- **二进制帧 = 载荷**（终端字节 / 画面帧），统一 12 字节头：

  ```
  byte  0     magic 0x54 ('T')
  byte  1     type: 1=terminal_output  2=terminal_input  3=frame
  byte  2     flags: bit0 = keyframe(帧可丢的起点), 其余保留
  byte  3     reserved
  bytes 4-7   seq:  uint32 递增，协助方用来发现"中间丢了几帧"
  bytes 8-11  len:  uint32 载荷长度
  载荷：
    type 1/2  终端原始字节（UTF-8/转义序列，直接喂 vterm）
    type 3    画面帧 = 4 字节宽 + 4 字节高 + JPEG 数据
  ```

- **方向校验（服务端做）**：`host → helper` 只允许 `terminal_output / frame / meta / scope / bye`；
  `helper → host` 只允许 `terminal_input / input / stats / bye`。违反直接断开并记审计——这条是
  "中继不是通用隧道"的落地点。
- **控制权校验（服务端做）**：协助端的输入**两条路都要过门控**——文本 `input` 与二进制
  `terminal_input`。⚠️ 这两条路最早只拦了文本那条（二进制那条漏了），端到端联调时才发现
  "控制权在主人手里时协助端的按键照样透过去"；加新输入通道时记得两处都查。

### 6.3 流控与可靠性策略

| 载荷 | 策略 |
|---|---|
| 终端字节（两个方向） | **不丢**。量小（KB/s），服务端与客户端各给 1 MB 缓冲上限；超限（对端假死）→ 断开并明确报错，不静默丢字节（丢字节会把终端状态搞坏） |
| 画面帧 | **可丢**。协助方未消费完上一帧就直接丢新的（连带 `seq` 跳跃），主人侧也有"最多积压 2 帧"的上限 |
| 控制消息 | 必达（TCP 保证）；`scope` 变更要求协助方回 `ack`，没收到就重发一次 |
| 重连 | WS 断开后 1s/2s/4s…最多重连 5 次（用上一次 valid 的 token 换新的）；重连成功后主人**先补一屏**：终端送一屏"重绘"（把当前 grid 内容按 ANSI 重画）或至少补最近一帧画面 + `meta` |

### 6.4 服务端 consumer（`assist/consumers.py`）

```
AssistConsumer(AsyncJsonWebsocketConsumer)
  connect:  收 query 里的 assist_id 占位 → 等第一条 hello 验签
  join:     group_add(f"assist_{assist_id}")
            记 redis 里"哪一端在线"；两端都在 → 广播 {"t":"ready"}
  转发:     校验方向与 scope（helper 发 input 需要 granted_scope == control）
            二进制帧直接 group_send（不做解析、不落盘）
  断开:     group_discard + 广播 bye 给对端 + 若 host 掉了 → 直接 end 会话
```

- channel layer：`channels_redis`（compose 加一个 redis 服务）。gunicorn 单 worker 也不是理由
  用 `InMemoryChannelLayer`——重启即丢、将来加 worker 就坏。
- 每条消息过一遍 `channel_layer` 也有成本，但这是当前唯一能在多进程/多机下正确广播的方案。

## 7. 会话内容转播

### 7.1 终端（本地终端 / SSH）——字节管道

**主人侧 tap 点**（改动很小，都在 `src/terminal/experimental/termwidget.cpp`）：

1. **输出 tap**：`TermWidget::feedIncoming()` 里加一行 `emit incomingData(data);`（新信号）；同时把
   `onPtyReadyRead()` 里直接调 `vterm_input_write()` 的那段改成调 `feedIncoming(data)`——这样本地
   pty 与 SSH 外部流**共用同一个 tap 点**，不用在两处各接一遍。
2. **输入注入**：把 `flushVtermOutput()` 的循环体抽成公开方法
   `void TermWidget::sendInput(const QByteArray &bytes)`（`m_externalMode ? emit outgoingData(bytes)
   : m_pty->write(bytes)`），`flushVtermOutput()` 调它。协助方的输入**原样字节**写进这个入口。
3. **网格统一**：共享期间 `meta` 里带上主人的 `cols/rows`，协助方那个 `TermWidget` 固定按这个网格
   渲染（新增 `TermWidget::setFixedGrid(cols, rows)`，只影响协助方本地渲染，**不动主人的 pty 尺寸**）。
   主人窗口尺寸变化时要重发 `meta`——为此 `TermWidget::resizeRequested` **两种模式都发**（原来只在
   外部字节流模式下发，本地 pty 模式下协助方的网格会停在旧尺寸上，画面就从那以后一直错位）。
4. **补一屏**（`TermWidget::snapshotAnsi()`）：协助方只能看到"他连上之后"新产生的字节，主人之前
   已经打在屏幕上的内容（提示符、"我刚敲了什么"、那段报错）他看不到——而那恰恰是"帮我看下这个
   报错"里最要紧的部分。所以握手时主人把**当前可见屏幕**导成一段等价 ANSI（清屏 + 逐行重画 +
   定位光标）当成普通终端输出发过去。颜色写的是格子里的**原始标记**（默认色/调色板索引/RGB）
   而不是解析后的 RGB，这样协助方用它自己那份配色渲染，跟"协助方本地自己跑同一个程序"看到的一致。
   边界见 `termwidget.h` 里那个方法的注释：只带可见屏幕（不含回滚缓冲区）、只带备用屏幕开关与
   光标可见性，**带不了**光标键应用模式/鼠标上报/bracketed paste——libvterm 没有公开的读接口。

为什么终端共享用"原样字节"而不是"按键语义"：两端解析的是**同一条字节流**，libvterm 的应用光标键
模式、备用屏幕、鼠标上报模式必然一致，所以按键编码结果也一致；反过来做按键语义转换需要复刻一整套
终端模式判断。

### 7.2 远程桌面（RDP / SPICE / VNC）——帧转播 + 输入注入

**输出 tap**：`RemoteDisplayView::setFrame()`（`src/remotedisplay/remotedisplayview.cpp`）是三个协议
共同的唯一入口，在那里加 `emit frameUpdated(m_frame)`（新信号）即可，协议侧一行不改。

**输入注入**：主人侧**合成 Qt 事件**投递给自己的 view：

```cpp
QKeyEvent ev(down ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::KeyboardModifiers(mods), text);
QCoreApplication::sendEvent(m_view, &ev);
```

- 复用 `RdpView/SpiceView/VncView` 现成的 `keyPressEvent()` 与 `sendPointerPosition/sendButtonPress/…`
  ——缩放坐标换算、扫描码/keysym 转换全部不用重写。
- 鼠标坐标：协助方发的是**帧像素坐标**（他手里那帧就是主人的 framebuffer，缩放比由 `meta` 的
  `frame` 尺寸与他自己控件尺寸算出）；主人侧换算回自己的 widget 坐标再投递（`RemoteDisplayView`
  已有 `widget↔VM` 的映射，抽一个 `vmToWidget()` 出来即可）。
- **防回环**：注入期间置一个 `AssistShare::deliveringRemoteInput` 作用域标志；主人的输出 tap 只关心
  画面帧，所以理论上不会回环，但这个标志仍然要加，防止将来给输入也加 tap 时踩坑。
- **画面与输入的权限**：`scope==view` 时协助方的输入消息在主人侧直接丢弃（并且状态栏要显示"只读"，
  免得协助方以为自己在操作、其实没生效）；服务端也拦一道（§6.2）。

### 7.3 编码与节流参数（v1 默认值，全部走设置项）

| 项 | 默认 | 说明 |
|---|---|---|
| 帧率上限 | 8 fps（可 2/5/8/15） | 协助是"看明白 + 偶尔操作"，不需要 60fps |
| JPEG 质量 | 60（可 30–85） | `QImage::save(&buf, "JPEG", quality)`，`libqjpeg.so` 已随 Qt 装好 |
| 长边上限 | 1600 px（可 1024/1280/1600/原始） | 超了先 `scaled()` 再编码，带宽按平方下降 |
| 变化检测 | 帧内容与上一帧相同则不发 | 静态桌面几乎零带宽 |
| 深色/文字剧变 | 不特殊处理 | 后期可换 H.264/WebP，v1 不做 |

协助方通过 `stats` 上报实际 fps/kbps，主人侧据此降档（实现里留一个 5 秒窗口的简单自适应；v1 可以
只做"超阈值就降一档"）。

## 8. 客户端模块划分与接入点

```
src/assist/
  assistclient.{h,cpp}       # WS 连接（QWebSocket）、握手/心跳/重连/收发/帧格式编解码
  assistprotocol.h           # 消息与二进制头的定义（单一处，两端共用）
  assisthost.{h,cpp}         # 主人侧：tap 会话、编码、注入输入、scope 门控、统计
  assistviewersession.{h,cpp}# 协助方侧：AssistViewerSession : SessionView（终端/桌面两种内部实现）
  assistinvitecontroller.{h,cpp}# 通知口（/ws/notify/）：邀请推送，跟登录状态绑
  assistinvitedialog.{h,cpp} # 发起协助：选团队/成员/权限 → 等对方接受
  assistincomingdialog.{h,cpp}# 收到邀请：谁、哪个团队、想共享什么 → 接受/拒绝
  assistremoteview.{h,cpp}   # AssistRemoteView : RemoteDisplayView（把输入走 WS 发出去，不自建协议连接）
  assistrecorder.{h,cpp}     # 可选：录制/回放（§10）
  assistaudit.{h,cpp}        # assist_audit 表的读写（挂在 ProfileStore 的库上）
```

**验证脚手架**：`tools/assist-tests/`（快照往返 + 终端共享端到端 + 固定装置脚本，见那一目录的
README）。不参与打包，但确实抓到过三个“不崩、只是对不上”的真 bug——包括“协助方掉线之后，主人
发现自己的终端再也敲不进字”这种本地终端直接废掉的。

**验证脚手架**：`tools/assist-tests/`（快照往返 + 终端共享端到端 + 固定装置脚本，
见那一目录的 README）。它们不参与打包，但抓到过三个"不崩但对不上"的真 bug——
包括"协助方掉线后主人再也敲不进字"这种本地终端直接废掉的。

对现有代码的**最小改动清单**：

| 文件 | 改动 |
|---|---|
| `terminal/experimental/termwidget.{h,cpp}` | 加 `incomingData` 信号、`sendInput()`、`setFixedGrid()`；`onPtyReadyRead()` 改走 `feedIncoming()` |
| `remotedisplay/remotedisplayview.{h,cpp}` | 加 `frameUpdated` 信号；抽 `vmToWidget()` |
| `core/sessionview.h` | 加 `virtual bool canBeShared() const { return true; }`（本地终端/SSH/远程桌面都可；将来 Batch 之类返回 false）和 `virtual QString shareLabel() const` |
| `app/sessionwindow.cpp` | 工具栏"共享"入口、共享中标记、参与者/权限条、结束时清理；关 tab / 断线时自动结束协助 |
| `app/sessionstatusbar.*` | "正在被 X 协助 · 可操作/只读 · 正在录制" 一行 |
| `messages/*` | 消息中心新增 `assist` 类别（"求助"/"远程协助"），点进去能直接"接受并加入" |
| `core/syncclient.{h,cpp}` | 顺带把 WS 拿到的实时事件接进现有 store 刷新链路（或在 AssistClient 里独立处理，二选一，见 §13） |
| `app/settingssecuritypage.cpp` | 三个开关：允许他人协助我 / 允许我协助他人 / 默认录制 |
| `app/auditlogdialog.cpp` | 新增"远程协助"分类（读 `assist_audit`） |

## 9. 权限、控制权与安全

1. **默认只读**：`requested_scope` 默认 `view`，主人接受弹窗里明确写"对方只能看 / 可以操作"，
   会话中可随时切换（切换要在双方界面都显著提示，且协助方的输入在切换瞬间被丢弃/放行）。
2. **控制权互斥（已定）**：**任何时刻只有一方能输入**，避免两人同时往一个 `vim` 里打字。
   规则：
   - 会话开始时控制权在**主人**手里；发起协助时若选的是“可操作”，主人可在会话中把控制权
     **移交**给协助方，也可随时收回。
   - 控制权在协助方时，**主人自己的本地输入被丢弃**（终端/远程桌面都一样），主人界面必须有醒目
     提示“控制权在对方”；反之协助方的输入被丢弃并提示“只读/无控制权”。
   - 实现落点：主人侧的 `AssistHost` 在输入路径上做门控（本地事件先问“控制权在我吗”），
     这一层比“两边互相阻塞”简单且不会漏；服务端也拦一道（§6.2 方向校验）。
   - **两端门控的位置故意不一样**（实现时才踩明白的一件事）：主人侧本地终端的键鼠是**直接写
     pty** 的，根本不经过任何信号，只在信号层拦是拦不住的——所以必须门控在 `TermWidget`
     内部（`setLocalInputEnabled()`，粘贴/输入法/按键三条路都汇到 `sendInput()` 这一个丢弃点）；
     协助方那一端永远是外部字节流模式，所有输入都从 `outgoingData()` 出来，所以在
     `AssistViewerSession` 那一层丢弃就是完整的，还顺带知道“他刚敲了但没权限”，于是能给一句
     明确提示（键盘“没反应”必须能解释，不能让人以为程序卡了）。
3. **可见性**：任何共享中，主人侧必须有常驻、不可被忽略的标记（tab 上的图标 + 状态栏 + 会话内边框
   颜色），不能只在通知里响一下就消失。
4. **凭据零外泄**：中继只承载会话 I/O；主人进程里 `CredentialStore`、`SSH_OPTIONS_FD` 的 fd、
   代理密码都与协助链路无关。**review 时的硬性检查项**：`assist/` 目录下不得出现 `CredentialStore`
   的调用。
5. **中继不是隧道**：服务端校验方向、绑定 `assist_id`、token 短时效；客户端不得把"任意字节"当
   输入投递给自己之外的会话（`AssistHost` 只对**已勾选的那几个 tab** 生效，且会话结束时立刻解绑）。
6. **团队边界**：仅同 team 的 active 成员；`allowBeingAssisted=false` 时一律拒绝（服务端与客户端都查）。
7. **审计**：本地 `assist_audit` + 服务端 `AssistSession`（含双方 IP、起止时间、scope、结束原因、
   是否录制、录制文件路径）。审计对话框里能按人/时间段筛。
8. **不落内容**：服务端不存画面/字节；录制只发生在主人本机（§10）。这一条既是隐私取舍，也避免
   服务端带宽/存储被拖垮。

## 10. 录制 / 回放（可选项）

两个格式，按会话类型自动选：

- **终端（本地/SSH）→ asciicast v2**：文本格式，第一行是 header JSON
  （`{"version":2,"width":120,"height":32,"env":{"TERM":"xterm-256color"}}`），之后每行一个事件
  `[秒, "o", "输出"]` / `[秒, "i", "输入"]`。优点：纯文本、可读、极小（一小时几 MB 以内）、
  用我们自己的回放器（`TermWidget` 外部流模式按时间戳喂字节）就能放，也兼容 `asciinema play`。
- **远程桌面 → 自研容器**：`TTOVREC1\n` + header JSON（帧尺寸、时间基、fps 上限）+ 逐帧记录
  `[dt_ms:uint32][jpeg_len:uint32][jpeg]`，尾部写 `frame_count` 索引便于跳转。零外部依赖
  （复用同一套 JPEG 编码路径），代价是体积大（720p@8fps 约 2–6 MB/s）。v1 先这么做；
  "导出 MP4"留作后续可选项（调 ffmpeg 子进程，不引入链接依赖）。

规则：

- 存 `$XDG_DATA_HOME/TatoTerm/recordings/`，文件名 `YYYYMMDD-HHMMSS-<连接名>.cast|.ttrec`。
- **只在主人侧录一份**（含协助方的输入），不录协助方的本地屏幕。
- 录与不录在**发起协助的对话框**里勾选（默认跟随设置页），**开始共享时双方界面都有"正在录制"标识**
  ——对方有权知道自己在被录。
- 文件路径写入 `assist_audit` 与服务端审计；v1 不上传、不参与同步。
- 回放界面：会话列表 + 播放器（终端直接喂字节；桌面按时间戳渲染），支持暂停/倍速/拖到时间点。

## 11. 服务端改造与部署

| 项 | 改动 |
|---|---|
| `requirements.txt` | 加 `channels`、`channels-redis`、`daphne`（或 `uvicorn[standard]`） |
| `config/settings/base.py` | `INSTALLED_APPS += ["daphne", "channels", "assist"]`；`ASGI_APPLICATION = "config.asgi.application"`；`CHANNEL_LAYERS` 指 redis（URL 走环境变量）。**dev.py 覆盖成 `InMemoryChannelLayer`**（单进程 runserver 够用，不用为了改一行代码装 redis），生产必须 redis |
| `config/asgi.py` | `ProtocolTypeRouter({"http": get_asgi_application(), "websocket": AuthMiddlewareStack(URLRouter(assist.routing.websocket_urlpatterns))})` |
| `config/urls.py` | `path("api/assist/", include("assist.urls"))` |
| `docker-compose.yml` | 加 `redis:7-alpine` 服务 + healthcheck；`web` 加 `depends_on: redis` |
| `Dockerfile` | `CMD` 从 `gunicorn config.wsgi` 换成 `daphne -b 0.0.0.0 -p 8000 config.asgi:application`（**这是本次唯一的进程形态改动**，已获确认） |
| `nginx/tatoterm.conf` | 加 `location /ws/ { proxy_pass http://web:8000; proxy_http_version 1.1; proxy_set_header Upgrade $http_upgrade; proxy_set_header Connection "upgrade"; proxy_read_timeout 3600s; proxy_send_timeout 3600s; }`；`client_max_body_size` 不用动（WS 帧走 stream，不占 body 限制） |
| `migrations` | `assist` app 初始迁移 |

注意：Daphne 的 `--timeout`/keepalive 与长连接的关系要在部署后实测一次（空闲 WS 被 nginx/内核掐掉
是很常见的坑，`proxy_read_timeout` 3600s 之外心跳 30s 也一起加）。

## 12. 分阶段落地与验收

**P1（骨架 + 终端）**

- 服务端：`assist` app（模型/REST/consumer）、redis、ASGI、nginx WS；邀请、接受、scope 变更、
  结束、审计、消息中心 `assist` 类别。**✅ 已完成**（4 个 `WebsocketCommunicator` 测试通过，
  `makemigrations --check` 干净）。
- 客户端：`AssistClient` + `AssistHost`（终端字节管道）+ `AssistViewerSession`（终端）
  + 发起/接受对话框 + 状态栏标记 + 设置项 + 审计对话框分类。
  **数据链路 ✅ 已完成并端到端验证**（`tools/assist-tests/share_e2e.cpp`：真服务端 + 真 REST +
  真 WebSocket，25 条断言）；**界面 ✅ 已完成并发验证**：终端右键菜单"共享给团队成员…" →
  `AssistInviteDialog`（团队/成员/权限）→ 邀请推送 → `AssistIncomingDialog` → 接受后开
  `AssistViewerSession` tab；tab 上"协助中"标记、状态栏常驻标记、账号页两个协助开关。
  验证见 `tools/assist-tests/{notify,dialogs}_e2e.cpp`（邀请推送、界面→REST→推送→接受全链路）。
  **还没做**：见下方验收里列的三项。
  消息中心的"协助"类别 ✅ 已做（分类筛选、"接受并加入"入口；点它不直接 accept，
  而是拉一次当下待处理的邀请再弹接受框——那条消息里没有会话 id，以服务端当下的
  状态为准才不会拿一条僵尸邀请去接受）。这批新文案的 i18n ✅ 已做
  （`tools/i18n/dicts/13-assist.py`，两份 .ts 均为 0 未译）。
  审计对话框的"远程协助"分类 ✅ 已做，但**读的是服务端的 `AssistSession`/
  `AssistEvent`，没有按原计划在本机另开 `assist_audit` 表**——理由见 `app/auditlogdialog.h`
  的类注释（服务端那份才是权威的，本地再存一份就有两个真源；本地表真正值得加的
  时机是 P3 录制，那时才有"只有本机知道"的内容）。
- 验收：两台机器（一台在代理后面）A 邀请 B；B 看到 A 的 SSH tab；只读时不接受输入、切到可操作后
  能正常 `vim`（含窗口尺寸/备用屏幕/颜色/中文输入）；A 断网/关 tab/B 掉线各自的行为符合预期；
  审计与消息中心有记录；`assist/` 目录下无凭据相关调用（人工 review）。
  **已验证**：B 看到 A 连上之前的屏幕内容（快照）、两端网格与屏幕一致、控制权互斥在两端都生效
  （主人被锁期间敲键进不了自己的 shell）、降级只读时控制权连带收回、任一端结束另一端能收到且
  主人本地输入解锁。**未验证/待做**：真机两台（本机是双客户端同进程，只有网络这一条路）、
  中文输入法、`vim` 全屏期间的输入编码（见 §13 "中途加入的终端模式"）、审计与消息中心界面。

**P2（远程桌面）**

- `frameUpdated` tap + JPEG 编码/节流/自适应 + 输入注入 + `AssistRemoteView`。
- 验收：RDP/VNC/SPICE 各连一次，协助方能看清文字、能操作开始菜单/窗口；静态桌面带宽接近 0；
  弱网（`tc netem` 限速）下画面自动降帧、终端仍流畅。

**P3（录制/回放）**

- `AssistRecorder` + 回放器 + 审计联动 + 双方录制标识。
- 验收：终端一小时录制文件 < 10 MB 且回放与现场一致；桌面录制能拖动跳转；录制中"正在录制"标识
  双方可见。

**P4（以后）**：控制权显式移交、多人旁观、WebRTC P2P 降延迟、录制上传到团队知识库、跨团队协助。

## 13. 风险与未决问题

| 风险/未决 | 说明与对策 |
|---|---|
| **邀请"按人"定位** | 客户端手里的团队成员关系**原本拿不到别人的邮箱**：membership 只有 user 数字 id，`invite_email` 在对方被解析成真实用户后会被服务端清空（见 `accounts/views.py` 的 `_claim_pending_team_invites()`）。做邀请对话框时撞上这个——成员列表里一个人都显示不出来，邀请也没东西可发。已修：服务端 `TeamMembershipSerializer` 补上只读的 `user_email`/`user_nickname`，客户端邀请改**按 user id** 定位（邮箱只作兜底，`AssistApi::requestAssist()` 两个字段都发，服务端优先认 id）。副作用是团队页也终于能显示成员名字了。 |
| **对方不在线时的邀请** | 推送只发给"发出去那一刻在线"的通知口，离线就丢（服务端只落一条消息中心的消息，见 §13 那条既有取舍）。只靠推送的话：主人给一个没开客户端的同事发邀请，同事后来打开客户端——**什么都不会发生**（实测撞上，测试自己先翻车才发现）。已修：`AssistInviteController` 每次连上通知口补拉一次 `/requests/incoming/`（幂等，上游按会话 id 去重）。剩下的仍缺一块：消息中心里那条 `assist` 消息目前没有"接受并加入"入口（设计 §8 列了，未做）。 |
| **Qt6 WebSockets** | ✅ 已定：用官方模块（本机 6.10.2 已装）。CMake 里 `find_package(Qt6 REQUIRED COMPONENTS WebSockets)` + 链接 `Qt6::WebSockets`；不再考虑自研 WS 客户端。注意发给它的**二进制消息**是 `QByteArray`，我们自己拼的 12 字节头要显式 `QWebSocket::sendBinaryMessage()`，别和文本帧混用。 |
| 中继带宽成本 | 桌面转播 0.5–2 Mbps/会话，服务端只转发不转码；同时在线的协助会话数要有上限（建议服务端配置 `ASSIST_MAX_CONCURRENT`），必要时对协助会话限速。 |
| 终端"重连补一屏" | ✅ 已做：`TermWidget::snapshotAnsi()` 把主人当前可见屏幕导成 ANSI 补过去（`tools/assist-tests/snapshot_test.cpp` 逐项验证）。**仍缺的**：只带可见屏幕、不带回滚缓冲区；下一条"终端模式"那一项。 |
| 中途加入的终端**模式**不同步 | 快照能补画面，但补不了"终端模式"（备用屏幕、光标键应用模式、鼠标上报、bracketed paste）——libvterm 只有回调、没有公开的读接口，拿不到当前模式。后果：协助方在主人正跑 `vim` 时中途加入，方向键可能发的是普通光标键（`\x1b[A` 而不是 `\x1bOA`）。备用屏幕开关这一项已经在快照里带了。彻底解决要么重放历史字节流（要主人本机留存全部输出），要么给 libvterm 加模式导出——P1 先记录，不假装修好。 |
| 与控制权相关的体验取舍 | §9.2 的"主人优先 vs 互斥"需要产品决策；建议 P1 就做互斥（一次只有一方能输入），避免两人抢键盘这种信任事故。 |
| 邀请的实时性依赖 WS | WS 掉线时邀请只能靠下次 `syncNow()` 拉取（现有消息中心就是拉取式）。P1 里消息中心要留"手动刷新 + 未读角标"，不能假设 WS 永远在线。 |
| 终端共享的分辨率差异 | 已用"主人网格为唯一网格 + 协助方固定渲染尺寸"解决；但协助方如果窗口比网格小，需要缩放或加滚动条——P1 里按"缩放到适应 + 保持字符宽高比"实现（比加滚动条简单，且不会让协助方误判换行位置）。 |
| 录制体积与隐私 | 桌面录制体积大（§10），且录制内容可能含敏感信息。对策：默认关、显式勾选、文件只存本机、路径进审计；后续可加"录制时自动脱敏/尺寸上限"。 |
| 服务端不落内容 vs 事后追责 | 事后只有审计元数据、没有内容。若合规要求"能回看当时发生了什么"，只能靠主人本机的录制文件——这一点要在上线前跟使用方讲清楚。 |

## 14. 新增依赖清单汇总
| 端 | 依赖 | 说明 |
|---|---|---|
| 服务端 | `channels`, `channels-redis`, `daphne`, `redis:7-alpine`（compose 服务） | 实时通道（已获确认） |
| 客户端 | `Qt6::WebSockets`（✅ 已装 6.10.2） | 实时通道；CMake 里加一个 `find_package(Qt6 COMPONENTS WebSockets)` |
| 客户端 | 无新增链接库 | JPEG 用 Qt 自带 `libqjpeg.so`；录制/回放自研容器，不引 ffmpeg 链接依赖 |
