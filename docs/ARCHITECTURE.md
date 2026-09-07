# TatoTerm 技术架构 & 路线图

跨平台终端 + 远程连接工具（本地终端 / SSH / RDP / SPICE / VNC），单进程常驻托盘，
UI 设计定稿见 `design/TatoTerm 跨平台工具设计/`（下称"设计稿"，方案 3a 为准，2a 为旧方案对比）。

本文档合并了：初版技术选型讨论、SPICE/VNC 范围调整、设计稿（UI 稿 v2 + 尺寸标注 4a +
交互规格 5a）里的结构性约定。账号同步 + 论坛后端（Phase 6，Django + DRF，`server/` 目录）
的详细设计见 [`docs/SERVER_ARCHITECTURE.md`](SERVER_ARCHITECTURE.md)。

## 1. 技术选型

| 领域 | 选择 | 备注 |
|---|---|---|
| 语言/框架 | Qt6 + C++17 | 新项目直接上 Qt6；cmcc-spice-poc 是 Qt5.15，代码没用已废弃 API，迁移成本低 |
| 终端仿真 | libqtermwidget | Qt6 打包 `libqtermwidget-dev` 已确认可装，不重造 VT100 解析/滚动/选区 |
| RDP | FreeRDP3（`libfreerdp-client3` / `freerdp3-dev`） | 直接链接，不 fork `xfreerdp` 子进程再嵌窗口 |
| SPICE | `spice-client-glib-2.0` | 复用 cmcc-spice-poc，标准 display/cursor channel 渲染（不走 H264/RTMP 旁路） |
| VNC | `libvncserver-dev`（用其中 `rfbclient.h` 部分） | 已确认已装；协议最简单，工作量小于 RDP |
| 凭据存储 | 系统密钥链（Linux libsecret / Windows Credential Manager）经 qtkeychain 封装 | 密码/私钥口令永不明文落盘、永不进同步 |
| 连接配置存储 | **SQLite**（QtSql） | 相比早期设想的 QSettings 改了：设计稿里主机列表要支持 300+ 台、分组树、标签多对多、token 搜索(`group:` `proto:`)+排序，QSettings 不适合做这种索引查询 |
| 托盘 | `QSystemTrayIcon` + `QMenu` | |
| 平台顺序 | Linux 先行，Windows 移植单独立项 | 沿用 cmcc-spice-poc README 里已分析过的 MinGW/MSVC 风险 + 终端 PTY 需要单独预研 |

## 2. 设计稿带来的结构性决定

- **单窗口模型（3a）**：`SessionWindow` = 连接管理器 + 会话 tab，不是两个窗口/两个模式。
  刚启动只有"连接"tab（此时观感就是独立管理器）；开出会话后连接 tab 收缩成一个图标，
  右侧追加协议 tab。托盘左键：有窗口就激活置前，没有就新建窗口停在连接 tab。
- **自绘标题栏 + tab 条合并**，不要菜单栏。这部分可以**直接复用/改造
  [cmcc-spice-poc 的 MainWindow/TitleBar](../cmcc-spice-poc/src/mainwindow.h)**：无边框窗口、
  `startSystemMove()/startSystemResize()` 优先 + 手动几何兜底、边缘缩放命中区、Wayland 下
  拖拽的已知坑，都已经踩过一遍，是现成的省力点。
- **快捷键的焦点路由规则**（交互规格 01）是核心机制，要在 `SessionWindow` 一层做统一分发：
  - 终端 tab 激活时：单 Ctrl 组合全部透传给远端；程序自己的热键只用 `Ctrl+⇧` 或 `Ctrl+数字`。
  - 远程桌面 tab 激活且键鼠已抓取时：除 `Ctrl+Alt+Enter`（释放抓取）、`F11`（全屏）外全部透传，
    包括 `Ctrl+⇧` 和 `Ctrl+数字`——tab 切换只能靠鼠标或先释放抓取。
  - 连接 tab（列表界面）：`Enter` 连接/切到已连接 tab，`⇧Enter` 新窗口，`Ctrl+Enter` 批量连接，
    `Space` 预览。
- **连接生命周期状态机**（交互规格 02）：`CONNECTING → CONNECTED → RECONNECTING → FAILED → CLOSED`，
  三处表达状态（tab 标记 / 状态栏 / 会话区内提示），不弹全局对话框。三个协议的重连语义不同
  （SSH 是重跑子进程，RDP 走 FreeRDP 自动重连，SPICE 按通道重建，只有主通道断算断线），但对外
  暴露同一套状态枚举和 UI 表现，由 `core/connectionstate.h` 统一定义。
- **凭据流程**（交互规格 04）：首次连接需要密码时在会话区内联询问（不弹独立窗口），默认勾选
  "保存到系统密钥链"；密钥链未解锁时先提示解锁、解锁后自动继续，拒绝则退回手输一次且不保存。

## 3. 目录结构

```
tatoterm/
  app/
    main.cpp
    trayicon.{h,cpp}
    sessionwindow.{h,cpp}       # 无边框自绘标题栏+tab条主窗口（改造自 cmcc-spice-poc）
    tabbar.{h,cpp}               # 协议标签+状态点 tab，连接 tab 收缩为图标的行为
    shortcutrouter.{h,cpp}       # 焦点感知的快捷键分发（见 2. 焦点路由规则）

  connectionmanager/             # "连接"tab 的内容
    connectionmanagerview.{h,cpp} # 图标栏+分组面板+主机列表+详情面板 的容器
    iconrail.{h,cpp}
    grouppanel.{h,cpp}            # 分组树、标签、"当前会话"区、"全部/收藏/最近7天"
    hostlistview.{h,cpp}          # 表格 model/view，虚拟滚动，排序
    searchquery.{h,cpp}           # token 搜索解析：group:xxx proto:ssh 纯文本
    detailpanel.{h,cpp}
    connectiondialog.{h,cpp}      # 新建/编辑连接表单
    quickconnect.{h,cpp}          # Ctrl+K 命令面板

  core/
    connectionprofile.h/.cpp      # 数据模型（见第 4 节字段表）
    profilestore.{h,cpp}          # SQLite CRUD：连接/分组/标签表
    sessionview.h                 # 各协议会话的抽象基类（标题/状态/截图/断开）
    connectionstate.h             # 共享的生命周期状态机
    credentialstore.{h,cpp}       # qtkeychain 封装 + 解锁流程
    knownhosts.{h,cpp}            # SSH/RDP/SPICE/VNC 指纹信任存储 + 变化阻断确认

  terminal/
    localterminalsession.{h,cpp}  # QTermWidget 起本地 shell
    sshsession.{h,cpp}            # 起 `ssh [-J jump] user@host`子进程；登录后执行命令注入
    splitpane.{h,cpp}             # Ctrl+⇧+E/O 分屏容器（later phase）

  remotedisplay/
    remotedisplayview.{h,cpp}     # 共享基类：坐标缩放换算、光标叠加、滚轮累积、拖拽节流
    floatingtoolbar.{h,cpp}       # 悬浮工具条（鼠标移到顶部才显形）

  rdp/
    rdpclient.{h,cpp}             # pimpl 隔离 FreeRDP C API（仿 spiceclient.h 手法）
    rdpview.{h,cpp}               # : RemoteDisplayView

  spice/                          # 从 cmcc-spice-poc 迁移
    spiceclient.{h,cpp}           # 保留 inputs/usbredir/webdav/clipboard，新增 display/cursor
    spiceview.{h,cpp}             # : RemoteDisplayView，重写画面渲染
    usbredirectdialog.{h,cpp}     # 原样复用
    sharedfolderdialog.{h,cpp}    # 原样复用

  vnc/
    vncclient.{h,cpp}             # pimpl 隔离 rfbClient*
    vncview.{h,cpp}               # : RemoteDisplayView

  settings/
    settingsdialog.{h,cpp}        # 通用/外观/终端/远程桌面/快捷键/账号与同步(占位)/安全/关于

  batch/                          # later phase：批量执行
    batchrunner.{h,cpp}
    batchdialog.{h,cpp}

  style/
    tokens.h                      # Industry 设计系统 → 色板/间距/字号常量
    theme.qss                     # 由尺寸标注 4a 生成的 QSS
```

## 4. ConnectionProfile 字段（对齐新建连接表单）

| 字段 | 说明 |
|---|---|
| `id / name` | |
| `protocol` | `local \| ssh \| rdp \| spice \| vnc` |
| `host / port` | |
| `username` | |
| `authMethod` | SSH：私钥文件 / 密码；RDP/VNC/SPICE：密码 |
| `privateKeyPath` | |
| `credentialRef` | 指向系统密钥链条目，不直接存明文 |
| `jumpHost` | SSH 跳板机，落地为 `ssh -J <jumpHost> <host>`，不自己实现协议层多跳 |
| `group / tags[] / favorite` | 对应分组树、标签云、收藏视图 |
| `loginCommand` | "登录后执行"，SSH 场景典型值如 `tmux attach \|\| tmux new` |
| `terminalColorScheme` | 仅本地/SSH 用 |
| `protocolOptions` | 各协议专属参数的 JSON blob（分辨率策略、USB 重定向开关等） |

`group`/`tag` 单独建表（多对多），`profilestore.cpp` 对外暴露按 token 查询的接口，
`searchquery.cpp` 负责把输入框里的 `group:k8s-node proto:ssh web-0` 解析成 SQL 条件。

## 5. RemoteDisplayView：三个远程协议共享的基类

RDP/SPICE/VNC 现在都是同一种模式——协议库推 framebuffer 更新 → 存一份 `QImage` →
`paintEvent` 画出来 → 鼠标/键盘事件坐标换算后转发回去。这套逻辑已经在
[SpiceView](../cmcc-spice-poc/src/spiceview.h) 里写好并且踩过坑（比如鼠标位置节流避免
protocol 层 ack 丢弃、显式 `grabMouse()` 应对 XWayland 下 release 事件丢失、滚轮 smooth
scroll 累加取整），抽成 `RemoteDisplayView` 基类后 RDP/VNC 直接受益，不用重新踩一遍。

## 6. 阶段路线图

| 阶段 | 内容 | 预估 |
|---|---|---|
| **Phase 0** | Industry 设计系统 QSS 化；`SessionWindow` 无边框+tab 条骨架（改造自 cmcc-spice-poc）；`ProfileStore`(SQLite) + `ConnectionProfile`；托盘基础菜单；本地终端 tab 跑通；`ShortcutRouter` 骨架（先接窗口级热键 Ctrl+0/1-9/Tab） | ~1.5 周 |
| **Phase 1** | 连接管理器实装：`HostListView`(搜索/排序/虚拟滚动)、`GroupPanel`、`DetailPanel`、`ConnectionDialog`(新建/编辑)、`QuickConnect`(Ctrl+K)、`CredentialStore` 内联密码流程 | ~1.5 周 |
| **Phase 2** ✅代码完成，待真实 VM 验证 | SPICE：迁移通用部分(inputs/usbredir/webdav/clipboard) + 新增 display/cursor channel 渲染；抽出 `RemoteDisplayView` 基类；`FloatingToolbar` | ~1.5–2 周 |
| **Phase 3** | VNC：`libvncclient` 封装，复用 `RemoteDisplayView` | ~1 周 |
| **Phase 4** ✅真实主机验证通过 | RDP：FreeRDP3 封装(GDI 软件渲染 + WinPR 等待句柄消息循环)、framebuffer 渲染(desktop 尺寸按本机主屏physical像素请求，避免拉伸变形)、键鼠转发(PC/AT Set-1 扫描码，跟 SPICE 共用同一套 nativeScanCode() 推导)、指针形状渲染(rdpPointer New/Set/Free + freerdp_image_copy_from_pointer_data 解码 XOR/AND 掩码)、基本登录/证书信任(VerifyCertificateEx 一律本次会话接受，不做详情确认 UI)。**未做**：自动重连、RDPGFX 动态图形管线(已关闭，走传统 bitmap/surface-bits 路径)、剪贴板、连接失败的可见 UI 反馈(目前只 qWarning，黑屏无提示，跟 SPICE/VNC 的同名 TODO 一样留给 Phase 5)——留作后续打磨项 | ~2.5–3 周 |
| **Phase 5** | 连接生命周期与焦点规则打磨：状态机接上 tab 标记+状态栏；主机指纹变化阻断确认；关窗口逐条确认清单；`ShortcutRouter` 补全远程桌面透传规则 | ~1 周 |
| **Phase 6a** ✅后端骨架完成 | 账号同步 + 论坛后端立项：`server/` 下的 Django + DRF 项目骨架（`accounts`/`sync`/`forum` 三个 app，models+migrations+admin+最基础的 API/视图已跑通，详见 `docs/SERVER_ARCHITECTURE.md`）；Docker Compose 部署配置 | ~2–3 周 |
| **Phase 6b** ✅代码完成，headless 联调通过 | 客户端接入同步：`ProfileStore` 加 `server_id`/`sync_tombstones` 墓碑表(墓碑而非软删，见 profilestore.cpp 注释)；新增 `core/syncclient.h/cpp` 走 `server/` 的 `pull`/`push` 端点，pull/push 双向都做了 last-write-wins 保护(不只 push 侧)；`IconRail` 新入口开 `AccountSyncDialog` 做登录+同步。**已知限制**：服务器地址硬编码(`kServerBaseUrl`)，没有配置 UI，正式接入前要换成真实域名并加设置项 | ~1–1.5 周 |
| **Phase 6c** ✅代码完成，headless 联调通过(注册→验证邮件→验证→网页/客户端登录全走通) | 账号注册 + 邮箱验证：`accounts.User` 改成邮箱登录(`AbstractBaseUser`，不再有 `username`)；注册收集邮箱+手机号+密码(手机号这轮只存，不做短信验证)；`EmailVerificationToken` + `/accounts/verify-email/<uuid:token>/`，验证通过前 `is_active=False` 登录不了；`core/syncclient.cpp`/`AccountSyncDialog` 跟着改成邮箱登录。**已知限制**：邮件发送走可配置 SMTP(`.env.example` 占位)，还没接真实邮件服务商 | ~3–4 天 |
| **Phase 6f** ✅QSS 主题系统落地 | `design/TatoTerm_知识库/design/qt/` 那套 QSS 落地包接入：`assets/qss/tatoterm-{light,dark}.qss` + `theme::applyStyleSheet()`(随系统深浅切换)；`theme::styleButton()` 改成设 `variant` 动态属性而不是拼 QSS 字符串，`styleLineEdit()`/`styleComboBox()` 删除(全局规则覆盖，不用逐控件调用)；`TitleBar`/`IconRail`/`GroupPanel`/`HostTable`/`DetailPanel`/`StatusBar`/`Segmented`/`RemoteToolbar` 等共享容器按设计稿 objectName 表改名，接掉各自原来手写的局部 QSS。**实测踩过一次坑并修复**：QSS 裸 `QWidget` 选择器设 `background`/`color` 会让本地终端(`QTermWidget`)内部没输出过内容的区域变成主题背景色(这个项目 Phase 0 就踩过一次同一个坑)，已改成裸 `QWidget` 只留字体声明，默认背景/文字色交给 `QPalette`。**已知限制**（原①已修复，见下方追记）：①没有打包真实字体文件，Barlow/IBM Plex Mono 走系统兜底字体；②自绘 tab 条(`TabBar`/`TabItem`)和分组树(`GroupPanel` 内部的 `FilterRow`)是这个项目更早期就选择的完全自绘实现，不是原生 `QTabBar`/`QTreeView`，设计稿里对应那几条 QSS 规则(`QTabBar::tab`、`#GroupPanel QTreeView::item`等)天然不会命中，不是遗漏。**追记（深色模式动态切换）**：`QStyleHints::colorScheme()` 在 `QT_QPA_PLATFORMTHEME=qt6ct` 下失效（恒返回 `Unknown`），改用新增的 `style/colorschemewatcher.h/.cpp` 直接查询 `org.freedesktop.portal.Desktop` 的 D-Bus 接口；`theme::bg()/surface()/text()` 从头文件里的静态常量改成读一个动态标志位的函数；新增 `theme::styleDynamic(QWidget*, lambda)`，把所有本地拼颜色字符串的调用点（约 20 处：`m_card`、`ConnectionDialog`/`QuickConnectDialog`/`CloseSessionsDialog` 背景、IconRail 各按钮等）都改成随主题切换自动重跑，原先"切到浅色某按钮变白底白字看不见"一类的问题已解决 | ~1 天 |
| **Phase 8** ✅代码完成，UI 由你自己设计（8a/8b 两轮） | 终端/SSH 会话内知识库：选中内容右键菜单"复制/粘贴/保存到知识库/加入现有知识库文档"；Markdown 笔记式知识库面板(`src/knowledgebase/`)，`IconRail` 新增入口；本地 JSON sidecar 存储(`KbDocumentStore`)，源码/所见即所得双模式编辑器。同步部分见 Phase 8c(当时评估之后决定不复用 `sync/` app，新开 `server/knowledgebase/`，理由见那一行) | 已完成 |
| **Phase 9** ✅代码完成，设计稿见 `design/TatoTerm_7/` | 共享 · 团队 · 消息中心 · 升级——UI + 交互 shell：知识库文档三档共享范围(仅自己/团队只读或可编辑/公开只读，`ShareDialog`)；团队(创建/邮箱邀请/搜索加入申请/角色只有管理员与成员/移除与解散二次确认，`src/team/`)；消息中心(邀请/申请/共享/系统四类统一收件箱，带动作卡片可就地处理，未读角标，`src/messages/`)；应用内自动升级(五态状态机，`UpgradeDialog`，仍是 mock：版本号/更新说明写死，不发真实网络请求)。`IconRail` 加了团队(视图)、消息(弹窗，角标未读数)、升级(弹窗，仅"可升级"态出现)三个入口。这一轮团队/消息数据还是纯内存模拟，真实后端同步见下面 Phase 8c | 已完成 |
| **Phase 8c** ✅代码完成，本地/远端联调通过 | 知识库 + 团队/消息 接上真实账号同步，把 Phase 8/Phase 9 的"纯本地"/"纯内存模拟"换成真正跨设备同步：服务端新增 `server/knowledgebase/`、`server/teams/` 两个 app，沿用 `sync` app 那套 UUID 主键 + `updated_at`(LWW) + `deleted_at`(墓碑) + pull/push 骨架，`team_memberships` 额外加了一层权限校验(自己只能翻转 `pending_invite→active`/退出，改别人的 `role`/`status` 要求当前用户是该团队 admin)；客户端 `KbDocumentStore`/`TeamStore`/`MessageStore` 照抄 `ProfileStore` 的 `*ChangedSince()`/`applyRemote*()`/`pendingTombstones()` 一整套接进 `SyncClient::syncNow()`；知识库贴图路径顺带从绝对路径改成相对路径(`attachments/<docId>/`)才能跨设备同步。**已知限制**：①邀请未注册邮箱只落库、不真发邮件；②知识库共享仍是整篇覆盖式 LWW，没有逐段合并；③`TeamStore`/`MessageStore` 依然是纯内存、没有本地持久化文件(不像知识库落盘)——这意味着它们完全依赖每次真正拿到手的 pull 结果重建，早期版本对这一点处理不当，连续踩过两个坑并修复：一是团队/消息的同步水位线(`sync/teamsLastSyncedAt`)当时被错误地持久化到 `QSettings`，导致进程重启后带着"上次同步到几点"的旧水位线去发增量 pull、对着重启后清空的内存表要不到已经同步过的数据，看起来像"团队没保存"，已改成 `SyncClient::m_teamsWatermarkMs` 纯内存字段、每个新进程强制一次全量 pull(见 `syncclient.h` 类注释)；二是 `TeamStore`/`MessageStore` 实际上是随 `ConnectionManagerView`(进而随 `SessionWindow`)的生命周期 new 出来的，关闭窗口("关闭窗口时"=退出程序)会把它们连带销毁，从托盘重新打开窗口会 attach 一个全新空 store 上去，同一个进程内命中同一个"水位线过旧"问题，已在 `SyncClient::attachTeamStore()` 里对每次新 attach 的 store 强制清零水位线 + 立即 `syncNow()`，不用等最长 5 分钟的自动同步定时器 | 已完成 |
| **Phase 6d** ✅代码完成，Linux 已验证 | 设置面板其余部分（通用/外观/终端/远程桌面/快捷键/安全与密钥链/关于，`src/app/settings*`）；Linux 打包(AppImage/deb，`cmake/Install.cmake` + `packaging/linux/`)。按你的决定这一轮**只做 Linux**，Windows 安装包整个跳过(没有交叉编译工具链，且更早期 git 历史丢失后确认之前的 Windows 专属代码也没了)。设置面板按"能不能真接上"分层，不是每页平均用力：通用/终端/安全与密钥链的大部分开关(自动启动、默认新建 tab、关闭窗口行为、托盘左键单击、关闭前确认、启动时恢复上次会话、终端字体/配色/光标/回滚行数/选中即复制、保存密码全局开关、SSH agent 转发全局开关)、外观深浅色覆盖、关于页真实版本号+依赖库版本表、安全页主机指纹表(真实数据)都接了真实读写；**仍是 UI 占位、未接生效**：界面语言(无 i18n 基础设施)、自动检查更新与已跳过版本清除(底下 `UpgradeDialog` 是 Phase 9 的纯 mock)、空闲重新解锁(qtkeychain/libsecret 没有"是否已解锁"这个可查询/可强制触发的概念，不是"没写查询方法"能解决的)。**后续单独完成的收尾**：①快捷键页从只读展示升级成真正可改——见下面"快捷键统一化"一行；②外观页"缩放"(只缩放字体，经 `theme::monoFont()`/`headingFont()` 的 `zoomFactor()` 缩放 + `applyStyleSheet()` 里对 QSS `font-size` 声明的一次性正则替换)真正生效了，"改动后需重启应用"、不做实时生效(设置页配了一个"立即重启应用"按钮直接帮用户做这一步——这个应用默认"关闭窗口时"是最小化到托盘，光关窗口不会重新读 QSettings，必须是真的重启进程)；③"信息密度"(紧凑/适中/宽松，本来打算只缩放 `theme::kSpace1/2/3/4/6/8` 间距)做过又撤了——上线后中途还挖出一个真实 bug 并修复(两处调用点`tabitem.cpp`/`tabpreviewpopup.cpp`把 `theme::kSpaceN()` 包成了命名空间作用域的变量，初始化发生在 `main()`之前、`QApplication` 组织/应用名还没配好，把密度设置的内存缓存永久锁死成默认值，不管 QSettings 里存的是什么；已经改成运行时才调用的函数形式修复)，但即使把缩放系数从 ±20% 加大到 ±35%，实测纯间距的可调空间本来就小(最大的 `kSpace8` 也只有 27px)，肉眼依然感知不到差异，用户反馈后判断这个功能价值不够、整个移除了；`theme::kSpaceN()` 保留函数形态(不改回 `constexpr`)纯粹是因为全项目 211 处调用点已经是函数调用写法，改回去成本不对等。**全面 UI 缩放(连面板宽度/窗口尺寸都跟着变)从一开始就没有做**，理由是这类结构性常量现在全项目引用点全是编译期用法，改造成本和"再叠一层缩放在 Qt6 自己已经开的系统级 HiDPI 之上"的视觉错位风险，都明显大于收益，这个项目也已经在 HiDPI 缩放这个话题上踩过真实的坑(`main.cpp` 里那次"强制 Fusion style 导致 1px 发线消失"的记录)——"信息密度"这次的经历(做了、能保存、但感知不到)算是这条判断在更小范围内的又一次验证 | 已完成 |
| **快捷键统一化** ✅代码完成 | 把窗口级(`ShortcutRouter`)/终端复制粘贴(拦截 `QTermWidget` 按键事件)/远程桌面抓取与发送 Ctrl+Alt+Del(交互规格钦定不开放改键)/知识库标准键(`QKeySequence::Save`/`Bold`/`Italic`/`Underline`，后三个从"菜单开着才算数"的临时 action 提升成常驻 action)这 4 套互相独立的机制统一到一个全局 `ShortcutRegistry`(`src/app/shortcutregistry.h/.cpp`)：QSettings 持久化、当场冲突检测(不允许两个动作绑同一个组合键)、运行时改键立即生效(不用重启)。`SettingsShortcutsPage` 从只读表格改成可交互：点按键单元格弹出 `ShortcutCaptureDialog`(录入用 `ShortcutCaptureEdit`，`QKeySequenceEdit` 子类，Backspace 清除绑定/Esc 取消)、冲突时顶部 `ConflictBar` 提示条点名冲突动作、逐条/全部恢复默认、导出当前绑定为 JSON。**已知限制**：Ctrl+1..8(切到第 N 个会话)是结构化数字键模式，故意没有做成 8 个独立可改动作，继续固定展示；远程桌面两条键位维持"不开放改键"的既有约束 | 已完成 |
| **账号与同步页重设计 + 同步冲突处理** ✅代码完成 | 把 `SyncClient` 从"push 遇到冲突直接用服务端版本静默覆盖"升级成真正有冲突感知能力：三个同步分类开关(连接与分组/知识库/团队与消息，`categoryEnabled()`/`setCategoryEnabled()`，接进 `performPull()`/`performKbPull()`/`performTeamsPull()` 各自开头的跳过判断)+ 冲突策略 3 选 1(`ask`/`cloud`/`local`，`conflictPolicy()`)。冲突处理走"事后补确认"而不是设计稿字面的"同步过程中真的暂停"——`performPush()`/`performKbPush()`/`performTeamsPush()` 在冲突条目被服务端版本覆盖之前，先把本机原值(仅"连接"/"知识库文档"/"团队"三级，分组/标签/团队成员没有做，见下面已知限制)存成一份 `SyncClient::ConflictItem`(内含一个捕获了类型化本机快照的 `keepLocal` 闭包，调用时复用该 store 自己现成的 update 方法写回去)；`finishSync()` 里按策略分流：`local` 自动对每条都调 `keepLocal()`，`ask` 发 `conflictsPending` 信号弹新增的 `ConflictDialog`(逐条选"保留云端"/"改回本机" + 全部用云端/全部用本机/应用所选)，`cloud` 什么都不做(等价于原来的静默覆盖行为)。`SettingsAccountPage` 不再是纯复用 `AccountSyncPanel` 的空壳，新增同步分类开关(真实数量)+ 冲突策略选择器，仅登录时可见；管理后台入口打开 Django `/admin/`。**已知限制**：分组/标签/团队成员这三级冲突没有做快照(`ProfileStore` 没有按 id 查单条分组/标签的方法，`TeamStore` 没有通用的改任意成员字段的方法)，继续静默覆盖；"合并"选项不做(服务端 LWW 只在整条记录粒度判断，没有字段级三方合并基线)；"已登录设备表"不做(服务端没有 `Device`/`Session` 模型，登录不收设备名，无法产出"谁在哪台设备改的"这类归因信息)；设计稿的"按修改时间"策略选项跟"以云端为准"在这套服务端实现下永远是同一个结果(服务端 LWW 本来就按时间戳判定)，合并成了同一个选项，没有单独保留 | 已完成 |
| **设置页占位收尾** ✅代码完成 | 逐项核实设置页里剩下的占位控件，只接真正有底层能力的：外观页"界面字体"(`theme::setUiHeadingFontFamily()`，只影响 `headingFont()` 那一路，用 `QFontComboBox` 列真实安装的字体而不是手写候选列表)；安全页"打开审计日志"(`TrustStore` 新增 `listAuditLogEntries()` 查询方法 + 新增 `AuditLogDialog` 只读展示，顺手把旁边"记录指纹变更与凭据读取"这句不准确的文案改成如实的"只记录主机指纹变更事件"——`CredentialStore` 从来没有凭据读取日志这回事)；远程桌面页 16 个控件逐一核实过底层协议客户端封装(`rdpworker.cpp`/`spiceclient.cpp`/`spicesession.cpp`/`spiceview.cpp`/`vncclient.cpp`)，只有 3 个真的有能挂靠的开关：RDP 色深(`FreeRDP_ColorDepth` 本来就在设置、之前硬编码成 32)、SPICE 剪贴板整体开关、SPICE 动态分辨率(agent)开关(后两个原本都是无条件启用，这轮加了能关掉的开关)，全局默认、现读 `QSettings`，不逐个改协议层的 `ConnectParams` 传参链。**已知限制/明确不做**：远程桌面页其余 13 项(网络质量、RDP 音频/驱动器重定向/字体平滑/桌面合成、SPICE 视频编码/USB 自动重定向策略/音频通道、VNC 压缩/仅查看模式、默认缩放、RDP/VNC 剪贴板、切走 tab 暂停渲染、键鼠抓取模式)在当前协议客户端里都没有对应能力，继续 UI 占位，属于单独的 RDP/远程桌面协议层工作，其中 RDPGFX/RFX 动态图形管线(`FreeRDP_SupportGraphicsPipeline` 现在硬编码 `FALSE`)需要实现一整套平行的 GFX 通道回调，也划进这一类；界面语言(无 i18n 基础设施，全项目字符串都是硬编码中文)、空闲重新解锁(qtkeychain/libsecret 没有"是否已解锁"这个可查询/可强制触发的概念)判定为不可行，没有勉强做 | 已完成 |
| **Phase 6e**（原 Phase 6c，含论坛，故意排最后） | 论坛正式启用(模板样式) + 账号管理页正式模板样式；生产环境域名+TLS；账号管理页"已同步设备"列表 | ~1 周 |
| **Phase 7**（按需） | 批量执行、终端分屏(Ctrl+⇧+E/O)、导入向导(~/.ssh/config / Remmina / PuTTY/MobaXterm) | 各自独立，视优先级排 |
| **未纳入路线图** | （无） | — |

## 7. 已知风险 / 待验证项

- **Windows 下的终端 PTY**：`libqtermwidget` 主要面向 Unix（`forkpty`），Windows ConPTY
  支持不成熟，需要单独预研，不放入本路线图（Linux 先行）。
- **RemoteDisplayView 抽象的粒度**：要等 SPICE(Phase 2) 实际写完 display channel 渲染后
  才能确定哪些逻辑真正协议无关，先在 Phase 2 里做，不提前在 Phase 0 空转设计。
- **SSH 跳板机**：假设系统自带 `ssh` 支持 `-J`（OpenSSH 7.3+），多数现代发行版/Windows 10+
  自带 OpenSSH 客户端都满足，不做兼容旧版本的方案。
