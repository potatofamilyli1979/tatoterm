# TatoTerm 路线图 / TODO

按优先级推进。完成一项就把对应复选框勾上，并在「进展」里补一句验证方式。
每一项的复选框与 `README.md` 的 TODO 列表保持一致。

## P0：基础体验的硬缺口

- [x] **终端内搜索**：Ctrl+F 搜回滚缓冲区，高亮、上一个/下一个、Esc 关闭。
- [x] **可点击链接**：识别 URL、`文件:行号`、IP:端口，点击打开浏览器/复制/新建连接。
- [x] **SSH 配置导入**：导入 `~/.ssh/config`（Host/ProxyJump/IdentityFile）与 known_hosts。
- [x] **密钥管理**：生成/导入密钥、复制公钥到服务器、passphrase 记忆。
- [x] **长命令完成通知**：命令超过阈值或窗口不在前台时发桌面通知（成功/失败/退出码）。
- [x] **会话恢复增强**：现有「启动时恢复上次会话」只恢复本地终端与 SSH 的**连接**，且只在正常退出时保存 profile id；这项补：tab 顺序/当前 tab、窗口大小与位置、侧边栏状态，以及崩溃/强杀后的恢复（不恢复进程；远程桌面仍按设置约定不自动重连）。
- [x] **SFTP 体验**：拆成四块——(1) 拖拽上传（下载走右键菜单；"拖出去"要求本地文件在拖动开始时就存在，异步下载做不到，理由见 ARCHITECTURE）；(2) 传输队列与进度 UI（SshWorker 已有 sftpTransferProgress/sftpTransferFinished 队列，面板还没展示）；(3) 断点续传；(4) 远程文件本地编辑后回传（临时副本 + 保存即上传）。

## P1：运维效率与差异化

- [x] **部署引擎**：声明式 `ensure_package / ensure_service / ensure_file`，先 plan 再 apply，幂等、可回滚、有执行日志。
- [x] **AI 生成部署计划**：AI 只产出 schema 约束的结构化计划，引擎校验并展示 diff，人确认后执行。
- [x] **AI 工具调用 + 审批**：AI 可提议读文件/查服务/跑诊断命令，执行前逐条确认。
- [x] **多主机批量执行**：选 N 台跑同一命令，二次确认、并发上限、结果汇总。
- [x] **端口转发规则持久化**：规则存进连接配置，连上自动启动。
- [x] **监控增强**：历史曲线、阈值告警、多挂载点磁盘、Top 进程。
- [x] **命令片段 / 运行手册**：可保存、参数化、与知识库打通；团队共享这一轮走「存到知识库 + 知识库共享范围」，独立的片段同步留到 P2。
- [x] **全局命令面板**：一个快捷键搜连接、知识库、片段和动作（片段等 P1-3 落地后接入，面板的合并/排序已经是可扩展的）。

## P2：协作、安全与平台

- [x] **会话录制与审计导出**：asciinema 式录制，记录谁在何时执行了什么。
- [x] **团队共享运行手册/片段**：操作类资产的共享入口（现在只有文档与终端协助）。
- [x] **密钥口令统一管理、主机指纹变更强提示**。
- [x] **手机验证器（TOTP）**（FIDO2 暂时没有设备）：TOTP 已接入 SSH 键盘交互认证，服务器要求验证码时弹窗输入；手机蓝牙触摸确认不做了。
- [ ] **macOS 补齐**：签名/公证、自动更新（暂缓）；Cmd 快捷键、菜单栏、开机自启已实机验证；SPICE 待补。
- [ ] **Windows 补齐**：Authenticode（暂缓）、WSL/Terminal 集成；安装器与在线升级已实机验证。
- [x] **无障碍**：屏幕阅读器标签、高对比度主题。

## 下一阶段 TODO（2026-12-10 记录）

按当前讨论顺序排列；第 1、2、8 项是暂缓/后置项，不是立即开工项。

1. [ ] **macOS 签名/公证 + 自动更新**：等 Apple 证书和正式分发安排；当前 Release 仍是 ad-hoc 未签名 dmg。
2. [ ] **Windows Authenticode + 干净 VM 升级验收**：安装器/在线升级流程已在 Windows 实机验证（应用内下载 → 退出 → 运行安装器）；Authenticode 等证书，暂不阻塞发布。
3. [x] **手机验证代替 FIDO2**：**TOTP 已支持**——SSH 的 keyboard-interactive 多轮提示会弹窗输入验证码，兼容 Google Authenticator 等手机 TOTP；已在真实 2FA 服务端验证。
4. [x] **SSH agent forwarding**：接通 `ssh_channel_request_auth_agent()` 和 `SSH_AUTH_SOCK` 双向桥接；仅交互式会话启用，默认关闭；连接前弹出风险警告，默认取消。建议只连可信主机，用完在设置里关闭。
5. [ ] **macOS SPICE**：`TATOTERM_WITH_SPICE=ON`，补 Homebrew 依赖、打包与实机验证。
6. [x] **RDP 文件/图片剪贴板**：CF_DIB 图片、FileGroupDescriptorW 文件列表、文件内容分块下载/上传均已实现；0.9.8 补上了文件剪贴板的能力协商（`CB_TEMP_DIRECTORY`、`CB_FILECLIP_NO_FILE_PATHS`/`CB_HUGE_FILE_SUPPORT_ENABLED` 回确认、文件列表名 Unicode/ANSI 双匹配），远端复制文件到本地已实机验证。目录树、HTML 和超大片暂不支持。
7. [x] **Linux VNC CapsLock**：已停止转发 CapsLock；X11 的 `nativeVirtualKey()` 已按本地 Lock 状态给出大写/小写 keysym，再发 `XK_Caps_Lock` 会让远端重复切换，表现为不生效。与 Windows 分支策略统一。
8. [ ] **macOS 应用内自动更新**：dmg 挂载、`.app` 替换、签名校验、失败回滚；放在后续版本实现。
9. [x] **UsbDk 随包**：安装器新增「可选组件 · UsbDk」（默认不勾选）。`UsbDk_1.0.22_x64.msi` 始终随包安装到 `usbdk/`（以后想开 USB 重定向可手动补装），勾选时由安装器用 `msiexec /qn` 静默安装驱动；安装器默认按当前用户装，所以这一步用 `runas` 单独提权，失败只提示、不影响 TatoTerm 本体。
10. [x] **Windows SPICE 音频**：spice-gtk 的 GStreamer 播放/录音链路已随包（`autodetect`/`directsound`/`audioconvert`/`audioresample`/`app`/`volume`/`coreelements`/`playback`），`main.cpp` 把 `GST_PLUGIN_SYSTEM_PATH_1_0` 指到 exe 旁的 `gstreamer-1.0/`。验证：仅用随包插件时 `audiotestsrc ! autoaudiosink` 能正常打开设备出声、`autoaudiosrc ! audioconvert ! fakesink` 能打开录音源；真实 SPICE 服务端听感待有声音的虚拟机验收。

## 进展

（完成一项后在这里追加日期、提交号、验证方式。）

- 2026-12-31 · **全屏状态栏不再被状态更新重新显示**：`SessionStatusBar::setSessionInfo()` 原来无条件 `show()`，RDP 全屏自动重连触发状态变化时会把已隐藏的状态栏重新露出来；改为全屏期间只更新文字、不显示，退出全屏由 `SessionWindow` 恢复。对所有会话协议（RDP/VNC/SPICE 等）生效。验证：`accessibility` 单测覆盖“非全屏显示 / 全屏保持隐藏 / 退出恢复”，Linux 构建。

- 2026-12-31 · **RDP 动态分辨率跟随窗口与扩展屏**：初始分辨率与窗口缩放/全屏都取 **RDP 显示区域尺寸**（窗口模式 = 窗口内画面区域，全屏 = 所在屏幕；不再固定 `primaryScreen()`，并等显示区域布局完成后再发起首次连接）；Win8.1+ 走 Display Control（跟随本机 = 物理像素 + DPR 缩放，物理分辨率 = 物理像素 + 100%），Win7/2008 R2 没有 Display Control 通道，等窗口尺寸稳定 800ms 后自动重连把新尺寸作为初始桌面尺寸。验证：`rdp_desktop_size` 单测覆盖模式/DPI/重连判定，Linux 构建；真实 Win7/扩展屏待用户验收。

- 2026-12-31 · **RDP 缩放平滑**：画面被放大/保持比例时启用 `QPainter::SmoothPixmapTransform`，避免 2x HiDPI 下最近邻硬边；真正 1:1 清晰仍需分辨率选「物理分辨率」。

- 2026-12-31 · **RDP 字体平滑默认开启**：`rdpFontSmoothing` 在 worker 和设置页的默认值从 false 改为 true（FreeRDP 的 `AllowFontSmoothing`，对应 `/fonts`）；已显式关闭的用户仍保留关闭。README 同步。验证：Linux 构建。

- 2026-12-31 · **RDP 缩放模式工具栏切换**：RDP 悬浮工具栏新增「原始比例」（KeepAspect）和「拉伸」（Stretch）两个互斥按钮，选中态跟随当前 `RemoteDisplayView::scaleMode()`；切换写入 `remoteDesktop/scaleMode`，下次会话沿用。设置页的「默认缩放」仍决定初始值。验证：Linux 构建；真实 RDP 画面待用户验收。

- 2026-12-21 · **终端等待输入通知**：`TerminalSessionBase` 保留最近终端输出，1.2 秒静默后调用 `core/terminalprompt` 启发式识别 apt/dpkg 选项、确认、sudo 密码、验证码、按任意键等提示；窗口不在前台/当前 tab 不可见时通过系统托盘通知，同一提示只通知一次，用户输入后清除。SSH 会话走同一条字节流路径，同样适用（无法确知远端进程状态，可能漏报非标准提示）。设置 › 终端新增开关。验证：`terminal_prompt.cpp` 单测、Linux 构建；真实通知待用户验收。

- 2026-12-11 · **RDP 文件剪贴板修复 + TODO 状态校正（0.9.8）**：远端复制文件到本地不生效的根因是文件剪贴板能力协商不完整——客户端没发 `CB_TEMP_DIRECTORY`；服务端宣告 `CB_FILECLIP_NO_FILE_PATHS`/`CB_HUGE_FILE_SUPPORT_ENABLED` 后客户端没回确认，服务端因此只转发 shell 格式、不发 `FileGroupDescriptorW`。修复后实机验证远端复制文件可粘贴到本地。README/路线图把「RDP 文件/图片剪贴板」「手机验证代替 FIDO2」标为完成，删除蓝牙触摸确认条目（不做）。

- 2026-12-11 · **UsbDk 可选随包（Windows）**：`packaging/windows/thirdparty/` 收录 Red Hat 签名的 `UsbDk_1.0.22_x64.msi`（Apache-2.0，sha256 记录在 README）；`cmake/InstallWindows.cmake` 在开 SPICE 时把它装到 `usbdk/`；`tatoterm.iss` 新增默认不勾选的「可选组件 · UsbDk」，勾选后 `[Code]` 里用 `ShellExec('runas', msiexec, /i ... /qn /norestart)` 提权安装，失败给提示但不中断安装。验证：静默安装后 `{app}\usbdk` 有 MSI、驱动未装；带 MSI 的安装器编译通过；MSI Authenticode 签名（Red Hat）有效。

- 2026-12-11 · **Windows SPICE 音频接通**：确认 MSYS2 已装 `gst-plugins-good`（autodetect/directsound 就位），`InstallWindows.cmake` 的 12 个插件覆盖 spice-gstaudio 的播放/录音链路；`main.cpp` 早已把 `GST_PLUGIN_SYSTEM_PATH_1_0` 指向 exe 旁插件目录。验证：用**仅随包插件**跑 `audiotestsrc ! autoaudiosink`（退出 0，设备打开出声）、`autoaudiosrc ! audioconvert ! fakesink`（录音源正常打开）；真实 SPICE 服务端听感待验收。

- 2026-12-11 · **RDP 图片/文件剪贴板（代码）**：worker 发布/请求 CF_DIB，QImage↔DIB 编解码单测；文件用 FileGroupDescriptorW + FILECONTENTS_SIZE/RANGE 双向传输，远端文件写入临时目录后设置 QClipboard file URLs，本机文件按远端请求返回大小/范围。README/架构文档同步。验证：DIB 单测、Linux 构建；真实 RDP 服务端（图片/文件）待验收。

- 2026-12-11 · **新建连接默认端口**：新建 SSH 默认端口 22；切换协议时按 SSH 22 / RDP 3389 / SPICE/VNC 5900 自动换默认值，只覆盖空值或上一个协议默认值，手填端口不丢；编辑连接 port=0 时按协议显示默认端口。验证：新建连接截图（SSH 端口 22）、构建。

- 2026-12-11 · **SSH TOTP / keyboard-interactive**：`SshWorker` 支持 `SSH_AUTH_INFO` 多轮提示，向 GUI 发 `keyboardInteractivePrompt`；`SshSession` 弹出按 prompt 数量/是否回显生成输入框的验证对话框，用户提交后通过 `ssh_userauth_kbdint_setanswer()` 继续认证。手机 TOTP/短信验证码/多轮密码提示走同一路径，验证码不落盘。手机蓝牙触摸确认尚未实现（需要手机端配套）。验证：Linux 构建；已用 192.168.199.167（david，Debian 13）的真实 2FA 服务端完成 worker 级和「测试连接」tester 级登录测试（Password 自动填 + Verification code 两轮）。

- 2026-12-11 · **SSH agent 转发 + 风险警告**：`SshWorker` 注册 `channel_open_request_auth_agent` 回调，把服务器打开的 agent channel 桥接到本机 `SSH_AUTH_SOCK`；`SshSession` 只在交互式会话、本机 agent socket 存在且全局开关开启时请求转发。新建/重连 SSH 会话前弹出风险对话框（默认取消）；助手工具/批量/部署不继承转发。新增 `tools/ssh-agent-tests` 端到端测试，私有 sshd 上 `ssh-add -l` 确认能看到本机 agent 密钥。验证：该 E2E、Linux 构建、文案翻译。

- 2026-12-11 · **Linux VNC CapsLock 修复**：`vnc/vncview.cpp` 的 Linux 分支不再转发 `XK_Caps_Lock`，并让兜底表对该键返回 0；大小写只由本地 `nativeVirtualKey()`（XCB 已应用 CapsLock）决定，避免远端再切一次锁定状态。验证：Linux 构建；VNC 实机按键待用户复核。

- 2026-12-11 · **README 中英双语 + 英文界面截图 + 关于页目录标签**：新增 `README.en.md`，英文截图 `docs/images/overview-en.png` 使用完全虚构的主机名/分组/RFC 5737 地址；`SettingsAboutPage` 的目录标签宽度从 74 调到 110，英文 “Knowledge base” 不再被裁成 “Knowledge bas”。验证：英文界面/关于页截图。

- 2026-12-10 · **README/路线图状态校正 + 下一阶段 TODO**：更新 Windows 安装器/在线升级、RDP 文本剪贴板、AI 部署已完成的状态；移除过期“Windows 未发布/AI 部署规划中/RDP 剪贴板未实现”描述；记录 10 项后续 TODO（macOS 签名暂缓、Windows Authenticode 暂缓、手机验证替代 FIDO2、SSH agent forwarding、macOS SPICE、RDP 文件/图片剪贴板、Linux VNC CapsLock、macOS 自动更新、UsbDk 可选安装、Windows SPICE 音频）。验证：文档审阅。

- 2026-12-09 · **RDP NLA 的 OpenSSL legacy provider 跨平台化**：`app/opensslmodules.*` 按平台找自带 `ossl-modules`（Windows exe 旁、macOS `Contents/Resources`、Linux AppImage `usr/lib`），启动设置 `OPENSSL_MODULES`；macOS workflow 打包 `legacy.dylib` 并修正 libcrypto 依赖，AppImage 打包 `legacy.so`；Windows 原有 `InstallWindows.cmake` 继续。TLS SHA-1 兼容改成**失败后自动降级重试**：首次用默认安全等级，只在 `ERRCONNECT_TLS_CONNECT_FAILED` 时销毁 context、用 SECLEVEL=0 重建再连，不再全局降低所有连接。验证：`openssl_modules.cpp`、Linux 构建、macOS workflow。

- 2026-12-08 · **macOS 隐藏 SSH 导入**：macOS 默认没有 `~/.ssh/config`，v0.9.4 起连接页不再显示「导入」入口（`#ifndef Q_OS_MACOS`），Linux/Windows 保留；版本号抬到 0.9.4，暂不发布。验证：Linux 构建/自检。

- 2026-12-08 · **连接页底部快捷键提示**：状态栏从只有「双击 / 回车连接」扩展为双击/回车、Ctrl+K 命令面板、Ctrl+Shift+T 新建终端、Ctrl+Tab 切换标签；快捷键文本走 `ShortcutRegistry`/`shortcutDisplayText`，用户改键后实时更新（macOS 显示 ⌘）。验证：连接页截图；译文。

- 2026-12-08 · **连接中断时禁用会话栏动作**：状态栏左侧「远程文件/AI/隧道/录制」在 Connecting/Reconnecting/Failed/Closed 时统一 `setEnabled(false)`，只有 `Connected` 才恢复；切 tab 时按该 tab 的当前状态重算，SSH 断线后不会点开一个没有连接的面板。验证：`tools/unit-tests/accessibility.cpp` 新增按钮禁用/恢复断言。

- 2026-12-07 · **RDP 剪贴板手动兜底**：Wayland 下 QClipboard 读不到其他应用剪贴板、或 Windows Server 2008 不请求本机数据时，RDP 悬浮工具栏「粘贴本机文本」把本机文本作为 Unicode 键盘事件直接打进远端（换行/Tab 转扫描码），不依赖 cliprdr。仍保留 cliprdr 双向通道。验证：编译/单测；真实 RDP 手动动作待用户验收。

- 2026-12-07 · **RDP 文本剪贴板**：挂 `cliprdr` 静态通道，注册 MonitorReady/ServerFormatList/ServerFormatDataRequest/ServerFormatDataResponse，只处理 CF_UNICODETEXT；RdpClient 在 GUI 线程桥接 QClipboard，双向都受 `clipboardpolicy` 三态控制，回写有防回声标志。验证：`tools/unit-tests/rdp_clipboard.cpp`（UTF-16LE/BE/BOM/emoji）；真实 RDP 服务端未验证。

- 2026-12-07 · **国产发行版系统图标**：主机列表新增银河麒麟（kylin/neokylin）、统信 UOS（uos/uniontech）、openEuler、龙蜥 Anolis、OpenCloudOS 的自绘 16px 单色标记；未知 ID 仍回落 Tux。验证：`tools/unit-tests/os_icons.cpp`、图标条渲染截图。

- 2026-12-07 · **知识库删除误报修复**：删除时 `QFile::remove()` 对"文件本来就不存在"返回 false，旧逻辑当成"没删干净/权限问题"；改成删除幂等（不存在视为成功），只有删完仍存在才报错并写日志。验证：`tools/unit-tests/kb_delete.cpp`（正常/重复/孤立正文）。

- 2026-12-06 · **左侧栏「工具」菜单**：连接管理器图标栏新增一个「工具」按钮（不把片段/团队片段/录制各做成独立图标，避免 8 个图标膨胀到 11 个），菜单含命令片段、团队片段、会话录制；录制列表仍保留状态栏/命令面板入口。验证：主窗口与弹出菜单截图、`command_palette` 回归、译文。

- 2026-12-06 · **P2-5 macOS 未签名构建通过**：GitHub Actions run `47636951004`（arm64/x86_64）编译 + macdeployqt 出 dmg 成功，修掉 clang 的 `termwidget.cpp` 搜索选区窄化错误（`4a17d58`）。未签名/未公证，只证明能编译出包，运行时和签名仍需 Mac/证书。

- 2026-12-06 · **P2-5 平台补齐（三）**：新增 `packaging/windows/sign_authenticode.py`（signtool 命令构造/执行、证书指纹/PFX+环境变量密码、RFC3161 时间戳、密码脱敏、--dry-run）和 6 条 Python 单测；PORTING_WINDOWS 补签名顺序（Authenticode → Ed25519）和用法。**仍未实际签名**：需要 Windows + CA 证书；macOS/Windows 实机验收、dmg 自动更新、WSL 集成仍未完成。

- 2026-12-06 · **P2-5 平台补齐（二）**：补 macOS 原生菜单栏（`app/platformmenu.*` + SessionWindow 的 Q_OS_MACOS 分支：应用菜单 About/Preferences/Quit、文件/显示/窗口），动作清单/角色有单测；PORTING_MACOS 更新。仍未在 macOS 实机验证菜单栏，dmg 自动安装、Windows 签名/WSL 仍未完成。验证：`platform_ui.cpp` 菜单结构/角色。

- 2026-12-06 · **P2-5 平台补齐（进行中）**：macOS 侧补了 LaunchAgent 开机自启（`~/Library/LaunchAgents/com.tatoterm.app.plist`，`--tray`，plist 生成/转义有单测）、快捷键按平台显示（macOS 用 `QKeySequence::NativeText`，⌘）、macOS 工作流增加可选证书导入/Authenticode+公证（notarytool/stapler）步骤（需 Secrets，尚未在真实 runner 验证）；新增 `docs/PORTING_MACOS.md` 和 Windows 实机验收清单。**未完成**：macOS 原生菜单栏、macOS dmg 自动安装、Windows Authenticode 实际签名、WSL/Terminal 集成、干净 Windows 升级链路实测——这些需要 macOS/Windows 机器和证书。验证：`tools/unit-tests/platform_ui.cpp`、macOS workflow YAML 解析。

- 2026-12-06 · **P2-4 无障碍**：新增「高对比度」主题（设置 › 外观第四张卡片，`appearance/colorScheme=high-contrast`）：黑底白字、黄色强调，QSS 覆盖按钮/输入/列表/表格/tab/菜单/滚动条/图标栏，自绘控件通过 `theme::highContrast()`/`bg()`/`text()`/`accent()` 同步；正文对比度 21:1、强调色 14.7:1。给状态栏（AI/隧道/录制/命令失败/监控/传输取消）、图标栏（连接/知识库/团队/消息/私信/升级/账号/设置）、命令面板搜索/结果、连接列表、设置分类、终端控件补了 accessibleName/Description。验证：`tools/unit-tests/accessibility.cpp`（对比度 + 关键控件 accessibleName + QAccessible 接口）、高对比度主窗口截图。

- 2026-12-06 · **P2-3 团队共享运行手册/片段**：复用知识库的团队共享范围做载体——片段以「KB 文档 + tags 带 `tatoterm-snippet` + 正文 ```snippet JSON」存储，服务端不需要新表/新接口；`core/teamsnippet.*` 负责片段 ↔ 文档正文转换。片段管理窗口新增「团队片段…」和「共享到团队…」：分享时选团队、确认敏感信息、创建/更新共享 KB 文档并触发同步；团队片段窗口合并「我共享的（本地 KB）」和「别人共享的（/api/kb/shared?scope=team）」，按需拉全文，支持插入终端、复制到我的片段；共享文档只读。验证：`tools/unit-tests/team_snippet.cpp`（body/解析/兜底/非法输入）、界面截图；依赖现有共享知识库 API。

- 2026-12-06 · **P2-2 会话录制与审计导出**：终端状态栏「录制」开关，输出写成 asciinema cast v2（header 带本地用户/会话/目标/协议/开始时间），旁车 `.cast.meta.json` 记录时长/事件数/finished；只录输出不录按键（命令回显仍可审计，密码不回显），目录 0700/文件 0600，UTF-8 分块用 QStringDecoder 拼。`RecordingStore` 扫描目录、按时间倒序列出，支持导出 cast+meta、导出审计 JSON、删除；`RecordingsDialog` 表格展示并可操作；Ctrl+K「会话录制…」入口。验证：`tools/unit-tests/session_recording.cpp`（cast v2/UTF-8 分块/列表/导出/审计 JSON/删除/坏文件）、`terminal_recording.cpp`（真实本地终端录到命令输出）、`tools/unit-tests/README.md`

- 2026-12-06 · **P2 安全 · 密钥口令统一管理 + 硬件密钥可见性**：SSH 密钥页新增「口令」列（已保存/未保存）、「设置口令…」「忘记口令」，口令仍存系统密钥链；加密私钥在保存口令后可正常列出指纹。新增 SSH agent 区，列出 `ssh-add -L` 的公钥、指纹、注释，`sk-` 前缀标为硬件密钥（FIDO2/SK），并说明通过 agent 使用。**FIDO2 认证目前受 libssh 后端限制**：实测 libssh 0.12.2 的 `ssh_userauth_agent()` 对临时 agent（ED25519 和 RSA 都试过）返回 DENIED，`ssh_userauth_publickey_auto()` 同样；当前无硬件设备可进一步验证，故本轮只交付 agent 密钥可见性/口令管理，不宣称硬件密钥已可登录。验证：`tools/unit-tests/ssh_agent.cpp`（agent 公钥解析/硬件类型）；密钥页手动/截图。
- 2026-12-06 · **P2 安全 · 主机指纹变化强提示**：`HostKeyDialog` 在 SSH 指纹变化时并列展示本地旧指纹和服务器新指纹；默认「拒绝」，**必须勾选"已通过可信渠道核对"才能继续**；更新 known_hosts 还要单独勾选（默认不更新，避免把警告永久消掉）。首次连接仍可默认继续并记住。旧指纹从 known_hosts 逐行用 `ssh_known_hosts_parse_line()` 匹配（支持 `[host]:port`/通配符/哈希条目），修复了 `SSH_KNOWN_HOSTS_OK` 与 `SSH_OK` 常量混淆导致旧指纹永远为空的问题。决策（Changed/Other）通过 `SshSession::hostKeyDecision` 写入 TrustStore 的 `fingerprint_audit_log`，设置页审计日志可见。验证：`tools/unit-tests/host_key_dialog.cpp`、`fingerprint_audit.cpp`、`tools/host-key-tests/run_host_key_e2e.sh`（换 sshd host key 后真的报 Changed + 旧/新指纹）

- 2026-12-06 · **修：关闭命令面板导致整个 app 退出**：焦点环把 overlay 挂到焦点控件所在窗口，焦点进命令面板时它成了弹窗子控件；弹窗关闭析构时焦点切回主窗口，`focusChanged` 在析构过程中调 `attachTo()` 踩到正在销毁的窗口 -> SIGSEGV。改为焦点环不往 QDialog 里挂，并补 QPointer 空保护、目标 destroyed 时 detach。验证：`tools/unit-tests/focus_ring_dialog.cpp`、真窗口里 Ctrl+K -> Esc 不再退出。
- 2026-12-06 · **P1-8 AI 工具调用 + 审批**：采用受限 JSON 工具协议（不依赖模型原生 function calling）：AI 需要目标机信息时只输出一个 ```tool 块（read_file / check_service / run_diagnostic），TatoTerm 解析参数、用白名单把诊断命令限制成**单条只读**（拒绝管道/重定向/串联/命令替换、systemctl restart/stop、包管理、rm、清日志等），再弹审批框展示原因和将执行的命令，默认「拒绝」；批准后经 `SshSession::runAssistantTool()` 用一条新的短 SSH exec 连接执行（不占用终端/监控/SFTP 的 channel，60 秒超时），结果截断 8KB 回填给模型继续分析，最多 4 轮。本地终端不提供工具；AI 永远不会自动执行，拒绝/参数不合法也会回填给模型。验证：`tools/unit-tests/ai_tools.cpp`（协议/命令生成/白名单）、`tools/ai-tool-tests/run_ai_tool_e2e.sh`（私有 sshd 上第二条连接真的执行并回传退出码/输出）
- 2026-12-06 · **P1-7 AI 生成部署计划**：`core/deployai.*` 提供 system prompt（只输出 JSON、schema、幂等/回滚/安全约束、禁止 sudo/reboot/交互/删数据）和 user prompt（自然语言需求 + 选中主机的 HostFacts：发行版/架构/包管理器/init/容器）；`parseAiDeployPlan()` 容错剥离 ```json 围栏/前后说明，再交给 `DeployPlan::fromJson()` 严格校验，结构不合法直接拒绝。界面 `DeployAiDialog`：需求输入、facts 预览、流式原始输出、停止/重新生成；未配置 AI 时提示去设置；只有校验通过才允许「使用这个计划」，填回部署面板后仍需用户 review → 生成计划 → 二次确认 → apply，AI 不执行任何命令。入口：部署面板「AI 生成…」。验证：`tools/unit-tests/deploy_ai.cpp`（提示词、围栏/前后文、非法 JSON、schema 拒绝）、`deploy_ai_stream.cpp`（本地假 SSE 服务端跑通流式拼接→校验）
- 2026-12-06 · **P1-6 部署引擎**：JSON 部署计划（package / file / service / command 四类步骤），生成一段每台执行的 shell：plan 只读检查、apply 先检查再改、rollback 按反向顺序撤销 apply 中 CHANGED 的步骤。文件步骤带时间戳备份，新建文件回滚删除；服务记录原 active/enabled；包步骤 apply 时才安装、回滚卸载；命令步骤靠 check 幂等、undo 回滚。非 root 时用 `sudo -n`（需要免密），否则明确失败。`DeployRunner` 复用 BatchRunner 并发/超时/取消，回滚按各台 apply 元数据生成不同脚本（`BatchTarget::commandOverride`）。界面 `DeployDialog`：JSON 编辑器/示例/打开/保存、主机多选、并发/超时、树状结果 + 原始输出；**必须先对当前计划和主机成功生成计划才能执行**，执行/回滚二次确认，关窗先取消。入口：连接列表「部署」、Ctrl+K「部署…」。验证：`tools/unit-tests/deploy_plan.cpp`（JSON/协议/本机真跑 apply 幂等 + 回滚）、`tools/deploy-tests/run_deploy_e2e.sh`（私有 sshd 上 plan/apply/apply/rollback + 覆盖恢复）
- 2026-12-06 · **P1-5 多主机批量执行**：`SshWorker` 加一次性 exec 模式（`execCommand` 非空时连上→认证→执行→收 stdout/stderr/退出码→断开，不开 shell/监控；`rejectUnknownHostKey` 让未知/变更指纹直接失败而不是弹 N 个确认框；连接超时 10 秒、输出上限 2 MB）。`BatchRunner` 按并发上限排队、支持超时和取消，每台一个独立 worker，结果含状态/退出码/耗时/输出。界面 `BatchRunDialog`：勾选 SSH 主机、过滤/全选、命令、并发（1-8）、单台超时、二次确认、结果表 + 输出详情；跑着时关窗口会先确认再取消。入口：连接列表工具栏「批量执行」、Ctrl+K 动作。参数拼装抽到 `app/sshparams.*`，新建会话/批量执行/SshSession 共用一份（代理、跳板机、密钥口令）。验证：`tools/batch-tests/run_batch_e2e.sh`（私有 sshd：3 台成功、一台连不上、超时、取消）
- 2026-12-06 · **P1-4 监控增强**：采样脚本加 `DF ` / `PS_CPU ` / `PS_MEM ` 标记，带回全部真实挂载点（按 Filesystem + 挂载点过滤 tmpfs/udev/efivarfs 等，保留 /run/media 下的真实磁盘）和两份 Top 进程；解析端扩展 `MonitorStats`（mounts/topCpu/topMem，根分区仍驱动状态栏摘要）。新增 `MonitorHistory`（300 点 ≈10 分钟环形）和 `MonitorAlertTracker`（超限只报一次、5 点回差、5 分钟冷却）。状态栏监控摘要可点击，打开 `MonitorPanel`：三张自绘曲线、当前值、挂载点表、Top CPU/内存表、三项阈值 spin（QSettings `monitor/*Threshold`，默认 90）；超限值标红 + 面板告警条 + 托盘通知。验证：`tools/unit-tests/monitor_stats.cpp`、`monitor_history.cpp`、`tools/tunnel-tests/run_tunnel_e2e.sh`（真 sshd 上监控摘要真的出现）
- 2026-12-06 · **P1-3 命令片段 / 运行手册**：`core/snippet.*` 定义 `{{变量}}` / `{{变量:默认值}}` 模板与渲染，`core/snippetstore.*` 本地 JSON 存储（QSaveFile 原子写、坏数据当空）；终端右键「命令片段 ▸」直接列片段，插入前填变量，只写进输入行不执行（多行整段走 bracketed paste）；「管理命令片段…」窗口支持增删改、过滤、复制、插入终端、存到知识库（markdown 直接存，不带代码围栏）。命令面板新增第四路来源「片段」（空查询进启动器，命令正文也能搜）。团队共享走知识库：导出后在知识库设共享范围，独立片段同步留 P2。验证：`tools/unit-tests/snippets.cpp`、`tools/unit-tests/command_palette.cpp`
- 2026-12-06 · **P1-2 全局命令面板**：Ctrl+K 从"只搜连接"扩成连接 / 知识库文档 / 动作三路。合并、过滤、打分是纯函数 `app/paletteentries.*`（单测覆盖空查询启动器顺序、名字优先于主机/标签、group:/proto: 结构化过滤、文档分类/标签命中、80 条上限）；面板 `app/commandpalette.*` 只负责画。连接沿用 `connectionmanager/searchquery` 的 token 语义；打开面板时缓存 profiles/docs，输入过程中不再扫知识库目录。文档直达会先切回"全部"分类并清掉搜索词，否则残留筛选会把目标文档挡掉。动作：新建本地终端 / 新建连接 / 打开知识库 / 设置。片段等 P1-3 落地后作为第四路来源接进来。验证：`tools/unit-tests/command_palette.cpp`
- 2026-12-06 · **P1-1 端口转发规则持久化**：`TunnelRule`（本地/远程/SOCKS5）存进连接的 `protocol_options["tunnels"]`，跟代理一样走 JSON、不动表结构/同步 payload；连接设置的「端口转发规则…」是编辑入口，运行时「隧道」弹窗仍只加当前会话的临时规则。`SshSession` 连上后自动逐条启动，失败不致命（终端黄字 + 日志，本地端口被占最常见；同连接里重复监听端口在编辑阶段就挡）。顺带修了 libssh `ssh_channel_listen_forward()` 固定端口不回填 `bound_port` 被误判成失败的真 bug（服务端已在监听，界面却报失败、进来的连接也认不出）。验证：`tools/unit-tests/tunnel_rules.cpp`、`tools/tunnel-tests/run_tunnel_e2e.sh`（真 SshSession + 私有 sshd，保存的三条规则自动启动并回显）
- 2026-12-05 · **P0-7 SFTP 体验**：四块全做完。(1) 拖拽本地文件/目录到文件树上传：整面板高亮（设计稿 `#SftpDropOverlay`）+ 落点提示，**拖到哪一行就传到哪个目录**（目录=它自己、文件=父目录、空白处=当前目录），不是永远传到面板根；(2) 面板内传输队列——worker 发完整快照（按 100ms 节流、排队行最多 100 条、真实计数单独给），行内自绘进度条，取消/收起，整批成功 5 秒后自动收起；几千个文件的目录也不会往 QTreeWidget 里塞几千行；(3) 断点续传——`src/ssh/sftpresumejournal.*` 记「方向+本地+远端」的中断现场，只对**账本记录过、且源 size+mtime 没变**的中断续传（只凭"目标比源小"会把用户上传的新文件接在旧文件后半截上），上传/下载都从非零偏移接着写；(4) 远程编辑——右键「编辑…」下载精确临时副本、系统默认程序打开，QFileSystemWatcher 防抖后回传同一远端路径；远端 mtime 在编辑期间变了就拒绝覆盖。验证：`tools/unit-tests/sftp_resume_journal.cpp`、`tools/sftp-tests/run_sftp_e2e.sh`（真 SshWorker + SftpPanel + 私有 sshd；拖拽那一段真的往 viewport 发 DragEnter/DragMove/Drop，并断言高亮可见、落点文字、拖出后收起、文件真的进了光标下的目录）
- 2026-12-05 · **P0-6 会话恢复增强**：布局快照（tab 顺序、当前 tab、侧栏、窗口几何/最大化）随变更防抖写入 QSettings，正常退出、崩溃/强杀都能恢复；主窗口启动时优先读布局，旧 profile id 快照作为回退；远程桌面仍不自动重连。验证：`tools/unit-tests/session_layout.cpp`
- 2026-12-05 · **P0-5 长命令完成通知**：回车提交命令时开始计时，OSC 133 报退出码时若耗时 ≥10s 或窗口不在前台，发系统托盘通知（成功/失败 + 退出码 + 耗时）。阈值/开关读 `terminal/notifyLongCommand`、`terminal/notifyLongCommandSecs`（默认开、10 秒）
- 2026-12-05 · **P0-4 密钥管理**：设置 › 安全与密钥链 →「管理密钥…」：生成 Ed25519（OpenSSH 格式、0600）、导入（含加密私钥）、复制公钥；加密私钥口令存入系统密钥链，SshWorker 连接时自动取出并显式认证；「复制安装命令」生成追加 authorized_keys 的完整命令。验证：本机 `ssh-keygen -l/-y` 可读、生成/导入流程
- 2026-12-05 · **P0-3 SSH 配置导入**：连接列表「导入」→ 解析 `~/.ssh/config`（Host / HostName / User / Port / IdentityFile / ProxyJump），勾选后导入为连接；ProxyJump 自动映射到导入或已有的连接；known_hosts 由 libssh 直接使用，不重复导入。路径统一走 `QDir::homePath()`，Windows/macOS 一致。验证：`tools/unit-tests/ssh_config.cpp`
- 2026-12-05 · **P0-2 可点击链接**：悬停识别 URL / host:port / file:line，手型光标 + 下划线 + 提示；Ctrl/Cmd+单击激活（URL 打开浏览器，文件/主机先复制到剪贴板；主机地址的"新建连接"动作后续补）。验证：`tools/unit-tests/terminal_links.cpp`
- 2026-12-05 · **P0-1 终端内搜索**：Ctrl+F 浮动查找条；回滚缓冲区 + 当前屏幕；大小写不敏感、上一处/下一处、Esc 关闭。验证：`tools/unit-tests/terminal_search.cpp`（含回滚区用例）。
