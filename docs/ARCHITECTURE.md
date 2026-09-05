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
| **Phase 8**（进行中，UI 由你自己设计） | 终端/SSH 会话内知识库：选中内容右键菜单加"复制/粘贴/保存到知识库/加入现有知识库文档"；仿 [mdnote](../../mdnote) 做一个 Markdown 笔记式的知识库面板，`IconRail` 新增一个入口图标打开；"保存到知识库"= 选中内容复制到剪贴板 + 弹对话框 + 新建一篇 md 文档；"加入现有知识库文档"= 列出已有文档名，选中后打开、用户自己粘贴；知识库内容也要走账号同步体系（服务端需要新增一类"文档"同步资源，语义上比 `SyncProfile` 更接近增量文本内容，落地时要重新评估是否适合直接复用 `sync/` app 的 pull/push 端点，还是单独开一套）。**排在这里是因为你要先设计 UI，UI 定下来再实现内容** | 待细化排期 |
| **Phase 9**（设计稿见 `design/TatoTerm_7/`，排在知识库之后、设置面板/打包之前） | 共享 · 团队 · 消息中心 · 升级：知识库文档三档共享范围(仅自己/团队只读或可编辑/公开只读)；团队(创建/邮箱邀请/搜索加入申请/角色只有管理员与成员/移除与解散二次确认)；消息中心(邀请/申请/共享/系统四类统一收件箱，带动作卡片可就地处理，未读角标，保留 90 天)；应用内自动升级(五态：可升级→下载中→下载完成→安装中→安装完成，支持断点续传+校验、活动会话检查、Linux 包管理器安装场景改显示命令而非自升级)。`IconRail` 再加团队(视图)、消息(弹窗，角标未读数)、升级(弹窗，仅新版本时出现，方块角标)三个入口。团队/共享的后端模型(`Team`/`TeamMembership`/`TeamInvitation`/`TeamJoinRequest`/`DocumentShare`/`Message`)还未设计，落地前需要单独出一份服务端实现计划 | 待细化排期 |
| **Phase 6d** | 设置面板其余部分（通用/外观/终端/远程桌面/快捷键/安全与密钥链/关于）；Linux 打包(AppImage/deb)；Windows 安装包——排在知识库之后 | ~1 周 |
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
