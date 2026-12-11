# TatoTerm 技术架构 & 路线图

跨平台终端 + 远程连接工具（本地终端 / SSH / RDP / SPICE / VNC），单进程常驻托盘，
UI 设计定稿见 `design/TatoTerm 跨平台工具设计/`（下称"设计稿"，方案 3a 为准，2a 为旧方案对比）。

本文档合并了：初版技术选型讨论、SPICE/VNC 范围调整、设计稿（UI 稿 v2 + 尺寸标注 4a +
交互规格 5a）里的结构性约定。账号同步 + 论坛后端（Phase 6，Django + DRF）的代码
**已拆到独立的私有仓库** <https://github.com/potatofamilyli1979/tatoterm-server>，
本仓库不再包含 `server/`；协议与数据模型的说明仍保留在
[`docs/SERVER_ARCHITECTURE.md`](SERVER_ARCHITECTURE.md)。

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
- **无边框窗口的 chrome 是三层：透明边距 → shell → card(`BlueprintFrame`)**。
  最外层是 `WA_TranslucentBackground` 的窗口 + 一圈 `kWindowShadowMargin`（14px）的透明边距，
  **窗口投影就画在这一圈里、由窗口自己的 `paintEvent` 画**（`theme::paintWindowShadow()`）；
  card 的背景来自 QSS（`#sessionWindowCard` / `#DialogCard`），**1px 发线边框由 card 上面那层
  铺满、置顶、鼠标穿透的透明覆盖层画**（`src/app/blueprintframe.h` 里的 `BorderLayer`）。
  三个坑都踩过，前两个是那句"右边缘和下边缘总是显示不出来"，第三个是"KDE 下窗口外多一圈"：
  ① 边框画在顶层窗口（透明边距那一层）上会被 card 的不透明底整个盖掉——Qt 父 widget 先画、
  子 widget 后画，右/下两条边完全落在 card 覆盖的像素内、整条消失，上/左恰好落在边距上
  "看着正常"，位置其实是错的；
  ② 用整数 `QRect` 收一像素的老写法（`adjusted(0,0,-1,-1)`）在 DPR>1 时会把右/下两条线向内挤
  一个**设备**像素，卡片最外那个设备像素留白——这台开发机是 200% 缩放（DPR=2），所以照样看
  不见；正解是**半像素内缩的 `QRectF`**（`theme::paintHairlineBorder()`）；
  ③ **投影不能用 `QGraphicsDropShadowEffect`**：实测（KDE Plasma 6.7 / Wayland / DPR=2）它画的
  阴影**根本不会出现在屏幕上**——离屏 `QWidget::grab()` 里有、真实合成里没有（纯红阴影的对照
  实验：effect 版卡片周围一个红像素都没有，自绘版两万多个；同一台机器上 Qt 6.10.2 却是正常的，
  所以这是 6.11 的行为变化）。
  投影现在由窗口自绘（`theme::paintWindowShadow()`，多层半透明方框叠出
  高斯衰减），绘制范围永远在窗口矩形内，顺带把 Windows 上 effect 脏
  区域越界导致 `UpdateLayeredWindowIndirect` 失败那个绕行（`SessionWindow::syncWindowShadow()`）
  也去掉了，见 `docs/PORTING_WINDOWS.md`。
  ④ **"窗口外侧多出一圈半透明边框"不是我们画的**（2026-10-04 查清）：真凶是 **Kvantum 主题
  引擎**——它是 QStyle，画的窗口阴影落在**窗口自己的绘制区域**里，也就是我们留的那圈透明边距
  上，所以改 `kWindowShadowMargin` 那圈会跟着变宽变窄（24px 是"大边"、10px 是"小边"），看着
  像我们的投影，实那么回事。也是为什么从终端跑测不出来：那里的环境是 `QT_QPA_PLATFORMTHEME=
  qt6ct` + `style=Breeze`，Kvantum 不生效，得从 KDE 菜单启动（或带上 `QT_STYLE_OVERRIDE=
  kvantum`）才会重现。2026-10-20 按用户要求"阴影小一点"，边距与强度再各收一档
  （`kWindowShadowMargin` 24→14、`kWindowShadowStrength` 0.22→0.16，见 `style/theme.h`
  里的注释），这次是明确的观感调整、不是又一次误诊。以后再碰到这类"窗口外多出来的东西"，
  先照这条路查一遍。
  回归测试 `tools/unit-tests/window_border.cpp`：合成探针复现上面①②（画在顶层的两种写法在
  卡边只活下来 48 与 1 个像素、阴影自检也在），再拿真 `FramelessDialog` / 真 `SessionWindow`
  在 DPR 1 / 1.25 / 1.5 / 2 下逐边断言那 1px 真的连到两头。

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
| `proxy` | 每连接各自的代理（SOCKS5 / HTTP CONNECT），存在 `protocolOptions["proxy"]`，密码单独进密钥链；**与跳板机二选一**，见第 9 节 |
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
| **Phase 4** ✅真实主机验证通过 | RDP：FreeRDP3 封装(GDI 软件渲染 + WinPR 等待句柄消息循环)、framebuffer 渲染(desktop 尺寸**由设置页"远程桌面 · RDP · 分辨率"决定**：默认按主屏**逻辑**分辨率请求——HiDPI 上远程文字才是正常大小，本机放大、略糊；另可切回物理分辨率(1:1 最清晰但字偏小)或指定固定尺寸。取舍与实现见 `src/rdp/rdpdesktopsize.h`，决策本身有单元测试 `tools/unit-tests/`。**原来恒按物理像素请求**，2 倍缩放的屏上远程文字只有一半大)、键鼠转发(PC/AT Set-1 扫描码，跟 SPICE 共用同一套 nativeScanCode() 推导)、指针形状渲染(rdpPointer New/Set/Free + freerdp_image_copy_from_pointer_data 解码 XOR/AND 掩码)、基本登录/证书信任(VerifyCertificateEx 一律本次会话接受，不做详情确认 UI)。**未做**：自动重连、RDPGFX 动态图形管线(已关闭，走传统 bitmap/surface-bits 路径)、剪贴板、连接失败的可见 UI 反馈(目前只 qWarning，黑屏无提示，跟 SPICE/VNC 的同名 TODO 一样留给 Phase 5)、**Win8.1+ 才有的服务端 DPI 缩放**(`FreeRDP_DesktopScaleFactor`/`DeviceScaleFactor`：让远端按 200% 渲染，物理分辨率下也能字大且清晰；Win7 服务端不支持，所以没做成选项——一个"看服务端支持不支持"的开关比没有更糟)——留作后续打磨项 | ~2.5–3 周 |
| **Phase 5** ✅代码完成 | 连接生命周期与焦点规则打磨：状态机接上 tab 标记+状态栏；主机指纹变化阻断确认；关窗口逐条确认清单；`ShortcutRouter` 补全远程桌面透传规则 | ~1 周 |
| **Phase 6a** ✅后端骨架完成 | 账号同步 + 论坛后端立项：`server/` 下的 Django + DRF 项目骨架（`accounts`/`sync`/`forum` 三个 app，models+migrations+admin+最基础的 API/视图已跑通，详见 `docs/SERVER_ARCHITECTURE.md`）；Docker Compose 部署配置 | ~2–3 周 |
| **Phase 6b** ✅代码完成，headless 联调通过 | 客户端接入同步：`ProfileStore` 加 `server_id`/`sync_tombstones` 墓碑表(墓碑而非软删，见 profilestore.cpp 注释)；新增 `core/syncclient.h/cpp` 走 `server/` 的 `pull`/`push` 端点，pull/push 双向都做了 last-write-wins 保护(不只 push 侧)；`IconRail` 新入口开 `AccountSyncDialog` 做登录+同步。**已知限制**：服务器地址硬编码(`kServerBaseUrl`)，没有配置 UI，正式接入前要换成真实域名并加设置项 | ~1–1.5 周 |
| **Phase 6c** ✅代码完成，headless 联调通过(注册→验证邮件→验证→网页/客户端登录全走通) | 账号注册 + 邮箱验证：`accounts.User` 改成邮箱登录(`AbstractBaseUser`，不再有 `username`)；注册收集邮箱+手机号+密码(手机号这轮只存，不做短信验证)；`EmailVerificationToken` + `/accounts/verify-email/<uuid:token>/`，验证通过前 `is_active=False` 登录不了；`core/syncclient.cpp`/`AccountSyncDialog` 跟着改成邮箱登录。**已知限制**：邮件发送走可配置 SMTP(`.env.example` 占位)，还没接真实邮件服务商 | ~3–4 天 |
| **Phase 6f** ✅QSS 主题系统落地 | `design/TatoTerm_知识库/design/qt/` 那套 QSS 落地包接入：`assets/qss/tatoterm-{light,dark}.qss` + `theme::applyStyleSheet()`(随系统深浅切换)；`theme::styleButton()` 改成设 `variant` 动态属性而不是拼 QSS 字符串，`styleLineEdit()`/`styleComboBox()` 删除(全局规则覆盖，不用逐控件调用)；`TitleBar`/`IconRail`/`GroupPanel`/`HostTable`/`DetailPanel`/`StatusBar`/`Segmented`/`RemoteToolbar` 等共享容器按设计稿 objectName 表改名，接掉各自原来手写的局部 QSS。**实测踩过一次坑并修复**：QSS 裸 `QWidget` 选择器设 `background`/`color` 会让本地终端(`QTermWidget`)内部没输出过内容的区域变成主题背景色(这个项目 Phase 0 就踩过一次同一个坑)，已改成裸 `QWidget` 只留字体声明，默认背景/文字色交给 `QPalette`。**已知限制**（原①已修复，见下方追记）：①~~没有打包真实字体文件，Barlow/IBM Plex Mono 走系统兜底字体~~（Barlow Condensed 已随包分发；2026-09-13 起**中文字体（未来荧黑压缩体）也随包分发并成为默认**，见 `assets/fonts/README.md`——二进制因此从 8.1MB 涨到 17.0MB，压缩论证与 OFL 合规都在那份里）；②自绘 tab 条(`TabBar`/`TabItem`)和分组树(`GroupPanel` 内部的 `FilterRow`)是这个项目更早期就选择的完全自绘实现，不是原生 `QTabBar`/`QTreeView`，设计稿里对应那几条 QSS 规则(`QTabBar::tab`、`#GroupPanel QTreeView::item`等)天然不会命中，不是遗漏。**追记（深色模式动态切换）**：`QStyleHints::colorScheme()` 在 `QT_QPA_PLATFORMTHEME=qt6ct` 下失效（恒返回 `Unknown`），改用新增的 `style/colorschemewatcher.h/.cpp` 直接查询 `org.freedesktop.portal.Desktop` 的 D-Bus 接口；`theme::bg()/surface()/text()` 从头文件里的静态常量改成读一个动态标志位的函数；新增 `theme::styleDynamic(QWidget*, lambda)`，把所有本地拼颜色字符串的调用点（约 20 处：`m_card`、`ConnectionDialog`/`QuickConnectDialog`/`CloseSessionsDialog` 背景、IconRail 各按钮等）都改成随主题切换自动重跑，原先"切到浅色某按钮变白底白字看不见"一类的问题已解决 | ~1 天 |
| **Phase 8** ✅代码完成，UI 由你自己设计（8a/8b 两轮） | 终端/SSH 会话内知识库：选中内容右键菜单"复制/粘贴/保存到知识库/加入现有知识库文档"；Markdown 笔记式知识库面板(`src/knowledgebase/`)，`IconRail` 新增入口；本地 JSON sidecar 存储(`KbDocumentStore`)，源码/所见即所得双模式编辑器。同步部分见 Phase 8c(当时评估之后决定不复用 `sync/` app，新开 `server/knowledgebase/`，理由见那一行) | 已完成 |
| **Phase 9** ✅代码完成，设计稿见 `design/TatoTerm_7/` | 共享 · 团队 · 消息中心 · 升级——UI + 交互 shell：知识库文档三档共享范围(仅自己/团队只读或可编辑/公开只读，`ShareDialog`)；团队(创建/邮箱邀请/搜索加入申请/角色只有管理员与成员/移除与解散二次确认，`src/team/`)；消息中心(邀请/申请/共享/系统四类统一收件箱，带动作卡片可就地处理，未读角标，`src/messages/`)；应用内自动升级(五态状态机，`UpgradeDialog`，仍是 mock：版本号/更新说明写死，不发真实网络请求)。`IconRail` 加了团队(视图)、消息(弹窗，角标未读数)、升级(弹窗，仅"可升级"态出现)三个入口。这一轮团队/消息数据还是纯内存模拟，真实后端同步见下面 Phase 8c | 已完成 |
| **Phase 8c** ✅代码完成，本地/远端联调通过 | 知识库 + 团队/消息 接上真实账号同步，把 Phase 8/Phase 9 的"纯本地"/"纯内存模拟"换成真正跨设备同步：服务端新增 `server/knowledgebase/`、`server/teams/` 两个 app，沿用 `sync` app 那套 UUID 主键 + `updated_at`(LWW) + `deleted_at`(墓碑) + pull/push 骨架，`team_memberships` 额外加了一层权限校验(自己只能翻转 `pending_invite→active`/退出，改别人的 `role`/`status` 要求当前用户是该团队 admin)；客户端 `KbDocumentStore`/`TeamStore`/`MessageStore` 照抄 `ProfileStore` 的 `*ChangedSince()`/`applyRemote*()`/`pendingTombstones()` 一整套接进 `SyncClient::syncNow()`；知识库贴图路径顺带从绝对路径改成相对路径(`attachments/<docId>/`)才能跨设备同步。**已知限制**：①邀请未注册邮箱只落库、不真发邮件；②知识库共享仍是整篇覆盖式 LWW，没有逐段合并；③`TeamStore`/`MessageStore` 依然是纯内存、没有本地持久化文件(不像知识库落盘)——这意味着它们完全依赖每次真正拿到手的 pull 结果重建，早期版本对这一点处理不当，连续踩过两个坑并修复：一是团队/消息的同步水位线(`sync/teamsLastSyncedAt`)当时被错误地持久化到 `QSettings`，导致进程重启后带着"上次同步到几点"的旧水位线去发增量 pull、对着重启后清空的内存表要不到已经同步过的数据，看起来像"团队没保存"，已改成 `SyncClient::m_teamsWatermarkMs` 纯内存字段、每个新进程强制一次全量 pull(见 `syncclient.h` 类注释)；二是 `TeamStore`/`MessageStore` 实际上是随 `ConnectionManagerView`(进而随 `SessionWindow`)的生命周期 new 出来的，关闭窗口("关闭窗口时"=退出程序)会把它们连带销毁，从托盘重新打开窗口会 attach 一个全新空 store 上去，同一个进程内命中同一个"水位线过旧"问题，已在 `SyncClient::attachTeamStore()` 里对每次新 attach 的 store 强制清零水位线 + 立即 `syncNow()`，不用等最长 5 分钟的自动同步定时器 | 已完成 |
| **Phase 6d** ✅代码完成，Linux 已验证 | 设置面板其余部分（通用/外观/终端/远程桌面/快捷键/安全与密钥链/关于，`src/app/settings*`）；Linux 打包(AppImage/deb，`cmake/Install.cmake` + `packaging/linux/`)。按你的决定这一轮**只做 Linux**，Windows 安装包整个跳过(没有交叉编译工具链，且更早期 git 历史丢失后确认之前的 Windows 专属代码也没了)。设置面板按"能不能真接上"分层，不是每页平均用力：通用/终端/安全与密钥链的大部分开关(自动启动、默认新建 tab、关闭窗口行为、托盘左键单击、关闭前确认、启动时恢复上次会话、终端字体/配色/光标/回滚行数/选中即复制、保存密码全局开关、SSH agent 转发全局开关)、外观深浅色覆盖、关于页真实版本号+依赖库版本表、安全页主机指纹表(真实数据)都接了真实读写；**仍是 UI 占位、未接生效**：界面语言(无 i18n 基础设施)、自动检查更新与已跳过版本清除(底下 `UpgradeDialog` 是 Phase 9 的纯 mock)、空闲重新解锁(qtkeychain/libsecret 没有"是否已解锁"这个可查询/可强制触发的概念，不是"没写查询方法"能解决的)。**后续单独完成的收尾**：①快捷键页从只读展示升级成真正可改——见下面"快捷键统一化"一行；②外观页"缩放"(只缩放字体，经 `theme::monoFont()`/`headingFont()` 的 `zoomFactor()` 缩放 + `applyStyleSheet()` 里对 QSS `font-size` 声明的一次性正则替换)真正生效了，"改动后需重启应用"、不做实时生效(设置页配了一个"立即重启应用"按钮直接帮用户做这一步——这个应用默认"关闭窗口时"是最小化到托盘，光关窗口不会重新读 QSettings，必须是真的重启进程)；③"信息密度"(紧凑/适中/宽松，本来打算只缩放 `theme::kSpace1/2/3/4/6/8` 间距)做过又撤了——上线后中途还挖出一个真实 bug 并修复(两处调用点`tabitem.cpp`/`tabpreviewpopup.cpp`把 `theme::kSpaceN()` 包成了命名空间作用域的变量，初始化发生在 `main()`之前、`QApplication` 组织/应用名还没配好，把密度设置的内存缓存永久锁死成默认值，不管 QSettings 里存的是什么；已经改成运行时才调用的函数形式修复)，但即使把缩放系数从 ±20% 加大到 ±35%，实测纯间距的可调空间本来就小(最大的 `kSpace8` 也只有 27px)，肉眼依然感知不到差异，用户反馈后判断这个功能价值不够、整个移除了；`theme::kSpaceN()` 保留函数形态(不改回 `constexpr`)纯粹是因为全项目 211 处调用点已经是函数调用写法，改回去成本不对等。**全面 UI 缩放(连面板宽度/窗口尺寸都跟着变)从一开始就没有做**，理由是这类结构性常量现在全项目引用点全是编译期用法，改造成本和"再叠一层缩放在 Qt6 自己已经开的系统级 HiDPI 之上"的视觉错位风险，都明显大于收益，这个项目也已经在 HiDPI 缩放这个话题上踩过真实的坑(`main.cpp` 里那次"强制 Fusion style 导致 1px 发线消失"的记录)——"信息密度"这次的经历(做了、能保存、但感知不到)算是这条判断在更小范围内的又一次验证 | 已完成 |
| **快捷键统一化** ✅代码完成 | 把窗口级(`ShortcutRouter`)/终端复制粘贴(拦截 `QTermWidget` 按键事件)/远程桌面抓取与发送 Ctrl+Alt+Del(交互规格钦定不开放改键)/知识库标准键(`QKeySequence::Save`/`Bold`/`Italic`/`Underline`，后三个从"菜单开着才算数"的临时 action 提升成常驻 action)这 4 套互相独立的机制统一到一个全局 `ShortcutRegistry`(`src/app/shortcutregistry.h/.cpp`)：QSettings 持久化、当场冲突检测(不允许两个动作绑同一个组合键)、运行时改键立即生效(不用重启)。`SettingsShortcutsPage` 从只读表格改成可交互：点按键单元格弹出 `ShortcutCaptureDialog`(录入用 `ShortcutCaptureEdit`，`QKeySequenceEdit` 子类，Backspace 清除绑定/Esc 取消)、冲突时顶部 `ConflictBar` 提示条点名冲突动作、逐条/全部恢复默认、导出当前绑定为 JSON。**已知限制**：Ctrl+1..8(切到第 N 个会话)是结构化数字键模式，故意没有做成 8 个独立可改动作，继续固定展示；远程桌面两条键位维持"不开放改键"的既有约束 | 已完成 |
| **账号与同步页重设计 + 同步冲突处理** ✅代码完成 | 把 `SyncClient` 从"push 遇到冲突直接用服务端版本静默覆盖"升级成真正有冲突感知能力：三个同步分类开关(连接与分组/知识库/团队与消息，`categoryEnabled()`/`setCategoryEnabled()`，接进 `performPull()`/`performKbPull()`/`performTeamsPull()` 各自开头的跳过判断)+ 冲突策略 3 选 1(`ask`/`cloud`/`local`，`conflictPolicy()`)。冲突处理走"事后补确认"而不是设计稿字面的"同步过程中真的暂停"——`performPush()`/`performKbPush()`/`performTeamsPush()` 在冲突条目被服务端版本覆盖之前，先把本机原值(仅"连接"/"知识库文档"/"团队"三级，分组/标签/团队成员没有做，见下面已知限制)存成一份 `SyncClient::ConflictItem`(内含一个捕获了类型化本机快照的 `keepLocal` 闭包，调用时复用该 store 自己现成的 update 方法写回去)；`finishSync()` 里按策略分流：`local` 自动对每条都调 `keepLocal()`，`ask` 发 `conflictsPending` 信号弹新增的 `ConflictDialog`(逐条选"保留云端"/"改回本机" + 全部用云端/全部用本机/应用所选)，`cloud` 什么都不做(等价于原来的静默覆盖行为)。`SettingsAccountPage` 不再是纯复用 `AccountSyncPanel` 的空壳，新增同步分类开关(真实数量)+ 冲突策略选择器，仅登录时可见；管理后台入口打开 Django `/admin/`。**已知限制**：分组/标签/团队成员这三级冲突没有做快照(`ProfileStore` 没有按 id 查单条分组/标签的方法，`TeamStore` 没有通用的改任意成员字段的方法)，继续静默覆盖；"合并"选项不做(服务端 LWW 只在整条记录粒度判断，没有字段级三方合并基线)；"已登录设备表"不做(服务端没有 `Device`/`Session` 模型，登录不收设备名，无法产出"谁在哪台设备改的"这类归因信息)；设计稿的"按修改时间"策略选项跟"以云端为准"在这套服务端实现下永远是同一个结果(服务端 LWW 本来就按时间戳判定)，合并成了同一个选项，没有单独保留 | 已完成 |
| **知识库文档字体统一 + 可配置** ✅代码完成 | 用户反馈"普通模式和源码模式使用的字体不一样"：普通模式(所见即所得，`NormalTextEdit`)自己没有 `font-family`，顺着 QSS 顶部那条 `QWidget` 规则用了界面字体(Barlow Condensed 14px)，源码模式(`QPlainTextEdit`)写死 `"IBM Plex Mono", monospace 12px`，同一个文档切一下模式就换一副面孔、字号也跟着变。修法是把这几处收敛到 QSS 里**同一条**声明(`assets/qss/tatoterm-light.qss` 的 `#EditorSource, #EditorPreview, #KbSharedBody { … }`，深色主题那两条各自只覆盖 background)，再新增"设置 · 外观 · 文档字体"这一项：`theme::setUiDocumentFontFamily()`(QSettings 键 `appearance/documentFontFamily`，空 = 未设置) + `theme::applyDocumentFontOverride()` 在 `applyStyleSheet()` 里按用户选择改写那一条 `font-family`(正则锚定 `#EditorSource,` 开头的那个选择器列表——**只锚开头、不写死整条列表**，以后往这组里再加一个 objectName 不用改正则；找不到时只有用户真的选过才 qWarning，避免"设置点了没反应"这种静默失效)。**默认值就是改动之前源码模式那套**，所以"统一"这一步本身不改源码模式观感，只是把普通模式拉过来；`theme::defaultDocumentFontFamily()` 用 `QFontInfo` 把默认首选族 "IBM Plex Mono" 解析成本机实际命中的族名，给设置页下拉框当初始选中项(否则会显示一个本机装不上的族名)。跟界面字体/中文字体一样是"改动后需重启应用"。**范围**：文档正文那几处都算——编辑器两个模式 + 团队共享那一边的只读正文(`sharedkbview.cpp` 给 `QTextBrowser` 挂上 objectName `KbSharedBody`，跟两个编辑器共用同一条声明)，同一篇文档换个模式/入口看字体不再变。验证：新增 `tools/unit-tests/document_font.cpp`(default/chosen 两个进程模式，断言三处在真控件上拿到同一套族名与字号、设置项生效、界面字体那条 Barlow 声明没被带偏) | 已完成 |
| **账号昵称/头像改成实时刷新** ✅代码完成 | 用户反馈"账号与同步，昵称和头像功能，并不能实时更新，应用退出，再次启动才会生效"。根因：`SyncClient` **只在登录/恢复会话那一次**拉过 `/api/me/`(昵称/头像/用户 id)，进程起来之后就再也不拉了；而昵称和头像是在**网页**账号管理页改的(客户端只有"已同步设备"/"管理后台"两个跳浏览器的入口，没有编辑界面)，所以改完必须重启应用。两处修：① 新增 `SyncClient::refreshProfile()`(未登录空操作、失败静默)，"每轮同步开头"(`beginPullChain()`——`syncNow()` 现在唯一的入口，"立即同步"和 5 分钟一次的自动同步都走它)与"账号面板显示出来时"(`AccountSyncPanel::showEvent()`)各调一次；② `/api/me/` 现在每轮同步都要走，而 access token 只有 30 分钟寿命，`fetchProfile()` 遇到 401 会先 `refreshAccessToken()` 再重试一次(新增的 `isRetryAfterRefresh`)，不然进程跑过半小时之后这条刷新永远静默失败、用户看到的还是"改了没用"。头像**每次都重新下载**(不复用 URL 去重)：服务端换头像是覆盖同名文件(`accounts/models.py` 的 `avatar_upload_path`)，URL 根本不变，按 URL 跳过下载就等于换不了头像。顺带把 `login()`/`restoreSession()` 里"先 fetchProfile 再 syncNow"的写法收进 `beginPullChain()`——那个顺序原本是为了 teams pull 落地时 `currentUserId()` 已就位(`applyTeamsPayload()` 判断 isMe)，现在由同步链自己保证，不必每个调用点各写一遍。验证：新增 `tools/unit-tests/profile_refresh.cpp`(QTcpServer 假服务端，17 项断言全过：登录基线、syncNow 重新拉且头像 URL 不变也重新下、refreshProfile、面板 show() 触发刷新、token 过期自动换+重试) | 已完成 |
| **同步的四类数据也实时落到界面** ✅代码完成 | 接着上一行问"同步的其他项目(连接、知识库、团队)是不是也实时更新的"，查下来四类链的机制并不一样，缺口在两处：① **连接**(`ProfileStore`)根本不是 QObject、没有任何变更信号，`ConnectionManagerView` 只在本地新建/编辑后才刷新，另一台设备/网页加的连接要等用户手动改一次列表或重启窗口才出现——修成在 `syncFinished` 里调现成的 `refreshAll()`(它就是为"数据变了但不是本类自己改的"准备的入口，内部重读分组计数/主机列表/详情面板并保留选中行)；② **团队/消息/知识库**三个 store 的 `applyRemote*()` 有意不逐条 emit(一次 pull 可能几百条，逐条发信号会让列表重建 N 次)，但**整批落地后也没有补发**，于是"远端新建的团队/别人发来的消息"在已经打开的界面上不会出现、左栏未读角标也不变——给三个 store 各加 `notifyRemoteChangesApplied()`，`SyncClient` 在 `applyKbDocumentsPayload()`/`applyTeamsPayload()` 整批结束后调一次，**并且只在真的落地了至少一条时才发**(不然每 5 分钟一轮的自动同步会白白重建列表、把用户正在看的选中态/滚动位置顶掉)。同时补上知识库**打开中的那篇**：`KbEditorView::refreshFromStoreIfUnmodified()` 在本地没有未保存改动、且 store 里那份更新过时才重载正文(`m_dirty` 为真就什么都不做，远端版本不许盖掉用户正在写的东西)，由 `KbView::refresh()` 调——不补的话另一台设备改完的正文要重开这篇文档才看得到。**已知限制**：远端把当前打开的文档删掉时编辑器不清空(只从列表消失)，留着让用户还能拷走屏幕上的内容。验证：新增 `tools/unit-tests/sync_refresh.cpp`(真 `ConnectionManagerView` + 假服务端，21 项断言全过：远端连接自己出现在主机列表、团队/消息/文档信号与数据、无变化那轮不发信号、打开中的文档跟着更新且不覆盖未保存改动、列表增量出现)，并已实测"把四处新接线临时注释掉重跑，对应断言确实报失败"；`profile_refresh.cpp` 改用共享的 `tools/unit-tests/fakesyncserver.h`，17 项断言仍全过 | 已完成 |
| **同步 push 因"id 属于别的账号"整条链 500** ✅代码完成 | 用户反馈"通知，提示一个待同步的条目，但点立即同步报错"，服务端日志给出 `psycopg2.errors.UniqueViolation: duplicate key value violates unique constraint "sync_syncprofile_pkey"`，`DETAIL: Key (id)=(4dc051f9-…) already exists`（`POST /api/sync/push/` → 500）。根因：本机换过账号，本地连接还留着**上一个账号分配的那个 UUID**；服务端按 `owner=request.user` 查 id 查不到它（那条记录真的存在、但属于另一个账号）→ 当新记录 INSERT → 撞主键。修法是两端：① 服务端 `sync/api.py`/`knowledgebase/api.py` 的 push 改成**不带 owner 过滤**地查 id，查到是别人的就丢进响应的 `rejected` 明确拒收（这一条不写、也不 500，同一批里其它记录照常写入）——跟 `teams/api.py` 早就有的做法对齐，但**不能"偷偷换一个 id 写进去"**：客户端是按"我发上去的那个 id"回写本地 `server_id` 的，换了就对不上、下一轮又会当新记录再写一遍，每轮同步在服务端多一份副本；② 客户端 `SyncClient::performPush()` 收到 `rejected` 后调 `ProfileStore::forgetServerId()`，清掉本地那条的 `server_id` 并把 `updated_at` 顶到水位线之后（**只清 server_id 不够**——它会落到水位线之下、下一轮根本不会被选中重推，这条连接就静默地再也同步不上去了），下一轮以一个全新的 UUID 重新推上去，服务端那条属于别人的记录一个字都不动。知识库那侧只记日志、不做自愈（文档的 id 同时是服务端主键、本地 sidecar 名和正文文件名 `<id>.md`，换 id 等于把这篇文档在本机重建一遍）。顺带补上"同步失败只看得到 HTTP 500"的诊断：`syncclient.cpp` 新增 `failedReplyMessage()`（按 DRF 的 `{"detail": …}`/字段错误 JSON 取可读原因，取不到退回 `errorString()`，截 300 字），六个失败分支各自 `qWarning("[sync] <阶段> 失败: …")` + `finishSync(false, message)`——正是这条日志才定位到上面的根因。验证：新增 `server/sync/tests.py`（3 项断言：别人名下的 id → 200 + `rejected` 且别人的行一个字没动；同批里夹着冲突 id 时其它记录照常写入；自己的记录照常 upsert"没修过头"）与 `server/knowledgebase/tests.py`（2 项，同一个 bug 的另一处），两边都实测"临时把代码改回旧写法、对应断言确实报错"；`tools/unit-tests/sync_refresh.cpp` 加 4 项断言（本地先带一个坏 server_id → 收到 rejected 后清空 → 下一轮换成新 UUID 推上去、记录还在），假服务端 `fakesyncserver.h` 相应开始按真服务端的样子回 `applied`/`rejected`。**踩到的测试坑**：`tools/build_against_app.sh` 链接的是构建目录里**已有**的目标文件，改了 app 源码没重新 `cmake --build build` 的话，测试跑的仍旧代码（这次的症状是"改了客户端却一点用都没有"）。 | 已完成 |
| **左栏"升级"图标点一下开出两个窗口** ✅代码完成 | 用户反馈"点击左侧栏的升级按钮，弹出两个升级窗口"。先取现场（临时探针：真 `ConnectionManagerView` + 假 releases 服务端，点一下数 `QApplication::topLevelWidgets()`），结论是**点一次只有一个**，但**连点两下**（双击，或者第一下看着像没反应又点了一下）会开出**两个几何位置完全相同**的窗口——第二个严丝合缝盖在第一个上面，用户看到的是"点了没反应"，任务栏/窗口列表里却是两个，关掉上面那个后面还冒出一个。根因：升级窗口有三个入口，以前三处各自 `new UpgradeDialog`，谁也没做"已经开着就提到前面"——① 左栏图标（`ConnectionManagerView::openUpgradeDialog`）；② 设置 · 关于页的"检查更新"（收到 `updateAvailable(user=true)` 之后）；③ 消息中心系统消息上的"查看并升级"（最终转到 ①）。改法：新增 `UpgradeDialog::present(info, parent)`，用 `static QPointer<UpgradeDialog>` 记住当前那一个——同一版本就 `raise()+activateWindow()`（"跳过此版本"的连接也从两个入口收进这里，行为本来就一样），不同版本（中途又发了一版）先删旧的再开新的，三个入口全部改走它。**注意 `WA_DeleteOnClose` + `QPointer` 让关掉之后自动置空**，所以"开过一次就再也打不开"这种把单实例写坏的情况不会出现（测试里专门钉了这条）。验证：新增 `tools/unit-tests/upgrade_window.cpp`（15 项断言：没版本时图标隐身 → 查到后出现 → 点一次 1 个窗口 → 再点仍是同一个对象 → 关于页那条入口也不多开 → 开到一半换版本要跟着换 → 关掉后还能再打开），并且**反过来验过它钉得住**：先编测试、不重编应用（链接到旧目标代码）跑一遍，正好重现 2 个/3 个窗口的现象，重编应用后全过。 | 已完成 |
| **远程桌面设置页补齐** ✅代码完成，VNC/SPICE 已用真实服务端验证 | 把远程桌面页 13 个占位控件里的 8 个接上真实实现。通用四项落在共享基类 `RemoteDisplayView`：默认缩放(新增 `frameRect()`，**paintEvent 和两个坐标换算函数都必须走它**，三处不一致画面就会和点击位置错开)、剪贴板三态(新增 `remotedisplay/clipboardpolicy.h`，两个方向分开判)、切走 tab 时暂停渲染(连接不断、协议照常收帧，只是不重绘)、键鼠抓取模式(“仅全屏时”还要 `SessionWindow` 在进出全屏时推一把——进全屏时焦点多半已经在画面上，不会再来一次 `focusInEvent`)。VNC：压缩档(`appData.encodingsString`/`compressLevel`/`qualityLevel`，握手前设)、仅查看模式、剪贴板(从零加，`GotXCutText` + `SendClientCutTextUTF8`)。SPICE：视频编码首选(是**偏好**不是命令，服务端不支持就不生效)、USB 重定向策略(关闭/询问/自动)、剪贴板从"整体开关"升级成真三态(agent 的 grab/request 本来就分方向，早先"不能拆成单向"的判断是看错了)。**验证方式**：VNC 连 QEMU 内建的 VNC 服务端，证据从**网线**上取——写了个 RFB 解析代理夹在中间，直接看 SetEncodings 报了什么、KeyEvent/PointerEvent/ClientCutText 有没有上线，入向剪贴板由代理**注入**一条 ServerCutText 来验(QEMU 没有客户机在跑，不会主动发)；14 项断言全过。SPICE 连 QEMU 的 SPICE 服务端，回读 spice-gtk 的 GObject 属性(不是回读我们自己的 QSettings，那等于自己验自己)。这一验抓到一个自己造的 bug：USB 策略选"关闭"时只关 session 的 `enable-usbredir` 不够，spice-gtk 照样把设备管理器给你，`isUsbRedirectionAvailable()` 仍是 true、USB 对话框照开照列设备、点了却什么都不发生。**没做的 5 项全部是 RDP**(网络质量/音频重定向/驱动器重定向/字体平滑/桌面合成)加 RDP 剪贴板：卡的不是实现(前三项各是一行 `freerdp_settings_set_*`)，是**没有 RDP 服务端可验**。`freerdp-shadow-x11` 能把当前 X 桌面共享成 RDP，装它要 sudo；用户 2026-09-11 决定先不做。不在真实服务端上验就交，就是重复"跟随 cd"那次的错误(只在开发机上验、结论完全错) | 已完成 |
| **设置页占位收尾** ✅代码完成 | 逐项核实设置页里剩下的占位控件，只接真正有底层能力的：外观页"界面字体"(`theme::setUiHeadingFontFamily()`，只影响 `headingFont()` 那一路，用 `QFontComboBox` 列真实安装的字体而不是手写候选列表)；安全页"打开审计日志"(`TrustStore` 新增 `listAuditLogEntries()` 查询方法 + 新增 `AuditLogDialog` 只读展示，顺手把旁边"记录指纹变更与凭据读取"这句不准确的文案改成如实的"只记录主机指纹变更事件"——`CredentialStore` 从来没有凭据读取日志这回事)；远程桌面页 16 个控件逐一核实过底层协议客户端封装(`rdpworker.cpp`/`spiceclient.cpp`/`spicesession.cpp`/`spiceview.cpp`/`vncclient.cpp`)，只有 3 个真的有能挂靠的开关：RDP 色深(`FreeRDP_ColorDepth` 本来就在设置、之前硬编码成 32)、SPICE 剪贴板整体开关、SPICE 动态分辨率(agent)开关(后两个原本都是无条件启用，这轮加了能关掉的开关)，全局默认、现读 `QSettings`，不逐个改协议层的 `ConnectParams` 传参链。**这一段后来被推翻了一半，见下面"远程桌面设置页补齐"一行**——"当前协议客户端里没有对应能力"这个判断对当时的封装是成立的，但 FreeRDP/libvncclient/spice-gtk 本身都有对应能力，13 项里有 8 项后来接上了；RDPGFX/RFX 动态图形管线(`FreeRDP_SupportGraphicsPipeline` 现在硬编码 `FALSE`)需要实现一整套平行的 GFX 通道回调，仍然划在单独的协议层工作里；界面语言(无 i18n 基础设施，全项目字符串都是硬编码中文)、空闲重新解锁(qtkeychain/libsecret 没有"是否已解锁"这个可查询/可强制触发的概念)判定为不可行，没有勉强做 | 已完成 |
| **Phase 6e** 🔶部分完成 | 已完成(论坛以外的部分)：**网页模板正式样式**——`server/static/css/design-system.css` 是从 `design/TatoTerm_7/_ds/` 原样拷来的设计系统(不要在那份里改，设计稿更新要能直接覆盖回去)，网页端自己的补充(Barlow 字体 @font-face、页面骨架、Django 表单/消息条样式)全在 `server/static/css/site.css`；账号相关 6 个模板重做(登录/注册/待验证/重发验证/改密码统一成窄卡片，账号管理页分资料卡 + 设备表)。**账号管理页"已同步设备"列表**——新增 `accounts.Device` + `/api/devices/heartbeat/`(客户端每次同步开头上报) + `DeviceNotRevoked` 权限类(撤销后 sync/kb/teams 三处端点一律 403 `device_revoked`，客户端认这个 detail 清登录态)，详见 `docs/SERVER_ARCHITECTURE.md` 4.1 节。顺带补掉 Phase 6b 记的已知限制：**服务器地址可配置**(QSettings `sync/serverUrl` 覆盖 `kDefaultServerBaseUrl`，设置页可改，改完先退登录)——这是**过渡手段**，注册正式域名后会把域名写回常量、这一行可以去掉。**仍未做**：①论坛正式启用(模板样式)——按你的决定这一轮跳过，`base.html` 里论坛入口已注释掉(路由一直是通的，要启用把那行取消注释即可)；②**生产环境域名 + TLS**——卡在还没有域名，没有域名就签不了证书，`server/nginx/tatoterm.conf` 现在只处理明文 HTTP；③账号管理页只有网页版，客户端设置页给的是一个跳浏览器的入口(理由见 `settingsaccountpage.cpp` 的注释) | ~1 周 |
| **SSH 远程文件管理（SFTP 面板）**（已实现：浏览 / 文件操作 / 跟随 cd / 传输队列 / 续传 / 编辑回传） | 会话内嵌的远程文件管理器，跟终端在同一个 tab 里分栏。设计稿 `design/TatoTerm_9a/`，QSS 落地包在 `design/TatoTerm_9a/design/qt/`。形态和实现细节见下面第 9 节。**前置决定：SSH 要不要整体换成 libssh**，排期前先查证 Windows 的 OpenSSH 支不支持 ControlMaster | 未估 |
| **团队远程协助** 🔷设计稿 | 团队成员之间邀请远程协助：被协助方**逐个 tab** 勾选要共享的会话（本地终端/SSH/RDP/SPICE/VNC），协助方在自己的 TatoTerm 里以新 tab 看到并（视权限）操作。核心选择：**协助方不连目标机、不拿任何凭据**——终端走字节管道、远程桌面走画面转播，都由服务端的 WS 中继转发；录制/回放做成可选项。详细设计（含服务端 `assist` app、Redis/ASGI 改造、WS 协议、分阶段验收）见 [`docs/REMOTE_ASSIST.md`](REMOTE_ASSIST.md) | P1 约 1.5–2 周 |
| **Phase 7**（按需） | 批量执行、终端分屏(Ctrl+⇧+E/O)、导入向导(~/.ssh/config / Remmina / PuTTY/MobaXterm) | 各自独立，视优先级排 |
| **未纳入路线图** | （无） | — |

## 7. 已知风险 / 待验证项

- **Windows 下的终端 PTY**：`libqtermwidget` 主要面向 Unix（`forkpty`），Windows ConPTY
  支持不成熟，需要单独预研，不放入本路线图（Linux 先行）。详细的 Windows/macOS 移植
  风险清单见第 8 节。
- **RemoteDisplayView 抽象的粒度**：要等 SPICE(Phase 2) 实际写完 display channel 渲染后
  才能确定哪些逻辑真正协议无关，先在 Phase 2 里做，不提前在 Phase 0 空转设计。
- **SSH 跳板机**：假设系统自带 `ssh` 支持 `-J`（OpenSSH 7.3+），多数现代发行版/Windows 10+
  自带 OpenSSH 客户端都满足，不做兼容旧版本的方案；但"自带"在 Windows 上不总是成立，
  见第 8 节 SSH 客户端可用性那条。

## 8. Windows/macOS 移植评估（尚未立项，先记风险，供以后排期参考）

这一轮(2026-09)在讨论要不要移植时对代码库做过一次实际核实(不是凭印象判断)，按风险
从高到低记录，供真正立项时参考，现在不动代码：

- **QTermWidget 本身的 Windows PTY 支持(决定性风险，已核实现状，还没有能直接用的稳定版本)**：
  TatoTerm 自己的代码里完全没有 `forkpty`/PTY 相关逻辑(`src/terminal/*.cpp` 只是实例化
  `QTermWidget`)，风险全部在这个 vendored 库(`lxqt/qtermwidget`，Konsole 的 fork)身上。
  直接读过上游源码确认：`lib/kpty.cpp` 现在无条件调用 POSIX 的 `::openpty()`，没有任何
  `#ifdef Q_OS_WIN`/ConPTY 分支——不管 TatoTerm 用哪种模式(`startShellProgram()` 起真
  子进程，还是下面提到的 `startTerminalTeletype()` 不起子进程)，两条路最终都要经过这个
  `Pty`/`kpty.cpp`，在 Windows 上现在都编译不过。**好消息**：上游有一个现成的、还没合并
  的 PR——[lxqt/qtermwidget#578](https://github.com/lxqt/qtermwidget/pull/578)，从
  KDE Konsole 自己已经落地的 Windows 实现反向移植过来(MIT 协议，15 个 commit，改了
  PTY 抽象层加 ConPTY 后端、history 系统禁用 BlockArray 换成普通文件 IO、Session 收尾
  逻辑分 Windows/Unix 两条路)。**没有合并**——维护者 tsujan 明确回复"LXQt 没有精力维护
  Windows"，不是代码质量问题(另一个贡献者 KangLin 已经 review 通过)。这意味着 TatoTerm
  如果真要上 Windows，大概率要基于这个分支自己 vendor/fork 一份，而不是等上游合并，需要
  先评估这个分支的实际成熟度(有没有 CI、有没有真实用户跑过)。
- **架构层面的另一个选择(现在优先级已经降低，见下面 sshpass 那条的更新)：SSH 换成直连
  libssh，绕开子进程但绕不开 PTY**：翻过一个类似
  项目([qsshterm](https://github.com/softengineer/qsshterm)，同样基于 qtermwidget，
  Qt5)才确认到 `QTermWidget` 还有一个没被 TatoTerm 用到的模式——
  `startTerminalTeletype()`：不 fork 任何子进程，仅让终端模拟器"空转"，通过
  `sendData(const char*,int)` 信号把用户敲的字节转发给外部(比如一个 libssh 打开的
  channel)，外部收到远端数据后写回 `getPtySlaveFd()` 拿到的 pty 从端 fd。qsshterm 正是
  用这个模式 + libssh 直接实现 SSH(`src/qlibssh.h`/`qsshterm.cpp`)，完全不 spawn 系统
  `ssh` 命令。**这条路能同时解决两个 Windows 专属问题**：① 不需要用户机器上有
  `ssh`/`ssh.exe`(libssh 自己就是完整的 SSH 客户端实现)；② 密码认证走 libssh 原生 API
  (`ssh_userauth_password()`)，不需要 sshpass 或任何等价物，见下一条。**但代价也是真的**：
  ①`runEmptyPTY()`(`startTerminalTeletype()`内部调的方法)本质还是要先有一个能用的
  `Pty`/`kpty.cpp` 对象——上面那条 Windows PTY 风险完全没绕开，只是绕开了"给这个 pty
  fork 一个子进程"这一步；②这正是 `sshsession.h` 里当初明确权衡过、放弃 libssh 的那条
  路(ProxyJump/`~/.ssh/config` 兼容、agent 转发这些现在全靠"直接 spawn 系统 ssh"白捡，
  换 libssh 要么自己重新实现一遍，要么放弃)。比较现实的取舍：Linux/macOS 保持现在"spawn
  系统 ssh"的简单方案不动，Windows 专门换一条"libssh + `startTerminalTeletype()`"的路——
  但这意味着要同时维护两套 SSH 后端，是一笔实打实的复杂度，不是免费的午餐，真正决定要不要
  上 Windows 时才需要认真掂量这笔账，现在只是把可行路径记下来。
- **第三个选项：换一整个终端组件([KodoTerm](https://github.com/diegoiast/KodoTerm))**——
  这个不是"给 QTermWidget 打 Windows 补丁"，是另起炉灶的 Qt6 原生终端组件，底层用
  `libvterm`(VT100/xterm 解析)+ 自己实现的 `PtyProcess`。直接读过源码确认这是真的
  Windows 一等公民，不是"声称支持"：`src/PtyProcess_win.cpp`(229 行，跟 Unix 那份
  183 行体量相当)是真正调 `CreatePseudoConsole`/`ResizePseudoConsole`/
  `ClosePseudoConsole` 的 ConPTY 实现；`libvterm` 通过 CMake `FetchContent` 直接从
  neovim 维护的 fork 拉源码编译(不依赖 pkg-config/系统包，Linux/Windows/macOS 一份
  CMake 逻辑通吃)，顺带也不用趟 FreeRDP/spice-client-glib 那种"目标平台有没有对应包"
  的坑。进程接口(`setProgram()`/`setArguments()`/`setWorkingDirectory()`/
  `setProcessEnvironment(QProcessEnvironment)`/`start()`)跟 TatoTerm 现在用
  `QTermWidget` 的 `LaunchParams`/`configureAndStart()` 那套形状非常接近，`ssh` 子进程
  怎么拼参数这部分逻辑基本不用改，只是换一个宿主 widget。**但换终端组件是比"给 SSH/PTY
  打补丁"大得多的动作**——项目本身较年轻(README 自己写"is rather slow, specially on
  Windows"、"libvterm 好像没人维护了，以后可能要换")，功能成熟度明显不如 Konsole 血统的
  QTermWidget(比如 URL 识别/搜索/Sixel 图形/横向 resize 时的文本重排还没做，`todo.txt`
  里一堆 `[wip]`)；采用它意味着终端相关的每一层——字体/配色方案接入、右键菜单、复制粘贴
  拦截、快捷键在终端焦点下的转发——全部要跟着重新对接一遍，不是局部替换。适合在"死磕
  QTermWidget 的 Windows 支持代价过高"时候作为备选方案考虑，现在同样只是记录，不是决定。
- **专门补一条：[ptyqt](https://github.com/kafeg/ptyqt)，目前查到的几个里"纯 PTY 抽象层"
  scope 最对口的一个**——跟上面几个"整个终端组件/解析引擎"不同，ptyqt 只做一件事：
  跨平台 PTY 抽象(`IPtyProcess`接口，`startProcess()`/`resize()`/`kill()`/`notifier()`
  返回一个 `QIODevice*`/`readAll()`/`write()`)，Windows 上 ConPty 和 WinPty 都做了(各
  ~250-370 行，跟 KodoTerm 的 `PtyProcess_win.cpp` 体量相当，但这是它唯一要做的事，
  更专注)，Unix 走标准 POSIX pty。Qt 原生 API 形状(`QProcessEnvironment`、
  `QIODevice`)，MIT 协议，**已经进了 vcpkg**(`vcpkg install ptyqt`)，直接解决了
  RDP/SPICE/VNC 那条提到的"目标平台怎么找到这个库"的问题。**跟 QTermWidget 具体怎么
  配合还没验证清楚**：QTermWidget 自己的 `startTerminalTeletype()`(见上面 qsshterm
  那条)内部走的还是同一个 `Pty`/`kpty.cpp` 对象，大概率绕不开 `openpty()`，ptyqt 没法
  单纯"外挂"进去顶替掉 QTermWidget 自己的 pty 实现——要真正利用 ptyqt，更现实的用法是
  给 KodoTerm 那条路"换零件"：拿 ptyqt 替换掉 KodoTerm 自己写的、更年轻的
  `PtyProcess`/`PtyProcess_win.cpp`，终端渲染(`libvterm`)那部分不变。**唯一的减分项**：
  仓库看起来已经停更(`--depth 1` clone 到的最新提交是 2022-04)，虽然 PTY 相关 API 本身
  变化不大、代码停更不代表能力过时，但作为一个要长期依赖的基础组件，这一点在真正选型
  时需要评估清楚(有没有分支/fork 还在维护、issue 区有没有人在用)。
  **更新(2026-09，已验证)**：没有停在"读源码判断"这一步，实际动手拼了一版能跑的原型
  验证"ptyqt(Unix 后端) + libvterm + 自己写的 Qt6 `QWidget` 渲染"这条路——独立目录
  `qtvt-poc/`(不接入主 `CMakeLists.txt`)，细节和已知限制见
  [`qtvt-poc/README.md`](../qtvt-poc/README.md)。结论：**核心管线真的跑通了**，不是
  臆测——起了真实的 `/bin/bash`、键盘输入正确送达、bash 输出被正确解析成屏幕状态(颜色/
  光标/宽字符全部验证过)，用 `QTest` 合成按键 + 程序化断言屏幕内容 + 截图人工核对两种
  证据一起过了。过程中拷贝 ptyqt 源码时还真的踩到两个 Qt5→Qt6 移植坑(缺
  `#include <QThread>`；`QProcess::setupChildProcess()` 虚函数在 Qt 6.6 被废弃，改用
  `setChildProcessModifier()`)，已经修好，记在 `third_party/ptyqt/VENDORED.md` 里。
  也顺手挖到一个真实渲染 bug 并修复：libvterm 用 `(uint32_t)-1` 当宽字符(CJK)占位格的
  哨兵值，第一版没识别导致中文字符旁边出现乱码方块，见 `termwidget.cpp` 里
  `isContinuationCell()` 的注释。**还没做的**：Windows/macOS 后端(这一版只编了
  `unixptyprocess`)、滚动回看、鼠标选区、输入法、给 `ptyqt::startProcess()` 加
  `args` 参数(现在只能起无参数命令，`ssh <args>` 这种还没验证)——按 README 里的顺序，
  下一步是先补 `args` 支持，再挪 Windows 后端重复这一遍验证流程。
- **第四个选项：`libghostty-vt`(Ghostty 项目拆出来的解析库)**——核实过跟"提供一个能直接
  集成的库"这个说法有一处重要落差：Ghostty 官方 README 明确写"我们正在把 libghostty
  拆成几个独立的库，第一个拆出来的是 `libghostty-vt`"，这一个库的范围明确限定在"解析
  终端转义序列 + 维护终端状态"——跟 KodoTerm 用的 `libvterm` 是同一个角色定位(状态解析
  引擎)，**不包含 PTY/进程管理，也不包含任何 GUI 渲染**，两者都要自己另外做。它的优势是
  真实可信的跨平台声明(README 原话："compatible for macOS, Linux, Windows, and
  WebAssembly"，且"extremely stable(已经在 Ghostty 正式版里用了很久)")，标准兼容度
  也验证得更彻底(有专门的 xterm 对照测试)，作为解析引擎大概率比"已经没人维护"的
  `libvterm` 更耐用。**代价是要接受一个新工具链依赖**：官方自己的 CMake 示例
  (`example/c-vt-cmake/`)也是用 `FetchContent` 拉整个仓库、再靠 CMake 包一层去调
  `zig build`——不是"链接一个 .so 那么简单"，构建机器(以及以后要做的 Windows/macOS
  交叉编译环境)都要装 Zig 编译器，这是当前项目里独一份的新语言工具链，跟现在纯
  C++/CMake/pkg-config 的构建体系是质的差异。综合看：如果真的走"照着 KodoTerm 的架子
  自己拼一个 Qt 终端组件"这条路，`libghostty-vt` 值得替掉 `libvterm` 作为解析引擎，
  但解决不了"要不要多引入一个 Zig 工具链"这个独立的决策，也不会减少 PTY/渲染层要自己
  写的工作量——它只是四个选项里"解析引擎更耐用，但工具链更重"的一种权衡，不是能单独
  拿来降低整体工作量的捷径。
- **排查过但不适用：[cpp-terminal](https://github.com/jupyter-xeus/cpp-terminal)**——
  跨平台 CI 徽章齐全，容易误以为能直接解决 Windows 终端问题，读过源码后确认这是另一类
  库：它是给"写一个跑在终端里的程序"用的(颜色输出/键盘输入/TUI 窗口系统，ncurses 的
  现代替代品，帮你的程序控制它自己所在的那个终端)，不是"做一个终端模拟器控件"的库——
  文件列表(`color`/`cursor`/`key`/`window`/`screen`)全是"我的程序要画什么"，完全没有
  PTY、没有对外部子进程输出的 ANSI 转义序列解析。TatoTerm 需要的是反过来的角色：当
  shell/ssh 这些外部程序的终端宿主，解析它们吐出来的转义序列再渲染成画面。跟上面
  QTermWidget/KodoTerm/libghostty-vt 都不是同一类东西，帮不上忙，不用再回头看这个项目。
- **第五个选项，但工具链不兼容：[Bobcat](https://github.com/ismail-yilmaz/Bobcat) /
  它背后的 [TerminalCtrl](https://github.com/ismail-yilmaz/Terminal) 控件**——论终端
  功能的成熟度，这是目前查过的几个里最强的一个：Sixel/PNG/JPG 内联图像、Windows 上
  ConPty 和 WinPty 双后端可运行时切换、分屏、免 msys2/cygwin 独立运行，功能列表明显
  比 KodoTerm 完整，也比 qtermwidget#578 那个未合并的 PR 更"生产级"。**但没法直接拿来
  用**，两个硬性障碍：①它是 U++(Ultimate++)框架的控件，不是 Qt——U++ 有自己整套的窗口
  系统/事件循环/构建工具链(编译甚至要求装它自己的 IDE "TheIDE")，跟 Qt6 是两个互不相通
  的 GUI 框架，没有现成的桥接方式，把 TerminalCtrl 这个控件嵌进 TatoTerm 的 Qt 窗口里
  不是"换一个类"的工作量，是要跨框架做原生窗口嵌入这种少见且脆弱的集成，代价远大于
  前面几个选项；②Bobcat 本体是 GPL-3 协议(TerminalCtrl 需要单独确认，但同一作者的姊妹
  项目大概率同协议)，GPL-3 的传染性意味着一旦链接进来，TatoTerm 整个可执行文件要么
  也变成 GPL-3，要么就不能用——这个项目目前没有 LICENSE 文件、协议还没定，这笔账将来
  真要选型时必须算进去。综合看：功能上是这几个选项里最亮眼的参考对象(尤其看它怎么做
  Windows 双 PTY 后端、怎么做 Sixel)，但工具链和协议这两条决定了它不是一个能直接集成
  的候选，顶多是"抄它的 Windows PTY 实现思路"这个层面的参考价值。
- **RDP/SPICE/VNC 依赖发现方式要整套换**：`CMakeLists.txt` 现在全靠
  `pkg_check_modules`(pkg-config)找 FreeRDP3/spice-client-glib/libvncclient 三个库，
  Windows/macOS 上没有同名的 pkg-config 生态，要么上 vcpkg，要么手写 CMake find 脚本——
  不是协议逻辑要改，是"这些库在目标平台怎么装、CMake 怎么找到"要重新搭一遍，机械但
  工作量不小。
- ~~SSH 客户端 / sshpass 在 Windows 上不一定存在~~ **(已解决，不用换 libssh 这条路了)**：
  随包直接带上两个便携版 `.exe` 就够——[win32-OpenSSH](https://github.com/PowerShell/Win32-OpenSSH)
  的 `ssh.exe`(微软自己维护，命令行语法跟 Linux/macOS 的 OpenSSH 完全一致，`-J`/`-i`/
  `~/.ssh/config` 兼容全部照旧)，加上
  [sshpass-win32](https://github.com/xhcoding/sshpass-win32) 的 `sshpass.exe`——核实过
  这是真实存在的 sshpass 移植(README 原话"Windows version of sshpass"，不是同名的另一个
  东西)，MIT 协议，命令行参数(`-p`/`-f`/`-d`/`-e`)跟 Linux 原版一致，`sshsession.cpp`
  现在的调用方式正好用的就是 `-e`(环境变量传密码)这个模式，一行代码都不用改，只是把
  "找 ssh/sshpass 用的路径"从"PATH 里现查"换成"PATH 找不到就退到随包自带的这一份"。
  两个都找到 PATH 上没有的时候还是老办法。**这意味着上面那条"SSH 换 libssh 直连"的选项
  失去了存在的理由**——它当初唯一的价值就是顺带解决"没有 ssh.exe"和"没有 sshpass"这两个
  问题，现在两个都已经有随包自带的现成方案，不需要为了这个去承担"同时维护两套 SSH 后端"
  的代价了；libssh 那条路降级成纯粹"要不要重新实现 PTY 之外的东西"的选项，不再是必须。
  真正剩下的唯一硬骨头，回到了最开始那一条：QTermWidget/替代终端组件的 Windows PTY 支持。
- **开机自启动是纯 Linux 实现**：`app/autostart.{h,cpp}` 是唯一写 XDG autostart 条目的
  地方(设置页的开关写/删它，`main.cpp` 启动时读它+升级它)，零平台分支。条目里的
  `Exec` 带 `--tray`——被登录自启动拉起来时**只驻留托盘**：主窗口连建都不建，
  "启动时恢复上次会话"那份快照也不跑，一直攒到用户第一次真正打开主窗口
  (`main.cpp` 的 `ensureWindow()`)才恢复，跟设置页"开机自动启动 · 仅驻留托盘；
  会话等首次打开主窗口时才恢复"那句文案一致。早期版本这里是"窗口建好但不 show，
  会话照跑"，结果未显示的窗口没有真实尺寸，终端按错的列数/行数开了 PTY(从托盘
  打开窗口后画面排版错乱)、SSH 也在后台白连一次。从应用菜单/终端手动启动没有这个
  参数，照旧直接显示窗口。老版本写下的、`Exec` 不带参数的旧条目由
  `autostart::upgradeLegacyEntry()` 在启动时原地补上(只动 `Exec=` 那一行，保留用户
  自己加过的键)。Windows 需要注册表 `Run` key 或启动文件夹快捷方式，macOS 需要
  `LaunchAgents` plist——三个都不难，但都要单独写一份。
- **打包体系要重开**：`cmake/Install.cmake` 完全是 `.deb`/CPack 那一套(硬编码的 `.so`
  依赖包名列表)，Windows 需要 NSIS/WiX/MSI，macOS 需要 `.app` bundle + dmg +
  代码签名/公证。仓库里连"以前写过又在某次 git 历史重置里丢了"的 Windows 打包文件
  痕迹都没有了(见 Phase 6d 那一行的记录)。
- **意外地不用太担心的部分**：①深浅色主题监听(`colorschemewatcher.cpp`)已经有一条
  非 D-Bus 的 fallback(`QStyleHints::colorScheme()`)，D-Bus 连不上时自动走这条，
  Windows/macOS 上大概率不用额外开发；②密钥链存储(`qt6keychain`)本来就是跨平台封装
  (libsecret/Windows Credential Manager/macOS Keychain)，基本不用动；③快捷键默认值
  用的是 Qt 的 `QKeySequence`，"Ctrl" 会被 Qt 自动映射成 macOS 的 Cmd 键，理论上不用
  特别改；④无边框窗口拖拽/缩放机制(`startSystemMove`/`startSystemResize`)本身是 Qt
  跨平台 API，不是从零写——但这个项目在 Linux/Wayland 上已经踩过一次平台专属坑并修复
  过，换平台大概率会遇到"这次是另一种坑"，只是不用重新设计机制本身。


## 9. SSH 远程文件管理（SFTP 面板）——浏览 / 文件操作 / 跟随 cd / 传输队列 / 续传 / 编辑回传已实现

设计稿：`design/TatoTerm_9a/`（"9a · SSH · 远程文件管理" 一节），QSS 落地包在
`design/TatoTerm_9a/design/qt/`。

**已实现（2026-09-10）**：面板本体 + 浏览。`src/ssh/sftppanel.{h,cpp}`，数据来自
`SshWorker` 的 SFTP 通道（跟终端同一条 SSH 连接、同一个工作线程，只认证一次）。
三个入口都通了：状态栏最左端的 `#SftpToggle`、`Ctrl+⇧+B`（`ssh.toggleFilePanel`）、
终端右键「远程文件管理」——`SessionView` 上新增的
`hasSidePanel()`/`sidePanelVisible()`/`setSidePanelVisible()` 三个虚函数是共同的
开关，`SessionWindow` 不为 SSH 做类型判断。分栏、宽度记忆、左右换边在
`TerminalSessionBase::setSidePanel()` 一带。状态栏那一段（「SFTP 已连接 · v3」）
走 `SessionView::extraStatus()`。

**文件操作（2026-09-10 补齐）**：上传（文件 / 文件夹）、下载（文件 / 文件夹）、
新建文件 / 新建文件夹、重命名、删除（目录递归），右键菜单结构跟设计稿
"04 文件右键菜单"一致：刷新 / 上传▸ / 新建▸ / 下载 / 复制路径 / 其他▸ / 删除。
删除有二次确认且默认按钮是取消。传输进度就地显示在状态栏
（`↑ dist.zip · 18.4/48.2 MB · 2.4 MB/s`）+ 细进度条 + 取消，不弹独立窗口。

实现上有两条不能动的约束：

- **传输是分块的**：每轮 pump 最多在传输上花 `kTransferBudgetMs`(50ms)，然后
  回主循环伺候终端。整块传完再回来的话，传大文件期间终端完全是死的。传输
  进行中 stdout 的 poll 超时也降到 0——那 100ms 是"没事干时别空转"的节流，
  正在传的时候照等下去吞吐直接掉到三分之一。
- **递归 = 队列展开**，不是函数递归：删目录 / 下载目录 / 上传目录都是"处理
  一层 → 把子项展开成更多任务塞回队列"，每轮 pump 只做一层。删一个几万文件
  的目录因此不会卡住终端，而且中途能取消。

**跟随 cd（2026-09-10 补齐）**：见下面「机制换了」那一节。三态开关（关 / 开 /
已偏离）、终端所在目录那一行铺底色、按 Home 回到终端所在目录，都按设计稿做了。

**传输队列、断点续传、远程编辑（2026-12-05 补齐）**：拖拽上传、面板内
的传输队列、跨中断的续传、远程文件本地编辑后回传都做了。设计稿原本只要状态栏
那一段进度，这里在面板里**另加了一条可收起的队列**：状态栏那一行只能显示
"当前这一笔 + 还剩几项"，看不到具体在传什么、哪一笔失败了；队列仍然不弹独立
窗口，传完 5 秒自动收起，有失败才留着。

**拖出去下载没有做**，不是漏了：Qt 拖放的 `text/uri-list` 要求本地文件在
`QDrag::exec()` **开始之前**就已经存在，而远程文件得先异步下载——等下载完，
用户的手早就松开了。能做的是"拖到应用内某个本地目录"，这个面板没有本地那一
侧。下载走右键菜单（文件/目录都支持），进度进队列，行为是确定的；硬凑一个
"拖出去下载"只会得到时灵时不灵的结果。

**拖进来的那一段（2026-12-05 补齐）**：设计稿里的 `#SftpDropOverlay` 之前只
实现了"接受 drop"，没有任何视觉反馈，而且不管拖到哪一行都传到面板根——用起来
就像没做。现在：

- 拖入时整个面板盖上 `#SftpDropOverlay`（accent 半透明底 + 2px 描边），中间
  一行写着落点的绝对路径；
- **落点按光标下面那一行算**：目录行就是它自己，文件行是它的父目录，空白处是
  面板当前目录。拖到哪个目录上就进哪个目录，跟文件管理器一致；
- 高亮层是 `WA_TransparentForMouseEvents` 的纯展示 widget，DragMove 继续交给
  树处理（否则光标一进面板中间，落点就不再更新了）；拖出 viewport 或放下后
  立刻收掉。

`run_sftp_e2e.sh` 里那一段真的往 viewport 发 `QDragEnterEvent` /
`QDragLeaveEvent` / `QDropEvent`：断言高亮出现、文字里是光标下的目录、拖出后
收起、放下后文件确实落进那个目录，而不只是"代码里有个 eventFilter"。

### 传输队列：worker 是唯一权威

队列状态**只在 `SshWorker` 里维护**，面板不自己记。一个目录上传会展开成几百
笔任务，界面上再存一份同样的状态，两边迟早对不上（递归展开的规模、取消时清了
哪些、续传从哪个偏移开始，只有 worker 知道）。

- worker 在队列结构变化时发**完整快照** `sftpTransferQueue(SftpTransferQueue)`，
  进度用 `sftpTransferProgress(..., itemId)` 按 id 增量发。每次进度都重发整张
  表的话，几千项时跨线程信号队列会被灌爆。
- 快照里 `items` 只是**要显示的行**：正在传的 + 前 100 个排队项 + 最近 200 个
  完成项；真实计数在 `remaining/done/failed` 里，标题用计数而不是 `items.size()`。
  一个几万文件的目录不能真的往 QTreeWidget 里塞几万行。
- 快照按 100ms 节流（`m_lastQueueEmit`），期间的变化用 `m_queueDirty` 在下一轮
  pump 补发。整批结束/取消时用 `emitTransferQueue(true)` **跳过节流**，并且先发
  队列、再发 `sftpTransferFinished`——两条信号按发出顺序到达，界面收尾时不会还
  停在"传输中"。
- 进度列是自己画的（`TransferProgressDelegate`），不是每行一个 QProgressBar：
  行数可能上百，重建控件比画一条 4px 的细条贵得多。
- 点"取消"仍然是 `cancelSftpTransfers()` → worker 线程里收尾；被清掉的排队项会
  以「已取消」进历史，界面如实显示这一批有多少笔没传，不假装成功。

### 断点续传：只认账本记录过的中断

**不能只看"目标比源小"就续传**。用户上传一个同名的新文件（更小）时，远端旧文件
的前半截会被当成"已传部分"，拼出一个既不是旧文件也不是新文件的怪物，大小还
看起来很合理。所以：

- `src/ssh/sftpresumejournal.*` 在传输**开始**时记一条（方向 + 本地绝对路径 +
  远端绝对路径 → 源的 size + mtime，partialBytes 从 0 起）。硬杀/断电不会给
  "写失败记录"的机会，但开始那一刻的源身份足以让下一次判断"还是不是同一个源"。
- 下一次传输先查账本：源 size 完全相等、mtime 相等（SFTP 只有秒精度，两边都是
  0 视为未知也匹配）、目标端已写字节数小于源大小，才承认目标端那截是合法前缀。
  `offset = min(源大小, max(账本 partial, 目标端实际大小))`——硬杀前最后几笔可能
  比账本记的更远，那部分同样是前缀。上传用 `sftp_seek64` + 本地 `seek`，下载用
  `sftp_seek64` + 本地 `QFile::ReadWrite`。
- 成功就删记录；失败/取消/线程中断把当前 `done` 写回去。记录 30 天后或本地源
  文件已不存在时由 `prune()` 清掉。
- **已知限制**：源身份是 size + 秒级 mtime。同一秒内改成同样大小且内容不同，
  识别不出来；多进程同时传**同一对路径**时后写覆盖前写（最坏是下次从头传，
  不会拼出坏文件）。路径键由调用方保证是绝对路径且写法稳定。

### 远程编辑：临时副本 + 保存即回传

右键文件 →「其他 ▸ 编辑…」：

1. 下载到 `QTemporaryDir` 里的精确路径（面板决定文件名，不按远端 basename 往
   某个目录里放），拿到远端 mtime 作为下一次并发检查的基准；
2. `QDesktopServices::openUrl` 交给系统默认程序打开；`QFileSystemWatcher` 盯着
   这份副本；
3. 保存触发 `fileChanged` → 400ms 防抖 → `requestSftpUploadEdit()` 回传到**同一个
   远端路径**。很多编辑器是"写临时文件再 rename"，watcher 会丢掉原路径，所以
   每次 `fileChanged` 都重新 `addPath`；
4. 回传期间又保存了：记 `dirty`，等这一笔完成再用新的 mtime 基准传最后一次，
   不并发写同一个远端文件；
5. **并发保护**：上传前 stat 远端，mtime 跟基准不一致就拒绝覆盖并说清原因（编辑
   期间别人改过）。成功后 worker 回新的 mtime，面板更新基准，否则下一次保存会
   误报。

限制同续传：mtime 秒精度，同一秒内的远端修改可能漏检。这个功能不做双向同步，
远端在编辑期间被改过时只拒绝、不合并。

**端到端验证过**（真 `SshSession`/`SshWorker` + 独立测试 sshd）。面板层 9 项：
目录树填上真实远端内容（110 项）、面包屑解析成绝对路径、展开子目录按需拉取、
右键菜单结构、上传时状态栏进度真的在动且结束后收掉、上传的文件真的落到远端、
「在终端中进入」对带空格和单引号的路径转义正确（`cd '/tmp/q t/it'\''s'`）、
面板显隐信号与状态栏同步、左右两侧宽度都是 340。文件操作层 21 项，每一步都
**去文件系统上核对**（测试 sshd 跑在本机，远端路径就是本地路径），不看信号
说什么就信什么：新建/重命名/递归上传/递归下载/递归删除的实际效果、12MB 上传
后逐字节一致、传输进行中终端仍响应、中途取消真的停下、源文件不存在和越权
操作都如实报失败。两个测试各跑 3 次以上稳定通过。跟随 cd 另加 6 项：按钮在收到上报后才可用、
终端 cd 到树外目录时面板重列过去、cd 到树内目录时只挪高亮不重列、高亮那一行
的底色**真的画出来了**（验像素）、用户手动点去别处转成已偏离且期间不被打断、
按 Home 回到终端所在目录并恢复跟随。

修掉的三个真 bug（都只在"取消"和"失败"这两条不常走的路上）：传输启动失败
（本地文件打不开）却发出 `sftpTransferFinished(true)`；`advanceTransfer()`
因取消让出后继续往下走，看到空队列把这一批报成成功；取消恰好落在"任务已排队、
还没开始传"之间时两个分支都不成立，取消被静默吞掉、文件照传不误。

**P0-7 的端到端测试这次入库了**：`tools/sftp-tests/`（`run_sftp_e2e.sh` 自己起
一个非 root 的私有 sshd，客户端 HOME/XDG 都隔离）。覆盖：队列快照/进度信号、
上下载、递归上传、上传与下载两条续传（96MB 传到 4MB 时取消 → 再传的首条进度
从非零偏移开始 → 内容逐字节一致 → 账本清掉）、编辑回传与"远端被改过就拒绝
覆盖"、面板队列 UI、以及面板"改临时副本 → watcher/防抖 → 自动回传"整条链路。
续传账本本身的纯函数用例在 `tools/unit-tests/sftp_resume_journal.cpp`。

### 设计稿定下来的形态

- **开关放状态栏最左端**，紧邻协议与目标。20 高、内边距 6、图标 12 + 11px 文字。
  **仅 SSH tab 显示**——本地终端和远程桌面 tab 不出现这个按钮。设计稿给了理由：
  状态栏是唯一的"每会话"常驻条（标题栏被 tab 占满且跨会话共用，图标栏是全局
  导航），而且 SFTP 的连接状态和传输进度本来就该在状态栏，开关跟自己的状态贴
  在一起，开关即状态指示；终端画面一寸不占，不加悬浮工具条。
- 三个入口指向同一个开关：状态栏按钮、`Ctrl+⇧+B`、终端右键菜单「远程文件管理」。
- 开启后按钮转 accent 实底，状态栏右侧多出「SFTP 已连接」一段；**传输进度就地
  显示在状态栏**（`↑ dist.zip · 18.4/48.2 MB` + `2.4 MB/s`），不弹独立窗口。
- 分栏：文件面板默认 **340 宽、可拖动（最小 260 / 最大 560）**、左右位置可换。
  面板内容是面包屑 + 目录树，底栏给「N 项 / 总大小」和「SFTP v3」。
- **跟随 cd**（默认开启）：每次命令结束后读一次 `/proc/<pid>/cwd`——**不解析 cd
  命令**，这样 `pushd`、脚本里的切换、符号链接都一样准。跟随只改"当前目录"的
  高亮与滚动位置，**不折叠**用户已经展开的其他节点。用户在树里手动点开别的目录
  会**暂时挂起**跟随，按钮转半开并显示「已偏离」，点一下按钮或按 Home 回到终端
  所在目录并恢复。反向不自动：树里双击目录只是打开它，不会往终端敲 `cd`，需要
  时用右键的「在终端中进入」。
- 右键菜单（设计稿里**去掉了**「终端」项）：刷新 / 上传▸（上传文件、上传文件夹）/
  新建▸（新建文件、新建文件夹）/ 下载 / 复制路径 / 其他▸（重命名…）/ 删除。
- 示意图左侧那条竖栏（IconRail）**忽略**——它只在连接 tab 显示，会话 tab 不显示，
  免得占地方。

### 设计稿顺带回答了一个之前存疑的点

**SFTP 是独立于 shell 的第二条通道**：终端里 `sudo` 出来的权限在文件面板里没有，
越权操作按 SFTP 自己的身份失败并**如实报错**。这条是设计上的明确取舍，不是缺陷，
实现时不要试图"想办法让文件面板也有 sudo 权限"。

### 「跟随 cd」的机制换了（设计稿那条不成立）

设计稿写的是"读 `/proc/<pid>/cwd`"，那是按"spawn `ssh` + 本地 pty"写的——换成
libssh 之后**本地根本没有那个进程**，`/proc` 里没有任何东西可读。换成了
**远端 shell 主动上报工作目录**，两种都认：

- `OSC 7`（`file://host/path`，多数 shell 的标准做法）。主机名那一段不校验
  ——SSH 会话里远端报的主机名跟本地当然不一样，拿它做判断只会把正确的上报
  挡掉。
- systemd 的 `OSC 3008`（`/etc/profile.d/80-systemd-osc-context.sh` 发的，
  `cwd=` 字段，转义规则是 `\` → `\x5c`、`;` → `\x3b`）。本机的 Debian 上确认
  在发，实测带空格和单引号的路径也能正确还原。

libvterm 自己只认识 OSC 0/1/2、10-12、52 那几个，这两个都得从
`vterm_state_set_unrecognised_fallbacks()` 的 `osc` 回调里接
（`TermWidget::cbOsc()`），再经 `TermWidget::workingDirectoryChanged` 传给面板。

**设计稿里那条"每次命令结束后读一次"其实是被这个机制自动满足的**：systemd 的
OSC 3008 就是在 PS0/PS1 上发的，所以每条命令前后各报一次，且**不解析 cd 命令**
——pushd、脚本里的切换、符号链接全都准。

**远端不上报是常态，不是例外。** 实测一台普通的 Debian 服务器两个都不发：
systemd 那个 profile 脚本是 256+ 才有的，bash 自己从来不发 OSC 7
（`/etc/profile.d/vte.sh` 只在 `$VTE_VERSION` 存在时才发，SSH 进来时没有）。
开发机上能用纯属因为它装了新 systemd——**只在开发机上验证这个功能会得出完全
错误的结论**。

所以有一条兜底：`ssh/shellIntegration`（默认 **关**）打开后，会话建立时往远端
shell 敲一行设置，让它每次提示符都报一次（`src/ssh/shellintegration.h`，思路
跟 VS Code 的 shell integration 一样）。入口是那个 `#FollowCwd` 按钮本身——
不可用时按钮**不禁用**，点一下弹确认框，把要发的原文摊开给用户看再问。这是
会改动用户远端环境的操作，默认关、要显式同意，**不要改成默认开**。

那一行里有三个刻意的选择，改的时候别丢：开头一个空格（Debian/Ubuntu 默认
`HISTCONTROL=ignoreboth`，不进 history）；**prepend 而不是 append**（用户已有的
`PROMPT_COMMAND` 很可能以 `;` 结尾，实测遇到过 `history -a;`，往后接会拼出
`;;` 这个 bash 语法错误）；末尾自己先调一次（不用等下一个提示符）。

另外 OSC 7 的解析**不能只依赖 QUrl**：实际发这个序列的 shell 片段大多是
`printf "%s" "$PWD"`，不做百分号转义，路径里有空格时就不是合法 URL 了。先按
合法 URL 试，不成就自己从 `file://` 后面切路径。

三个实现细节值得记：

- **"算不算偏离"必须在路径解析之后判**。面板用 `""` 表示家目录发请求，在
  `navigateTo()` 里拿它跟绝对形式的终端 cwd 比必然不相等——一进面板就被误判
  成"已偏离"。判断挪到 `handleListed()`，那时候才知道服务端解析出的绝对路径。
  另外"点到终端所在目录的上一层"不算偏离：那一层里就看得见它。
- **跟随 = 进到那个目录里去列内容**，不是在上一层把它高亮一下。设计稿原文写的
  是"只改当前目录的高亮与滚动位置、不折叠用户已经展开的其他节点"，第一版照做
  了；用户上手之后明确要求改掉：`cd abc` 之后想直接看到 abc 里面有什么。代价是
  重列会丢掉这棵树上别处的展开状态，这是用户权衡过之后选的，**不要照着设计稿
  原文改回去**。
  跟着改的还有"算不算偏离"：现在就是"面板根还是不是终端所在目录"，没有例外。
  早先有一条"点到上一层不算偏离"，那是配合旧语义的；新语义下它会留下一个矛盾
  状态——显示着在跟随、面板却停在别处，而且要等终端下次 cd 才回得去。
- **高亮改成只在「已偏离」时有用**。跟着终端进去之后终端所在目录就是面板的根，
  树里没有对应的行，高亮无从谈起（面包屑最后一段已经在表达"你在这儿"）。用户
  手动点去别处之后，终端所在目录如果还在眼前这棵树里，就标出来让人看得见终端
  跑哪儿去了。
- **面板首次显示时要自己发起一次列目录**（`SftpPanel::showEvent()`）。没有这
  一步的话面板打开之后底栏一直停在初始文案，因为根本没人请求过内容。这个洞
  在自动化测试里被盖住过：测试代码自己调了 `navigateTo()`，而真实场景里没有
  任何东西会替面板调它——**测试替被测代码做了它该自己做的事，就等于没测**。
  现在测试不再调，并且额外断言"面板打开之前不该建 SFTP 通道"。
- **高亮那一行的底色不能用 `item->setBackground()`**。qss 里只要给
  `#SftpTree::item` 写过规则（我们写了 height/hover/selected），
  QStyleSheetStyle 就接管条目背景绘制，model 里的 `Qt::BackgroundRole` 笔刷
  被整个忽略——实测把颜色改成纯红也一个像素都画不出来。改成一个
  `CwdRowDelegate` 在条目画之前自己铺一层，测试里**验像素**（`#eef6ff`）而
  不是验 `highlightedPath()` 的返回值。

### 已经定了：SSH 整体换成 libssh（选项 C，2026-09-09）

下面这段是当时的权衡记录，保留备查。结论是 C：`SshSession` 已经改成走
`src/ssh/sshworker.{h,cpp}`，终端和 SFTP 共用一条连接。

### 已实现：SSH / RDP / SPICE 走代理（2026-09-12 / 09-13）

**为什么需要**：有些目标服务器在境外，直连很慢甚至连不上，得先经一个代理出去。
本地终端不需要代理，所以这是**每条连接各自设置**的属性，不是全局开关；配置存在
`ConnectionProfile::protocolOptions["proxy"]`（SQLite 表结构/同步 payload/服务端
serializer 都不用改），密码单独进系统密钥链，见 `core/proxyconfig.h`。

**各协议怎么接的**：

| 协议 | 接入方式 | 代理类型 |
|---|---|---|
| SSH | 自己经代理拨 socket，用 `SSH_OPTIONS_FD` 交给 libssh | SOCKS5 / HTTP，带认证 |
| RDP | FreeRDP 自带的传输层代理设置（`FreeRDP_ProxyType` 等） | SOCKS5 / HTTP，带认证 |
| SPICE | spice-gtk 自带的 `SpiceSession:proxy` 属性 | **只支持 HTTP** |
| VNC | 本机中继（`vnc/vncrelay.{h,cpp}`）：libvncclient 没有代理 API、也不接受注入 socket | SOCKS5 / HTTP，带认证 |

- **SSH（与跳板机二选一）**：界面里互斥——libssh 的 `SSH_OPTIONS_FD` 只能替掉"连
  目标那一跳"的 socket，它内部的 `ProxyJump` 是自己另开连接、不经过我们的代理。
  与其做成"跳板机自己直连、后面的目标走代理"这种半生效的语义，不如让用户明确
  选一个。账号同步过来的存量数据里两条都配着时以代理为准，并记一条日志
  （`sshworker.cpp` 的 `doConnect()`）。拨号器是 `src/core/proxydialer.{h,cpp}`：
  自己写而不用 `QNetworkProxy`/`QTcpSocket`，因为调用方是阻塞式工作线程（没有
  Qt 事件循环），而 libssh 要的是一条裸 fd，`QAbstractSocket` 不提供"把 fd 交
  出去"的接口。SOCKS5 走域名时用 `ATYP=0x03` 把**主机名原样交给代理**去解析
  （curl 的 `socks5h` 语义），内网名字本地解析不了也没关系、不泄漏给本地 DNS。
- **RDP**：用库自带的代理，不是"本机开个中继端口"——TLS/证书校验用的还是真实
  `ServerHostname`，不会出现中继那种证书主机名对不上的问题。实测它自己发
  `CONNECT host:port HTTP/1.1`（HTTP 档）或 SOCKS5 问候 `05 02 00 02`（SOCKS 档，
  配了账号密码时会同时提出 no-auth 和 user/pass 两种），两种都真的走代理。
  注意这几个设置项在 FreeRDP 3.x 里标了 deprecated，升大版本时要回归一次。
- **SPICE**：同样用库自带的能力，**没有**走 `spice_session_open_fd()` 自己给每个
  通道拨 fd——后者为了多支持一种代理协议，要替 N 个通道维护 fd + 后台线程 +
  生命周期，不划算。代价是 spice-gtk 只认 `http://`：设 `socks5://` 会报
  "Invalid uri scheme for proxy" 然后**照旧直连**，所以这种组合在连接前就被拦下
  并明确报错；另外它的 userinfo 是**原样**塞进 `Proxy-Authorization: Basic` 的、
  不做百分号解码（`%40` 不会被还原成 `@`），所以代理账号密码含 `@ : / ? # 空格`
  时也直接拒绝。两种情况都**绝不静默直连**——绕过用户设的代理比连不上更糟。
- **VNC（本机中继）**：libvncclient 0.9.15 没有代理 API，也**不接受外部注入
  socket**（实测：预置 `rfbClient::sock` 后 `rfbInitClient()` 照样自己重拨），
  它唯一肯接受的目标就是 `client->serverHost:serverPort`。所以只能这么做：
  `vnc/vncrelay.{h,cpp}` 在 **127.0.0.1 上开一个临时监听口**（端口交给内核随机
  分配、`listen(1)`、**只接受一条连接**，接通后立即关监听），把 libvncclient 的
  serverHost/Port 指到它，中继再经代理拨真正的目标、双向搬字节。
  拨号失败的真实原因（代理认证错、目标不可达）会经 `lastError()` 报给用户，
  而不是 libvncclient 那句笼统的“连接失败”。
  **代价**：TLS 场景（VeNCrypt/X509）下 libvncclient 会拿 `serverHost` 核对
  证书主机名，而这里只能是 127.0.0.1，所以那种服务器配上代理会因主机名不匹配
  而失败；明文 / AnonTLS 的 VNC（绝大多数部署）不受影响。

### 已实现：新建/编辑 SSH 连接里的「测试连接」（2026-10-20）

**为什么**：连接信息填错（主机/端口/用户名/私钥路径/密码/代理/跳板机）时，只有
"保存并连接"之后才会在终端里看到一句笼统的"认证失败"，再回表单重填一遍很麻烦。
现在 SSH 表单底部有「测试连接」，点开弹窗逐行显示每一步的过程与结果，随时关掉、
表单内容原样保留，改完可以再点一次。

**测什么**（`src/ssh/sshconnectiontester.{h,cpp}`，跑在自己的线程里，逐行日志经
`logLine()` 回 GUI）：TCP 连接 + SSH 握手（带服务器 banner）、主机指纹（查
known_hosts；未知/变化时弹确认框，取舍跟正常连接一致）、认证（公钥 → 密码 →
keyboard-interactive，顺序和 `SshWorker::authenticate()` 相同）、最后开一个空的
session channel 确认服务器允许开会话。**不启 pty、不跑 shell、不执行"登录后执行"
里的命令**——测试不在远端留下登录会话，也不产生副作用。

**和真连接共用同一份参数拼法**：`~/.ssh/config`、代理（`SSH_OPTIONS_FD`）、跳板机
（`SSH_OPTIONS_PROXYJUMP` 及其认证/指纹回调，回调实现抽到
`src/ssh/sshjumpauth.{h,cpp}` 与 `SshWorker` 共用）、以及 `ConnectionDialog` 的表单
取值规则。测试本身不落盘：密码优先用表单里刚输入的，其次用这条 profile 已保存的
密钥链条目；代理密码同理。指纹确认框里接受首次连接时才会写 known_hosts。

**代价**：取消不能立刻生效——libssh 的 `ssh_connect()` 是阻塞的，点了"取消"要等它
自己超时回来（`SSH_OPTIONS_TIMEOUT` 设成 10 秒），期间弹窗显示"正在取消…"。

### 实现前必须先定的事：SSH 要不要整体换成 libssh

现在 `SshSession` 是 spawn 系统 `ssh` 接到 PTY 上（理由见 `terminal/sshsession.h`），
手上只有终端字节流，发不了 SFTP 子系统请求。三条路：

- **A. ControlMaster 复用**——第一条 ssh 带 `-o ControlMaster=auto -o ControlPath=…`，
  文件面板起 `sftp` 复用它。不用二次认证，密码/密钥/跳板机/`~/.ssh/config` 全白捡。
  本机 `ssh -G` 验证过这几个选项确实生效。**但它走 Unix domain socket，Windows 的
  OpenSSH 支不支持要先确认**——不支持的话跟跨平台方向直接冲突。
- **B. 只给 SFTP 单开一条 libssh 连接**——终端仍旧 spawn `ssh`。要再认证一次，
  跳板机和 `~/.ssh/config` 兼容得自己实现。
- **C. SSH 整体换成 libssh**——终端和 SFTP 共用一条连接、一套认证，形态最干净，
  也最彻底解决 Windows 的问题（不再依赖系统有没有 `ssh`、支不支持 ControlMaster）。
  代价是当初特意避开的那些全都要自己做：`~/.ssh/config` 解析、ProxyJump、
  agent 转发、主机指纹与 known_hosts、键盘交互认证……而且现在"密码认证靠 sshpass
  喂给子进程"那套会整个作废（换成 libssh 反而干净，密码直接传给库）。

用户 2026-09-09 提出把 C 作为下一步考虑的方向。排期前要先把 A 的 Windows 可行性
查清楚——如果 A 在 Windows 上不成立，选择实际上就只剩 B 和 C，那时候 C 的额外
成本相对 B 就没那么突兀了。

### 其余要一并想清楚的

- 大文件传输必须不阻塞 UI，且要能取消；传输队列在会话断开/重连后怎么处理。
- 删除不可逆，右键菜单那一项要二次确认。
- `/proc/<pid>/cwd` 这条已经作废，见上面「跟随 cd 的机制必须换」。

## 10. 端口转发规则持久化（P1-1，2026-12-06）

**产品边界**：运行态仍然绑在会话上（关 tab 就停，不做后台常驻隧道），新增的是
**配置**——可以保存一组规则到连接里，连上自动启动。

- 模型：`src/core/tunnelrules.h` 的 `TunnelRule`（本地 / 远程 / SOCKS5 + 端口 +
  目标），存在 `ConnectionProfile::protocolOptions["tunnels"]`。跟代理一样走
  JSONField，不用改 SQLite 表结构、也不用改服务端 serializer；规则里没有任何
  凭据。
- 编辑入口：连接设置的「端口转发规则…」（`connectionmanager/tunnelrulesdialog.*`）。
  运行时「隧道」弹窗仍然只加**当前会话**的临时规则，弹窗顶部写明了这个区别；
  临时加的不会写回配置。
- 自动启动：`SessionWindow::createSessionForProfile()` 把
  `protocol_options["tunnels"]` 读进 `SshConnectParams::tunnelRules`，
  `SshSession` 在 `connected` 之后逐条 `SshTunnelManager::addRule()`。失败不致命：
  终端里黄字列出规则和原因，日志也记一条，会话继续可用。
- 同一条连接里两条规则抢同一个监听端口，在编辑阶段就挡掉——真到连上才失败
  只会得到一句"端口被占"。
- **顺带修掉的真 bug**：libssh 的 `ssh_channel_listen_forward()` 对**固定端口**
  请求会返回 `SSH_OK` 但 `bound_port` 不填（RFC 4254 里只有请求端口为 0 时
  服务端才回端口）。原代码把 `bound_port <= 0` 当失败，于是服务端明明已经监听，
  界面却报失败、进来的连接也因为 `forwardId` 没登记而认不出来。现在固定端口
  按请求值算；只有"请求 0 端口且服务端确实没回端口"才报错。
- 验证：`tools/unit-tests/tunnel_rules.cpp`（JSON 往返 / 合法性 / 坏数据退化）、
  `tools/tunnel-tests/run_tunnel_e2e.sh`（真 `SshSession` + 私有 sshd：保存在
  配置里的本地 / 远程 / SOCKS5 三条规则自动启动，并且真的能过通道回显）。

## 11. 全局命令面板（P1-2，2026-12-06）

Ctrl+K 从"只搜连接"扩成**连接 / 知识库文档 / 动作**三路。面板本体只负责画，
合并/过滤/打分在 `src/app/paletteentries.*` 的纯函数里——"谁排前面"最容易写成
一坨没法测的界面 if，抽出来之后可以直接喂数据做单测。

- **来源**：连接（沿用 `connectionmanager/searchquery` 的 `group:` / `proto:` +
  自由词语义）、知识库文档（标题/分类/标签/摘要，不读正文——每敲一个字扫一遍
  所有 `.md` 太贵）、动作（调用方给的 `PaletteAction` 列表：新建本地终端 /
  新建连接 / 打开知识库 / 设置）。
- **空查询是启动器**：动作在前（按调用方顺序），然后全部连接，再是最近改过的
  8 篇文档；有关键词时按"标题开头 > 标题包含 > 主机/分类/标签"打分，总分
  相同再按类别和标题。结果封顶 80 条，几万条连接也不会灌进 QListWidget。
- **结构化过滤只作用于连接**：输入 `group:prod` 时没有自由词，动作/文档不
  参与——不然会冒出一堆"看起来没过滤"的结果。
- **缓存**：打开面板时读一次 profiles/groups/documents，输入过程中不再调
  `KbDocumentStore::listDocuments()`（目录扫描 + sidecar 解析，文档一多输入
  就会卡）。
- **打开文档**：`ConnectionManagerView::openKnowledgeDocument()` 先切到知识库
  页，`KbView::openDocument()` 再切回"全部"分类、清掉顶部搜索词（残留筛选会
  把目标文档挡在 proxy model 外，`selectDocument()` 就静默失败），最后选中。
- 快捷键表里那条文案从"命令面板 / 快速连接"改成"命令面板"——它现在确实不只
  搜连接了。
- 验证：`tools/unit-tests/command_palette.cpp`。命令片段（P1-3）落地后作为
  第四路来源接进来，`PaletteEntryKind` 加一个枚举值即可。

## 12. 命令片段 / 运行手册（P1-3，2026-12-06）

**一条片段就是一个可参数化的命令模板**：`df -h {{path:/}}`、`systemctl restart
{{service}}`。管理窗口里可以增删改、按文字过滤；插入前把变量填完，渲染结果
**只写进终端输入行，不自动执行**——回车由用户自己按，跟 AI 助手插入命令的约定
一致。

- **模型**：`core/snippet.*`。`{{name}}` / `{{name:默认值}}`，变量名限制成
  `[A-Za-z0-9_.-]`，避免把 awk/模板里的 `{{...}}` 误当占位符。没有给值就退回
  默认值，连默认值都没有则保留 `{{name}}` 原样——宁可让用户看见漏填，也不要
  悄悄渲染成空串。
- **存储**：`core/snippetstore.*`，`AppDataLocation/snippets.json`，QSaveFile
  原子写，坏 JSON 当空。片段是"可执行模板"，不进知识库正文、也不进账号同步；
  团队共享走"存到知识库"（`KbView::createDocumentWithContent()`），之后由知识库
  自己的共享范围决定给谁看。独立片段的跨设备同步留到 P2。
- **入口**：终端右键「命令片段 ▸」最多列 20 条 + 「管理命令片段…」；Ctrl+K
  命令面板里片段是第四路来源（空查询时排在动作后面、连接前面；标题、说明、标签、
  **命令正文**都参与匹配）；管理窗口底部还有「插入终端 / 复制命令 / 存到知识库」。
- **多行插入**：`TermWidget::insertText()` 不再只取第一行。整段走 bracketed
  paste，换行用 unichar 发 0x0A（paste 负载的一部分），不是 `VTERM_KEY_ENTER`
  ——后者会让 shell 每行立刻执行，违背"插入片段不执行"。
- **谁负责什么**：`TerminalSessionBase` 只负责插进自己的终端；管理窗口不知道
  自己开在哪个会话上、也不碰知识库/团队，插入和导出由 `SessionWindow` 给回调。
  这样片段 UI 可以单独打开（连接 tab / 命令面板），没有终端时插入按钮会如实
  说明而不是静默失败。
- 验证：`tools/unit-tests/snippets.cpp`（变量解析/渲染、CRUD、持久化、坏文件、
  缺 id 补全）、`tools/unit-tests/command_palette.cpp`（片段作为第四路来源）。

## 13. 监控增强（P1-4，2026-12-06）

原来的会话内监控只有状态栏一行当前值（CPU/内存/磁盘/网速），采样脚本只取
`df -P -k /`。这一轮把它扩成"点开能看"的监控面板。

### 采样脚本（`SshWorker::kMonitorScript`）

仍然是一条常驻 exec 通道、每 2 秒一块，目标机不装任何东西。新增两类带标记的
行，解析端不用猜字段：

```
DF <Filesystem> <1K-blocks> <Used> <Available> <Capacity> <Mount>
PS_CPU <pid> <pcpu> <pmem> <comm>
PS_MEM <pid> <pcpu> <pmem> <comm>
```

- `df -P -k` 的全部行（`sed '1d; s/^/DF /'`），解析端按 **Filesystem + 挂载点**
  过滤：`tmpfs / devtmpfs / udev / none / efivarfs / squashfs / proc / sysfs /
  cgroup* / devpts / ramfs` 以及 `/dev`、`/proc`、`/sys`、`/run` 整个跳过。
  **不能按 `/run/` 前缀一刀切**——`/run/media/<user>/<disk>` 是真实的 U 盘。
- Top 进程用 `ps -eo pid=,pcpu=,pmem=,comm=` + POSIX `sort -k2/-k3 -nr`，
  取前 6。`--sort` 是 GNU 扩展，BusyBox 上没有，别用。
- 已知口径：`ps` 的 `%CPU` 是**进程生命周期平均值**，不是 top 的瞬时值；面板
  标题写的是"Top CPU 进程"，别把它当成精确的当前占用。

### 数据与历史

- `MonitorStats` 新增 `mounts` / `topCpu` / `topMem`，根分区仍填 `diskUsedKb/
  diskTotalKb`，状态栏摘要不用改。
- `MonitorHistory`：300 点环形（约 10 分钟 @2s），无效样本不进，超出丢最旧。
- `MonitorAlertTracker`：每个指标一个"武装"状态，超限报一次；掉到阈值 -5 才
  重新武装（防抖），另有 5 分钟冷却（真抖起来不每 2 秒弹通知）。阈值存
  `QSettings` 的 `monitor/cpuThreshold` / `memoryThreshold` / `diskThreshold`，
  默认 90，面板里的三个 spin 直接编辑同一份。

### 界面

- 状态栏那行监控摘要变成可点（`QLabel` + 事件过滤器，不为了可点换控件），
  `SessionWindow` 转发给当前会话的 `showMonitor()`。
- `MonitorPanel`（非模态、`WA_DeleteOnClose`）：三张自绘曲线（0-100，含阈值
  虚线）、当前值、挂载点表（超阈值标红）、Top CPU / 内存两张表、阈值 spin。
  面板本身不采样，`SshSession` 每收到一个样本就 `setData(stats, history)`。
- 超限时：当前值标红 + 面板顶部告警条 + 系统托盘通知（没有托盘就只留在面板）。
- 验证：`tools/unit-tests/monitor_stats.cpp`（多挂载点 / Top 进程 / 伪文件系统
  过滤）、`monitor_history.cpp`（环形窗口 / 告警状态机 / 回差 / 冷却）、
  `tools/tunnel-tests/run_tunnel_e2e.sh`（真 sshd 上状态栏监控摘要真的出现）。

## 14. 多主机批量执行（P1-5，2026-12-06）

目标：连接列表里选 N 台 SSH 主机，跑同一条命令，逐台收退出码和输出；并发
上限、单台超时、可取消，危险操作前二次确认。

### 不给每台机器开一个完整会话

批量执行复用 `SshWorker`，但不走终端那条路：`ConnectParams::execCommand`
非空时，worker 连上、认证后直接开一条 exec 通道跑命令，收完 stdout/stderr
和退出码就断开，**不开 shell、不做系统探测、不开监控、不建 SFTP**。好处是
代理/跳板机/主机指纹/认证这套逻辑跟普通连接完全同一份实现，不用再写一个
精简版 SSH 客户端。

- `rejectUnknownHostKey = true`：指纹未知/变化时直接失败，不弹确认框。
  批量场景给每台机器弹一个"是否信任"没法用，自动接受又等于关掉 TOFU；
  提示用户先用普通连接确认，是唯一安全做法。
- 连接超时 `SSH_OPTIONS_TIMEOUT = 10s`：`ssh_connect()` 是阻塞的，
  `requestStop()` 打断不了它；没有超时的话一个不可达地址会拖死队列。
- 输出上限 2 MB，超了继续把通道读空但不再保留，结果标 truncated。
- 新信号 `commandFinished(ok, exitCode, stdout, stderr, error, truncated,
  durationMs)`；取消时 ok=false、error="已取消"。

### 参数拼装只有一份

`app/sshparams.*`：
- `sshSessionParamsFromProfile()`：`ConnectionProfile` → `SshConnectParams`
  （密码/密钥/代理/跳板机/端口转发规则），原来写在 SessionWindow 里；
- `sshWorkerParamsFromSessionParams()`：`SshConnectParams` → `SshWorker::
  ConnectParams`（含加密私钥口令），原来写在 SshSession 构造函数里。
新建会话、SshSession、批量执行三条路共用，避免代理/跳板机逻辑慢慢分叉。

### 调度与界面

- `app/batchrunner.*`：`BatchTarget { name, params }` → `BatchResult
  { state, exitCode, stdout, stderr, error, truncated, durationMs }`。
  按 `concurrency`（1-8）排队，每台一个独立 `SshWorker`；单台 `QTimer`
  超时；`cancel()` 把排队中的标已取消、运行中的 requestStop。线程真正
  `finished` 之后才回收，避免删还在跑的 QThread。
- `app/batchrundialog.*`：左列 SSH 主机（可过滤/全选，带分组 tooltip）、
  右侧命令 + 并发 + 单台超时、下方结果表 + 输出详情。开始前用
  `QMessageBox` 二次确认（默认 No）；跑着时点关闭也会先问"会取消所有任务"。
  成功后按钮变"再次执行"。
- 入口：连接列表工具栏「批量执行」、Ctrl+K 动作「批量执行…」。
- 只列 SSH 连接：本地终端没有"主机"概念，RDP/VNC 的批量执行语义不同，
  这一轮不做。

### 验证

`tools/batch-tests/run_batch_e2e.sh`：起私有 sshd，3 个目标指向同一台
（名字不同），覆盖 3 台成功 + 输出/退出码、一个连不上的目标失败、`sleep`
超时、取消。`tools/build_against_app.sh tools/batch-tests/batch_e2e.cpp
/tmp/batch_e2e` 之后跑脚本。

## 15. 部署引擎（P1-6，2026-12-06）

目标：把一份"目标机应该是什么样"的 JSON 计划，变成 **plan（只读差异）→
apply（幂等执行）→ rollback（尽量撤销）** 的流程，目标机仍然不需要装 agent，
复用 SSH exec 通道。

### 计划格式

```json
{
  "version": 1,
  "name": "nginx 基线",
  "steps": [
    {"id": "install", "type": "package", "name": "nginx"},
    {"id": "conf", "type": "file", "path": "/etc/nginx/conf.d/app.conf",
     "content": "server { ... }\n", "mode": "0644"},
    {"id": "svc", "type": "service", "name": "nginx", "enabled": true},
    {"id": "reload", "type": "command", "command": "nginx -t && systemctl reload nginx",
     "check": "nginx -t >/dev/null 2>&1", "undo": "systemctl reload nginx"}
  ]
}
```

- `package`：目前只支持"已安装"（state=present 语义）。
- `file`：写内容 + 权限；会备份原文件。
- `service`：保证在跑；`enabled` 默认 true，同时保证开机自启。
- `command`：`check` 退出 0 = 目标状态；没有 check 就每次执行（不幂等）；
  `undo` 可选，没写就回滚时跳过并如实说"无法自动回滚"。
- `id` 只能 `[A-Za-z0-9_.-]`，缺省自动生成 `step-N`；重复 id 直接拒绝。
- 校验放在 `core/deployplan.*`，纯 JSON、可单测。

### 每台一段 shell，输出带标记

`core/deployscript.*` 生成 POSIX shell，步骤详情/路径都 base64，避免换行和
标记注入。协议：

```
@@TT_STEP <id> <status> <detail_b64>@@
@@TT_FILE <id> <backup_b64|-> <created 0|1>@@
@@TT_SERVICE <id> <wasActive 0|1> <wasEnabled 0|1>@@
@@TT_ABORT <message_b64>@@
```

- plan 只读，状态 `OK` / `CHANGE` / `ERROR`；
- apply 先检查，状态 `CHANGED` / `SKIPPED` / `FAILED`，任何一步失败立即
  `tt_fail` → 输出 FAILED + ABORT + 退出 1，后续步骤不再执行；
- rollback 只针对 apply 中 `CHANGED` 的步骤，反向执行；单步失败不中断其余
  步骤，最后统一退出非 0。
- 文件：计划阶段比较 `sha256sum` + `stat -c %a`；执行前把原文件复制成
  `<path>.tatoterm-backup.<时间戳>.<pid>`，新建文件记 `created=1`；回滚时
  有备份就恢复，没有就删除。
- 服务：执行前记录 `systemctl is-active` / `is-enabled`，回滚时只恢复之前
  不是 active/enabled 的那部分。
- 包：apply 才安装，回滚卸载（前提是 apply 时它确实不在）。
- 权限：非 root 时探测 `sudo -n true`，能用才加 `sudo -n`；需要写 `/etc`
  或装包但拿不到免密 sudo 时**明确失败**，不假装成功。
- 已知边界：失败步骤可能已经产生部分副作用（例如写文件前备份成功、写入
  失败），回滚只覆盖已标 CHANGED 的步骤；包不锁版本，卸载是粗粒度撤销。
  这些在文档里说清楚，不宣称"事务级回滚"。

### 调度与界面

- `DeployRunner` 复用 `BatchRunner`（一次性 exec、并发、单台超时、取消）。
  plan/apply 所有主机共用同一段脚本；rollback 因为每台的备份路径/服务原
  状态不同，用 `BatchTarget::commandOverride` 给每台传各自的回滚脚本。
- apply 的元数据（备份、created、服务原状态）留在内存里，**不会**跨应用
  重启保存；重启后想回滚需要重新 apply/手工处理。P1 范围如此。
- `DeployDialog`：计划 JSON 编辑器（示例/打开/保存）、主机多选（仅 SSH）、
  并发/超时、树状结果（主机 → 步骤）+ 原始输出。安全约束：
  - **必须先对当前这份计划 + 当前这批主机成功生成计划才能执行**；
  - 改计划或改主机后需要重新生成计划；
  - 执行/回滚二次确认，默认 No；
  - 关闭正在跑的任务先确认，会取消。
- 入口：连接列表工具栏「部署」、Ctrl+K「部署…」。
- 验证：`tools/unit-tests/deploy_plan.cpp`（JSON 校验、标记解析、本机真跑
  apply 幂等/回滚/失败中止/路径带空格/内容带引号换行）、
  `tools/deploy-tests/run_deploy_e2e.sh`（私有 sshd 上 plan/apply/apply/
  rollback，以及覆盖已有文件后回滚恢复原内容）。

## 16. AI 生成部署计划（P1-7，2026-12-06）

目标：把"装个 nginx 反代 8080"这种自然语言需求变成 P1-6 的部署计划，但
**AI 只负责生成草案，不负责执行**。执行的每一步仍走部署引擎的 plan/apply
和人工确认。

### 提示词

`core/deployai.*`：

- `deployAiSystemPrompt()`：只输出一个 JSON 对象（不要 markdown/解释）、
  内嵌 schema（version/name/steps 四类步骤）、以及硬约束：
  - id 唯一且只含 `[A-Za-z0-9_.-]`；
  - package 用目标发行版的包名；
  - file 写完整内容，不用 shell 变量；
  - service 只在 facts 显示 systemd 时用；
  - command 只用于声明式步骤表达不了的事，**必须有 check**，能写 undo 就写；
  - 禁止 sudo（引擎自己处理权限）、reboot/shutdown、交互式命令、删用户数据；
  - 计划尽量最小、幂等，不编造主机/凭据/密钥。
- `deployAiUserPrompt()`：目标机 facts + 用户需求。facts 来自
  `ProfileStore::hostFacts()`（P0 的探测脚本），包含发行版、架构、包管理器、
  init、是否容器，让模型选对 apt/dnf/apk 和 systemctl。

### 解析与校验（不信任模型输出）

`parseAiDeployPlan()`：

- 空回复直接拒绝；
- 优先取第一个 ```json / ``` 代码围栏；否则取第一个 `{` 到最后一个 `}`；
- `QJsonDocument` 解析失败 → 报错；
- 交给 `DeployPlan::fromJson()` 做严格 schema 校验（缺字段、未知 type、
  重复 id、非法 mode 全部拒绝）；
- 只有校验通过才把 plan 标为可用。

**没有任何"AI 返回了就自动照做"的路径。**

### 界面

`DeployAiDialog`：

- 显示会发给 AI 的 target facts；
- 需求输入框；
- 流式显示模型原始输出，可停止/重新生成；
- 校验通过后「使用这个计划」才可用；点击只是把 JSON 填回部署面板；
- 未配置 AI（`aiconfig::load()` 不完整）时显示"去设置"，不发送请求。

回到部署面板后，用户仍然要：

1. 检查/编辑 JSON；
2. 点「生成计划」，看每台的 CHANGE/OK；
3. 点「执行」并二次确认；
4. 需要时回滚。

也就是说 AI 生成的计划**不能绕过** P1-6 的 plan gate 和确认。

目标机 facts 和模型输出都按**不可信输入**处理：facts 只拼进提示词，不执行；
模型输出必须过 `DeployPlan` 校验，最后还要人看一遍。模型可能在 facts 里
遇到提示注入（比如主机名/发行版字符串），所以"AI 不执行、必须人工确认"是
这条链路的硬边界，而不是靠提示词保证安全。

### 验证

`tools/unit-tests/deploy_ai.cpp`：提示词含 schema/约束/facts/需求；纯 JSON、
代码围栏、前后带说明都能解析；空回复/坏 JSON/空 steps/未知 type 被拒绝；
默认 mode 正常。`tools/unit-tests/deploy_ai_stream.cpp` 用本地假 SSE 服务端
验证 `AiClient` 的流式拼接 → 解析校验（不联网、不需要 key）。真实模型调用不放进单测（需要用户自己的 key），由
`DeployAiDialog` 的手动流程覆盖。

## 17. AI 工具调用 + 审批（P1-8，2026-12-06）

目标：AI 不再只能"凭空回答"——它可以请求读取目标机上的真实信息（文件、
服务状态、诊断命令），但**每一次执行都要用户逐条批准**，而且工具被限制成
只读。

### 协议：受限 JSON，而不是原生 function calling

为了兼容所有 OpenAI 兼容服务（不假设厂商支持 `tools` / `tool_calls`），
工具请求走一个显式文本协议：

```tool
{"tool":"read_file","args":{"path":"/etc/os-release"},"reason":"确认发行版"}
```

- system prompt（`core/aitools.cpp` 的 `aiToolSystemPrompt()`）定义工具和
  约束：一次最多一个、只读、不要声称已执行、工具结果会以用户消息返回；
- 模型正常回答里也可以带代码块；`parseAiToolRequest()` 按 ```tool/```json
  围栏或裸 JSON 抽取，未知工具直接忽略；
- 只有 SSH 会话注入 tool runner 时 system prompt 才包含工具段，本地终端
  不会被诱导发一个必然失败的请求。

### 工具与只读门

| 工具 | 参数 | 生成的命令 |
|---|---|---|
| `read_file` | 绝对路径 | `head -c 65536 '<path>'` |
| `check_service` | systemd 服务名 | `is-active` + `is-enabled` + `status \| head -n 24` |
| `run_diagnostic` | 单条命令 | 原样执行，但必须先过 `isReadOnlyDiagnostic()` |

`isReadOnlyDiagnostic()` 是**代码级硬门**，不依赖模型自觉：

- 拒绝 `; & | > < \` $() () {} [] \\` 等串联/管道/重定向/替换；
- 首命令必须在只读白名单（uptime/df/free/ps/ss/ip/systemctl/journalctl/
  cat/head/tail/grep/ls/stat/lsof/dmesg…）；
- `systemctl` 只允许 status/show/is-active/is-enabled/cat/list-*；
  `journalctl` 拒绝 --vacuum/--rotate/--flush 等；`ip link` 只允许 show；
  `mount` / `dmesg -C` 等写操作拒绝；
- 参数长度、路径绝对性和服务名都有格式约束，生成的命令统一 shell quote。

因此模型即使输出 `rm -rf /`、`systemctl restart nginx`、`df | tee /tmp/x`，
也会在到达审批框之前被拒绝；用户批准时看到的是**真正要执行的命令**。

### 审批与执行

- `AiPanel` 收到工具请求后：把 assistant 气泡替换成"请求执行只读工具：X"，
  弹 `QMessageBox`：工具名、原因、将执行的命令，默认按钮是「拒绝」。
- 批准后调用会话注入的 `ToolRunner`；`SshSession::runAssistantTool()` 用
  `BatchRunner` 开**一条新的短 SSH exec 连接**（复用代理/跳板机/密钥/known_hosts
  参数，`rejectUnknownHostKey=true`），60 秒超时；终端/监控/SFTP 那条连接
  的 channel 完全不受影响。
- 输出（stdout+stderr）截断到 8KB，连同退出码作为"工具结果"回填给模型，
  再发起一轮请求；最多 4 轮，防止模型无限调工具。
- 用户拒绝 / 参数不合法也会回填给模型（"不要再次请求同一个工具"），让它
  在已知信息下给出回答或说明缺什么。
- 本地终端：基类 `TerminalSessionBase::runAssistantTool()` 直接返回
  "当前会话不支持"，AI 面板也不展示工具协议。

### 边界

- "只读"是保守白名单，不是沙箱；目标机本身被攻陷时，读到的内容也不可信，
  最终判断仍在用户。工具结果会作为不可信数据回填模型。
- 没有写工具（改文件/重启服务/装包）——这些走 P1-6 部署引擎和人工确认，
  不在对话里直接执行。
- 工具执行是第二条 SSH 连接，首次认证/跳板机可能多花几百毫秒；可接受。

### 验证

- `tools/unit-tests/ai_tools.cpp`：围栏/裸 JSON/未知工具；read_file 绝对路径
  与引号转义；check_service 注入拒绝；诊断白名单的正反例（restart/rm/管道/
  串联/命令替换/清日志/改网络/清 dmesg/装包全部拒绝）；结果截断。
- `tools/ai-tool-tests/run_ai_tool_e2e.sh`：私有 sshd 上 SshSession 真的用
  第二条连接执行 `printf TOOL-E2E; id -un`，回传退出码 0 和输出；再跑一个
  不存在的命令，验证退出码 127 和 stderr 也回传。

## 18. 主机指纹变化强提示（P2 安全，2026-12-06）

SSH 的 known_hosts 由 libssh 维护；这一轮补的是"变化时到底让用户看到什么、
怎么确认、怎么留痕"。

### 旧指纹从哪来

`SshWorker::verifyHostKey()` 在 `SSH_KNOWN_HOSTS_CHANGED/OTHER` 时：

1. 用 `ssh_get_server_publickey()` 算服务器**新**指纹（SHA256，OpenSSH 格式）；
2. 逐行读 known_hosts（默认 `~/.ssh/known_hosts`，测试可指到临时文件），
   把 `[host]:port`（22 端口是 `host`）和每行交给
   `ssh_known_hosts_parse_line()`；匹配成功后从 entry 的 publickey 算**旧**
   指纹。这样通配符、`[host]:port`、`HashKnownHosts` 的哈希条目都能处理。
3. 信号带回 `status / newFingerprint / oldFingerprint / host / port`。

踩过的坑：`ssh_known_hosts_parse_line()` 成功返回的是 `SSH_OK(0)`，不是
`enum ssh_known_hosts_e` 的 `SSH_KNOWN_HOSTS_OK(1)`；比错常量时 entry 其实
已经解析出来，但代码永远走不到取指纹那一支，旧指纹一直是空。

### 确认对话框

`app/hostkeydialog.*`：

- **Unknown（首次连接）**：说明"本地还没有记录"，展示指纹；默认可以继续，
  "信任并记住这台主机"默认勾选。
- **Changed / Other（变化/换密钥类型）**：
  - 旧指纹、新指纹**并列**、可选中复制；
  - 标题/警告用红色强调"可能是中间人"；
  - 默认按钮是「拒绝」，焦点也在拒绝上，误按回车不会接受；
  - 「仍然继续」初始禁用，**必须勾选"我已通过可信渠道核对新指纹"**才启用；
  - 「同时更新本地 known_hosts」默认不勾选：即使这次继续，也不把警告
    永久消掉；要更新必须再显式勾一次。
- 返回 `accepted` 和 `remember`；`SshSession` 调 `answerHostKey(accepted,
  remember)`，并发出 `hostKeyDecision` 信号。

### 审计日志

`SessionWindow` 收到 `hostKeyDecision` 后，对 Changed/Other 调
`TrustStore::logFingerprintDecision(host, port, "ssh", old, new, accepted)`。
记录落本地 SQLite 的 `fingerprint_audit_log`（跟 RDP 共用），设置页
「安全与密钥链 · 打开审计日志」能看到时间、主机、旧/新指纹、接受还是拒绝。
首次连接不写审计（不是"变化"事件）。

### 验证

- `tools/unit-tests/host_key_dialog.cpp`：Changed 默认拒绝/未勾选不可继续/
  旧新指纹展示/勾选后可继续/remember 逻辑；Unknown 默认记住；Other 同
  Changed。
- `tools/unit-tests/fingerprint_audit.cpp`：审计记录字段、接受/拒绝、落盘。
- `tools/host-key-tests/run_host_key_e2e.sh`：先记录 host key A，停掉 sshd
  换 host key B 在同一端口重启，known_hosts 仍是 A；`SshWorker` 报 Changed，
  取到非空旧指纹且与新指纹不同；拒绝后连接失败。

## 19. 密钥口令管理与硬件密钥可见性（P2 安全，2026-12-06）

### 口令统一管理

- 加密私钥的口令本来就存在系统密钥链，key 是
  `sshkeymanager::passphraseRef(privatePath)`；这一轮把它做成可见、可管理的：
  - SSH 密钥页多一列「口令」：未加密 `—`，加密显示「已保存/未保存」；
  - 「设置口令…」：输入后用 `sshkeymanager::inspect()` 验证，验证通过才写入
    密钥链；不通过不覆盖旧值；
  - 「忘记口令」：从密钥链删除，并说明下次连接要重新输入/导入；
  - 保存口令后重新 `inspect()`，加密私钥也能显示真实类型/指纹。
- 连接认证失败且配置了私钥但没有密码时，错误文案直接指向「设置 › 安全与
  密钥链 › SSH 密钥」或 ssh-agent，避免只留一句 Access denied。

### SSH agent / FIDO2 可见性

`ssh/sshagent.*`：

- `ssh-add -L` 列出 agent 公钥，解析 type/base64/comment；
- 用 `ssh-keygen -lf -` 逐把算 SHA256 指纹（失败留空）；
- `sk-ssh-*` / `sk-ecdsa-*` 标为硬件密钥；
- agent 没起来/没密钥时返回空并给出原因，不弹错误。

密钥页下方展示这些公钥，提示 FIDO2/SK 私钥在硬件里、需要先 `ssh-add`。

### 已知限制：libssh 的 agent 认证

实测 libssh 0.12.2（Debian）在本机：

- 起一个临时 `ssh-agent`，加入一次性 ED25519 client key（authorized_keys
  里同一把公钥），用 `SshWorker` 不配私钥路径连接私有 sshd；
- `ssh_userauth_agent()` 返回 `SSH_AUTH_DENIED`，`ssh_userauth_publickey_auto()`
  同样；sshd 日志里没有 agent key 的认证尝试；
- 显式设置 `SSH_OPTIONS_IDENTITY_AGENT`、`ssh_set_agent_socket()`（阻塞/
  非阻塞 Unix socket）、先 `ssh_userauth_none()` 都无改善；
- 换成 RSA client key 仍然失败。

因此**当前版本不能宣称 FIDO2/硬件密钥可以登录**：本轮只交付 agent 公钥
可见性、密钥口令管理。要真正支持硬件密钥，需要在后端层面做决定，可选：

1. 给 libssh 的 agent 路径提 issue/升级，确认 0.12.2 的 agent 认证为何
   不发送 agent identity；
2. 为硬件密钥 profile 增加 OpenSSH 子进程传输（会失去 libssh 的 SFTP/
   监控/AI 工具同连接能力，需要单独设计）；
3. 换用支持 SK 签名的 SSH 后端。

在这些方案落地前，界面提示写的是"硬件密钥连接可能失败，请先用连接测试
确认"，不误导用户。

### SSH agent 转发（2026-12-11）

交互式 SSH 会话可在「设置 › 安全与密钥链 › SSH agent 转发」开启。实现分三层：

1. `SshSession` 只在本机存在 `SSH_AUTH_SOCK`、设置为开启时把 `forwardAgent`
   传给 worker；批量执行、部署、AI 工具走一次性 exec，`forwardAgent` 强制为
   false。
2. `SshWorker` 注册 libssh 的 `channel_open_request_auth_agent` 回调，在终端
   channel 上发送 `auth-agent-req@openssh.com`；服务器随后打开的 agent channel
   由回调创建并交给 worker 的非阻塞桥接循环：channel → 本机 agent socket，
   agent → channel。
3. 新建/重连 SSH 会话前，`SessionWindow` 弹出风险对话框，默认按钮是「取消」：
   远端主机上的程序可以请求本机 agent 用私钥签名，从而借用你的身份访问其他
   服务器。只应连接可信主机；用完关闭全局开关。

E2E：`tools/ssh-agent-tests/run_agent_forwarding_e2e.sh` 起私有 sshd 和
ssh-agent，在远端执行 `ssh-add -l`，确认能看到本机 agent 的 SHA256 指纹。
Windows 上 libssh 只支持 `SSH_AUTH_SOCK` Unix socket，不支持命名管道/Pageant，
因此该开关不会生效。

### SSH keyboard-interactive / TOTP（2026-12-11）

很多服务器的 TOTP、短信验证码或二次密码走 SSH 的 `keyboard-interactive`
认证，而不是 `password`：

- `SshWorker::authenticate()` 收到 `SSH_AUTH_INFO` 后读取服务器给的
  name/instruction/prompts/echo 标记，通过 `keyboardInteractivePrompt` 信号
  交给 GUI；
- `SshSession` 为每个 prompt 生成输入框（`echo=0` 时用密码框），用户提交后
  调 `answerKeyboardInteractive()`，worker 用 `ssh_userauth_kbdint_setanswer()`
  逐项回答并继续认证；
- 支持多轮提示（例如先密码再验证码），取消对话框会中止本次认证；
- 「测试连接」（`SshConnectionTester`）复用同一套 prompt/应答流程，能检测到
  服务器启用 TOTP，并完成一次完整登录验证；已保存密码时自动填入密码，只让
  用户输入验证码；
- 验证码只在内存里用于本次认证，不写入 QSettings/日志/磁盘；手机 TOTP
  客户端（Google Authenticator 等）只需在服务器端绑定，TatoTerm 只负责
  输入服务器要求的 code；
- **手机蓝牙触摸确认**不是这套协议的一部分，需要额外的手机端应用和 BLE
  通道，尚未实现。

### 验证

`tools/unit-tests/ssh_agent.cpp`：普通/sk-ssh/sk-ecdsa 公钥解析、硬件类型
判断、完整公钥行保留；`listKeys()` 在没有 agent 时返回空/错误一致。
密钥页的口令状态/设置/忘记是界面链路，靠手动/截图验证（会访问系统
密钥链，未放进无头单测）。

## 20. 会话录制与审计导出（P2-2，2026-12-06）

### 格式

录制写 **asciinema cast v2**：

- 第一行 header：`version=2`、`width/height`、`timestamp`、`env`，外加
  `tatoterm` 扩展字段：`user`（本机登录用户）、`host`（会话目标，
  SSH 是 user@host:port）、`session`、`protocol`、`appVersion`、`startedAtMs`；
- 之后每行一个事件：`[time, "o", data]`，开头和结尾各有一条 `m` marker；
- 旁车 `<file>.cast.meta.json`：`format=tatoterm-recording-v1`、时长、事件数、
  `finished`、结束时间、尺寸。列表页只读旁车 + header，不解析整个 cast。

**只录输出，不录按键**。命令回显会出现在输出里，足够回答"执行了什么"；
密码输入不回显，不会被录成明文。若用户在 `stty -echo` 的交互程序里输入，
或 shell 没开回显，则命令本身可能不在录像里——这是刻意的隐私/安全取舍，
在界面提示和文档里写明。

### 写入与安全

- `core/sessionrecorder.*`：
  - 目录 `AppDataLocation/recordings`，目录 0700、文件 0600；
  - 文件名 `yyyyMMdd-HHmmss-<sanitized-title>-<uuid8>.cast`；
  - 终端输出可能把 UTF-8 多字节拆成多个 chunk，用有状态的
    `QStringDecoder` 拼完整再写，避免半个字符；
  - `stop()` 写结束 marker、flush、写旁车；析构时自动 stop（崩溃时
    `finished=false`，列表会标"未完成/异常退出"）。
- `core/recordingstore.*`：
  - 扫描 `*.cast`，读 header/旁车；坏文件跳过，不让一条坏录像拖垮列表；
  - 按开始时间倒序；
  - `exportEntry()` 复制 cast + meta；`exportAuditJson()` 生成
    `tatoterm-audit-v1`（header + metadata + 事件数组）；`remove()`。
- UI：
  - 终端状态栏「录制 / ● 录制中」，只对支持录制的会话显示；
  - 第一次开始弹安全提示（可保存终端输出、可能含敏感信息、文件 0600），
    默认 No；
  - 停止时提示文件路径；
  - `RecordingsDialog`：时间/会话/用户/目标/时长/大小/状态，导出 cast、
    导出审计 JSON、打开目录、删除；
  - 入口：状态栏按钮；Ctrl+K「会话录制…」。
- 未做：自动上传/集中审计服务器、录制回放器、按键级审计。cast 可交给
  asciinema 播放；审计 JSON 用于外部归档。

### 验证

- `tools/unit-tests/session_recording.cpp`：cast v2 header、who/what 元数据、
  事件时间单调、UTF-8 分块、旁车 finished、停止后写入忽略、列表字段、
  导出 cast/审计 JSON、删除、坏 cast 跳过。
- `tools/unit-tests/terminal_recording.cpp`：真实 `LocalTerminalSession` 开
  录制、执行 `echo REC-E2E-OK`、停止后 cast 含输出且元数据 finished。

## 21. 团队共享运行手册/片段（P2-3，2026-12-06）

### 为什么复用知识库

P2 开始时片段只能"存到知识库"再靠知识库共享范围间接共享。这一轮把它做成
**原生的团队片段入口**，但仍然复用知识库作为载体：

- 知识库已经有团队共享范围、服务端权限现算、同步/LWW/墓碑/冲突这一整套，
  再新开一套 snippet 服务端表等于把安全与同步再实现一遍；
- 片段正文是一段命令，做成 markdown 文档天然可读、可搜索、可讨论；
- 服务端不需要升级，团队里暂时没升级的客户端至少还能当普通文档看。

**没有新增服务端接口或表**，用的是现有的 `/api/kb/shared/`。

### 载体格式

一篇共享到团队的 KB 文档：

- `tags` 包含 `tatoterm-snippet`（`teamsnippet::markerTag()`）；
- `share_scope=team`、`shared_team` 是团队 id、只读；
- 正文：

  ```
  <description>

  ```snippet
  {"id":"...","name":"...","description":"...","command":"...","tags":["..."]}
  ```
  ```

`core/teamsnippet.*` 的 `bodyFor()`/`parseBody()` 负责转换：

- 读取端只认带 marker 的文档，普通知识库文档不会被误当片段；
- JSON 坏、没有 snippet 块、命令为空都拒绝；
- name 缺省用文档标题，tags 缺省用 KB tags（去掉 marker）；command 必须
  显式存在。

### 共享流程（SnippetDialog → SessionWindow）

1. 片段管理窗口新增「团队片段…」和「共享到团队…」；
2. 分享要求已保存片段、已登录、已加入至少一个团队；
3. 选团队（多个时下拉），确认"命令/说明不含密码、token、客户信息"；
4. 按 `snippet.id + teamId` 查找已有共享 KB 文档，找到就更新，找不到就
   `createDocument`；
5. 写正文 + metadata（tags、team scope、只读）、`syncNow()`；
6. 团队成员下次知识库同步/搜索时看到；服务端只允许共享到自己 active 的
   团队（`server/knowledgebase/api.py` 已有校验）。

### 团队片段窗口

`TeamSnippetsDialog`：

- **自己的共享片段**：直接读本地 `KbDocumentStore`（服务端共享列表刻意
  排除 owner 自己），显示"我 · 团队"；
- **别人共享的**：`SyncClient::fetchSharedDocuments("team", query, 1)` 拉列表，
  只保留 tags 带 marker 的；选中时再 `fetchSharedDocument(id)` 拉全文并解析；
  不落本地，退出团队后自然消失；
- 搜索框：本地按标题/说明/命令/tags 过滤，远端用 `q` 查询；
- 操作：插入终端输入行（不执行）、复制到「我的片段」；共享文档只读；
- 未登录时只显示自己的共享片段，并明确提示。

### 已知边界

- 共享列表服务端默认一页 20 条；窗口显示本页和 total，用搜索缩小范围。
  要"加载更多"需要给 `fetchSharedDocuments` 加分页参数，P2 先不做。
- 取消共享没有专用按钮：到知识库把对应文档的共享范围改回"仅自己"或删除，
  等价于取消；文档里写明。
- 团队片段不能直接编辑（服务端共享文档一律只读）；要改先复制到我的片段，
  改完再共享（会按 snippet id 更新自己那条）。
- 团队片段是 KB 文档，会出现在知识库列表里；这是复用载体的代价，换来的是
  现成的权限/同步/讨论。

### 验证

- `tools/unit-tests/team_snippet.cpp`：body 生成、roundtrip、标题/标签兜底、
  无 snippet 块/坏 JSON/空命令拒绝。
- `TeamSnippetsDialog` 截图/手动：自己的共享片段、未登录提示、插入/复制。
- 共享 API 的服务端行为（团队可见性、owner 排除、只读）已有
  `server/knowledgebase/tests.py` 覆盖，本项未改服务端。

## 22. 无障碍（P2-4，2026-12-06）

### 高对比度主题

- `appearance/colorScheme` 新增值 `high-contrast`；设置 › 外观第四张卡片。
- `theme::highContrast()`：
  - `bg() #000000`、`surface() #0a0a0a`、`text() #ffffff`；
  - `accent()/accent400()/accent700()` 返回黄色 `#ffd400`，自绘控件
    （tab 指示、焦点环、强调文字）也跟着换；
  - `dividerColor()/tableRuleColor()` 用高不透明度的白，边框在纯黑上可见。
- QSS：`tatoterm-highcontrast.qss` 追加在浅色 QSS 之后（不走 dark），覆盖
  按钮/输入/列表/表格/tab/菜单/滚动条/复选框/进度条/图标栏等关键控件；
  `#IconRail` 这种被原 QSS 用更具体选择器设成浅色的容器单独覆盖。
- 对比度（WCAG 2.x 相对亮度）：
  - 正文黑/白 21:1（AAA 要求 7:1）；
  - 强调黄/黑 14.7:1（AAA 要求 4.5:1）。
  `tools/unit-tests/accessibility.cpp` 会算这两个比例，避免以后改色时悄悄
  低于门槛。
- 终端本身的颜色方案仍由终端设置决定；高对比度主题只保证 UI 框架和状态
  文字可读。需要终端也高对比时，用户可在终端主题里选高对比配色（后续可
  把两者联动，这一轮不做）。

### 屏幕阅读器标签

关键入口统一补 `accessibleName`/`accessibleDescription`：

- `SessionStatusBar`：状态栏本身、侧面板、AI、端口转发、会话录制、命令失败、
  会话监控、取消传输；
- `ConnectionManagerView` 图标栏：连接、知识库、团队、消息、私信、升级、
  账号与同步、设置；
- `CommandPaletteDialog` 搜索框/结果列表（含 ↑↓/Enter/Esc 说明）；
- `HostListView` 搜索框/连接列表；
- `SettingsDialog` 设置分类；
- `TermWidget` 终端输出区（说明 Ctrl+F 搜索、Tab 切焦点）。

QMenu/QAction 使用文字标签，Qt 会自动生成可访问名称；不是每个内嵌控件都
做了逐一审计，这一轮覆盖的是主窗口导航和终端这些高频路径。后续可用
`QAccessible` 事件/Accerciser 做一次全量审计。

### 验证

`tools/unit-tests/accessibility.cpp`：

- 切到 high-contrast，检查黑底/白字/黄强调、正文/强调对比度、QSS 包含
  高对比规则；
- `SessionStatusBar` 的可见 QToolButton 都有 accessibleName，状态栏和
  `TermWidget` 都能拿到 `QAccessibleInterface`；
- 恢复 system 主题，避免污染后续测试。

另外用真实主窗口在高对比度下截图检查图标栏/按钮/表格/搜索框的实际观感。

## 23. 菜单图标约定（2026-12-07）

所有 `QMenu` 的动作都要带图标，包括右键菜单、工具菜单、托盘菜单和
`QMenuBar`。统一走 `app/menuicons.*`：

- `menuicons::icon(path)`：把 SVG 当蒙版，按主题生成 Normal/Selected 两套
  pixmap（浅/深色普通态正文色、选中态浅色；高对比度普通态白色、选中态
  黑色）；
- `menuicons::setActionIcon(action, path)` / `setMenuIcon(menu, path)`；
- 菜单是每次打开现建的，调用方不用监听主题变化；常驻菜单（左侧栏「工具」）
  在主题变化时重建图标。

新加菜单项时不要只写 `menu.addAction(text)`：先建 `QAction`，再用
`menuicons::setActionIcon()` 设图标。没有合适图标就先补一个 24×24 线框 SVG
到 `assets/icons/ui/` 并登记到 `assets/icons.qrc`，不要留空图标。


## 24. RDP 剪贴板（2026-12-07）

RDP 之前只挂了 GDI/输入通道，没有 cliprdr；2026-12-11 补上**文本、图片和文件剪贴板**：

- `rdpworker.cpp` 在 `FreeRDP_RedirectClipboard` 打开时挂 `cliprdr` 静态通道；
- 在 `handlePreConnect()` 的 `freerdp_client_load_addins()` 之后取
  `CliprdrClientContext`，注册 MonitorReady / ServerFormatList /
  ServerFormatDataRequest / ServerFormatDataResponse 四个回调；
- 文本：`CF_UNICODETEXT` / `CF_TEXT`；
- 图片：发布/请求 `CF_DIB`，用 `QImage` 生成/解析 BMP，剥掉/补回 14 字节文件头；
- 文件：发布 `FileGroupDescriptorW`，通过 `FILECONTENTS_SIZE` / `FILECONTENTS_RANGE`
  处理本机→远端；远端→本机先请求 descriptor，再逐文件请求 size/range，下载到临时目录后
  把 file URLs 写回 `QClipboard`；
- 目录树、HTML、超大片暂不支持；
- 本机 → 远端、远端 → 本机都按 `remotedisplay/clipboardpolicy.h` 的三态设置
  分别判断，不是总开关；
- `RdpClient` 是 GUI 线程的门面：监听 `QClipboard::dataChanged` 把文本交给
  worker，worker 的 `clipboardTextReceived` 再写回 QClipboard；写回时置
  `applyingRemoteClipboard` 防止来回循环；
- 文本编码抽到 `rdp/rdpclipboard.*`，有纯单测。

**验证边界**：文本/DIB 编解码单测通过，Linux 构建通过；RDP cliprdr 的真实
图片/文件传输仍需要用真实 RDP 服务端（Windows 或 freerdp-shadow-x11）验收，
不宣称“RDP 图片/文件剪贴板已验收”。

### 手动兜底：把本机文本当键盘输入

Wayland 下 QClipboard 可能读不到其他应用拥有的剪贴板；老服务端（如
Windows Server 2008）也可能收了格式列表却不来请求数据。RDP 悬浮工具栏新增
「粘贴本机文本」按钮：读取本机剪贴板后，通过
`freerdp_input_send_unicode_keyboard_event()` 逐字符发送（换行/Tab 转成对应
扫描码），完全不依赖 cliprdr。它是显式动作，不做自动轮询；日志会打
`[rdpclient] 手动发送剪贴板到远端` 和 `[rdpworker] 手动发送本机文本`。
