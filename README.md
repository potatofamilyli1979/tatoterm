# TatoTerm

**简体中文** | [English](README.en.md)

把「连服务器、传文件、开远程桌面、查文档、问 AI」放进同一个窗口的跨平台运维工具。
Qt 6 / C++，单进程常驻托盘，不依赖任何服务端 agent。

![TatoTerm 主界面](docs/images/overview.png)

## 它解决什么问题

连上一台服务器之后，真正要做的事往往散在四五个工具里：终端里敲命令、FTP 工具传文件、
远程桌面客户端开 Windows、笔记软件记操作、浏览器查文档、再开一个 AI 网页问报错。
TatoTerm 把这些收进一个窗口，并且尽量复用**你已经有的那条 SSH 连接**——系统探测、
会话监控、端口转发都不需要在目标机上装任何东西。

## 功能

### 连接管理

- 本地 SQLite 存储，分组树、标签、收藏、搜索、按最近使用/名称排序；
- 连接类型：**本地终端 / SSH / RDP / VNC / SPICE**；
- 跳板机与代理（SOCKS5 / HTTP CONNECT），主机指纹 TOFU + 变更阻断 + 本地审计日志；
- 密码和私钥口令存系统密钥链（Linux Secret Service / Windows Credential Manager），
  不明文落盘、不参与账号同步；
- 连上 SSH 自动探测目标系统（发行版 / 内核 / 架构 / 包管理器 / 是否容器），
  列表里显示发行版图标；RDP/VNC/SPICE 显示协议图标和「远端标识」
  （证书 CN / VNC 桌面名 / 分辨率 / SPICE agent 状态）。

### 终端与 SSH

- 自绘终端（libvterm）：字体 / 配色 / 回滚 / 选中即复制 / 多行粘贴确认 / IME；
- 多 tab，标题固定为连接名（不会被远端 `PS1` 顶掉），断线保留画面并可重连；
- **SFTP 远程文件面板**：上传、下载、新建、重命名、删除、递归目录，跟随终端 `cd`；
  拖拽上传、面板内传输队列与进度、断点续传、右键编辑后保存自动回传；
- **端口转发**：本地转发、远程转发、动态 SOCKS5，带连接数/流量/状态；规则可存进连接、
  连上自动启动，也能在会话里临时加；
- **会话内监控**：状态栏显示 CPU / 内存 / 磁盘 / 上下行（走 SSH 采样，无 agent）；
  点开是最近 10 分钟曲线、多挂载点、Top 进程和阈值告警；
- **主机指纹变化强提示**：旧/新指纹并列，默认拒绝，接受需勾选核对；
  决策写本地审计日志；
- **密钥口令集中管理**：SSH 密钥页显示口令保存状态，可设置/忘记；
  agent 里的 FIDO2/SK 公钥可见（硬件密钥认证仍受 libssh 后端限制）；
- **会话录制**：状态栏一键录制终端输出为 asciinema `.cast`，带用户/会话/
  目标/时间元数据；录制列表可导出 cast、审计 JSON、删除；
- **SSH agent 转发**：仅对交互式 SSH 会话启用，默认关闭；连接前提示风险，远端可通过本机 agent 使用密钥签名；
- **终端等待输入通知**：窗口不在前台/切到别的 tab 时，识别到 apt/dpkg 确认、sudo 密码、验证码、按任意键等提示会发系统通知；提示识别来自终端输出启发式，SSH 会话同样适用；
- **SSH TOTP / 2FA**：服务器走 keyboard-interactive 时弹出验证码输入框，支持手机 TOTP（Google Authenticator 等）或短信/密码多轮提示；新建连接里的「测试连接」也会识别 2FA 并验证一次完整登录；验证码只用于本次认证，不保存；
- **团队片段**：把片段共享到团队（复用知识库团队共享/权限/同步），团队片段
  窗口可插入终端或复制到自己的片段；共享文档只读；
- **左侧「工具」菜单**：命令片段、团队片段、会话录制集中在一个入口，不再只靠
  命令面板；
- **无障碍**：外观里可选「高对比度」（黑底白字/黄色强调）；关键导航和
  终端控件有屏幕阅读器标签；
- **Shell 集成（可选）**：本地终端与 SSH 都适用，注入一行设置上报工作目录（OSC 7）
  和每条命令的退出码（OSC 133），不写文件、会话结束即失效。
- **命令片段**：保存带 `{{变量}}` 的命令/小脚本，右键或 Ctrl+K 插入终端输入行
  （不自动执行），可导出到知识库共享给团队；
- **AI 工具调用**：AI 可提议读取文件、查服务、跑只读诊断命令；TatoTerm
  用只读白名单校验后逐条弹审批，批准才在目标机上执行，结果回填给 AI 继续
  分析；本地终端不开放，AI 不能自动执行；
- **批量执行**：勾选多台 SSH 主机跑同一条命令，可设并发/单台超时，逐台收
  退出码和输出；未知主机指纹不弹窗，直接失败并提示先确认；
- **部署**：写一份 JSON 计划（安装包 / 写文件 / 管服务 / 跑命令），先生成
  只读计划看差异再执行；每步幂等、每台汇总，失败可按反向顺序回滚；
  也可以用自然语言让 AI 生成计划，校验通过后仍需人工 review 和二次确认；

### 远程桌面

- **RDP**（FreeRDP 3）、**VNC**（libvncclient）、**SPICE**（spice-gtk）；
- 缩放模式、键鼠抓取、全屏、分辨率适配；RDP 初始分辨率和之后的窗口缩放/全屏都跟随 RDP 显示区域尺寸（窗口模式为窗口内画面区域，全屏为所在屏幕；支持扩展屏）：Win8.1+ 通过 Display Control 动态请求分辨率与 DPI 缩放；Win7/2008 R2 没有该通道，会在显示区域尺寸稳定后自动重连以应用新分辨率；RDP 悬浮工具栏可在「原始比例」（保持宽高比、必要时留黑边）和「拉伸」（铺满窗口、可能变形）之间切换；RDP 字体平滑默认开启，可在设置页关闭（还需远端 Windows 启用 ClearType/字体平滑）；
- RDP 剪贴板（cliprdr）：文本、图片（CF_DIB）和文件列表（FileGroupDescriptorW）；
  Wayland/老服务端下仍有「粘贴本机文本」手动兜底；HTML/目录树和超大片暂未支持；
- SPICE 额外支持剪贴板、USB 重定向、目录映射；
- 连接失败/断开在会话内提示原因，不弹全局对话框。

### AI 助手

- 使用你自己配置的 OpenAI 兼容接口（DeepSeek / 通义 / 智谱 / Ollama 等），应用不内置任何 key；
- 与「远程文件」共用右侧抽屉，边看终端边问；
- 回答按 Markdown 渲染（标题、列表、代码块、行内代码、粗体），流式输出边收边显示；
- 自动附带上下文：选中内容 + 最近 60 行输出 + 目标系统信息（可关）；
- 回答里的命令**只插入输入行、不自动执行**；
- 配合 Shell 集成（本地与 SSH）：命令非零退出时状态栏出现「命令失败 · 问 AI」，
  一键带着退出码和最近输出提问。

### 知识库 / 团队 / 账号同步

- Markdown 双模式编辑（所见即所得 / 源码）、分类、标签、附件、搜索；
- 共享范围：仅自己 / 团队只读或可编辑 / 公开只读；文档内讨论与评论；
- 团队、成员、邀请与申请、站内消息与私信；
- 账号同步：连接、知识库、团队跨设备同步（LWW + 删除墓碑），支持设备管理与撤销；
- 终端里选中文字可一键「保存到知识库」。

### 远程协助

- 把自己的终端会话共享给队友，协助方可以查看（或经允许操作），主人在状态栏常驻提示。

## 安装

- **Linux**：deb 包 / AppImage（用 `packaging/` 下的脚本构建）；
- **macOS**：x86_64 / arm64 的 dmg，见 Releases（GitHub Actions 构建；菜单栏/⌘ 快捷键/开机自启已在真实 Mac 验证；未签名，首次打开需右键 →「打开」）；
- **Windows**：x64 安装器（由 Windows 构建机产出；安装版支持应用内下载后运行安装包升级）。

系统依赖（Linux）：Qt 6、libssh、FreeRDP 3、libvncclient、spice-client-glib、qtkeychain、
libsecret 等；打包脚本见 `packaging/`。

## 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build.sh          # 生成 deb（需要 cpack）
```

单元测试在 `tools/unit-tests/`，纯函数/纯界面，不需要服务端也不需要真机：

```bash
tools/build_against_app.sh tools/unit-tests/host_facts.cpp /tmp/host_facts
/tmp/host_facts
```

## 仓库结构

```
src/
  app/            主窗口、tab、设置、托盘
  terminal/       终端控件（libvterm + ptyqt）与会话基类
  ssh/            libssh 工作线程、SFTP、端口转发、系统探测
  rdp/ vnc/ spice/ 远程桌面三协议
  connectionmanager/ 连接列表、分组、详情
  knowledgebase/  知识库
  team/ messages/ 团队与站内消息
  ai/             AI 助手（OpenAI 兼容流式客户端 + 面板）
  core/           配置存储、凭据、同步、主机事实、监控解析
docs/             架构、服务端协议、远程协助、Windows 移植
tools/            单元测试与端到端测试
design/           UI 设计稿与设计系统
```

更细的选型、目录约定和每个阶段的实现记录见 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)。

## 服务端

账号同步、团队、知识库共享、客户端升级依赖服务端。**服务端代码在独立的私有仓库**：
<https://github.com/potatofamilyli1979/tatoterm-server>（本仓库不包含 `server/`）。
协议与数据模型见 [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md)。

## 文档

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)——技术选型、目录结构、实现记录
- [`docs/SERVER_ARCHITECTURE.md`](docs/SERVER_ARCHITECTURE.md)——同步协议与数据模型
- [`docs/REMOTE_ASSIST.md`](docs/REMOTE_ASSIST.md)——远程协助
- [`docs/PORTING_MACOS.md`](docs/PORTING_MACOS.md)——macOS 移植
- [`docs/PORTING_WINDOWS.md`](docs/PORTING_WINDOWS.md)——Windows 移植
- [`tools/unit-tests/README.md`](tools/unit-tests/README.md)——单元测试清单

## 已知限制

- macOS 包未签名/未公证，首次打开需右键 →「打开」；应用内自动更新尚未实现，macOS 版暂不包含 SPICE；
- Windows 安装器未做 Authenticode 代码签名，首次运行可能提示「未知发布者」；UsbDk 以安装器「可选组件」提供（默认不装），SPICE 音频已接通（真实服务端听感待验收）；
- AI 助手需要自备 API key；
- RDP 剪贴板支持文本、图片和文件（目录/HTML 尚未支持）；普通文本 Ctrl+V 在 Windows Server 2008/Wayland 下可能不可用，请用悬浮工具栏「粘贴本机文本」；
- FIDO2/SK 硬件密钥认证仍受 libssh agent 后端限制；SSH agent 转发已支持交互式会话（需本机 `SSH_AUTH_SOCK`，默认关闭，连接前提示风险）。

## TODO / 路线图

按 P0 → P1 → P2 顺序推进，详细说明和完成状态见 [`docs/ROADMAP.md`](docs/ROADMAP.md)。

- [x] P0 终端内搜索：搜回滚缓冲区、高亮、上一个/下一个
- [x] P0 可点击链接：URL、文件:行号、IP:端口
- [x] P0 SSH 配置导入：~/.ssh/config（known_hosts 由 libssh 直接使用）
- [x] P0 密钥管理：生成/导入/复制公钥/passphrase 记忆
- [x] P0 长命令完成通知：成功/失败/退出码
- [x] P0 会话恢复增强：tab 顺序/当前 tab/窗口位置 + 崩溃恢复
- [x] P0 SFTP 体验：拖拽、队列、断点续传、远程编辑
- [x] P1 部署引擎：plan/apply、幂等、可回滚
- [x] P1 AI 生成部署计划：schema 约束 + 人工确认
- [x] P1 AI 工具调用 + 审批
- [x] P1 多主机批量执行
- [x] P1 端口转发规则持久化
- [x] P1 监控增强：历史曲线、阈值、多挂载点、Top 进程
- [x] P1 命令片段 / 运行手册
- [x] P1 全局命令面板
- [x] P2 会话录制与审计导出
- [x] P2 团队共享运行手册/片段
- [x] P2 指纹变更强提示、密钥口令统一管理
- [x] P2 手机验证器（TOTP，替代暂无设备的 FIDO2）
- [ ] P2 macOS 补齐：签名公证、自动更新（暂缓）；Cmd 快捷键/菜单栏/开机自启已实机验证；SPICE 待补
- [ ] P2 Windows 补齐：Authenticode（暂缓）、WSL/Terminal 集成；安装器/在线升级已实机验证
- [x] P2 无障碍：屏幕阅读器、高对比度

### 下一阶段 10 项 TODO

按讨论顺序记录，详细背景和验收标准见 [`docs/ROADMAP.md`](docs/ROADMAP.md)；完成一项就更新这里。

1. [ ] **macOS 签名/公证 + 自动更新**：暂缓，等 Apple 证书与正式分发安排。
2. [ ] **Windows Authenticode + 干净 VM 升级验收**：干净 VM 升级流程已在 Windows 实机走通（应用内下载 → 退出 → 安装器）；证书暂缓，先保留未签名发布。
3. [x] **手机验证代替 FIDO2**：手机 TOTP 已接入 SSH keyboard-interactive（Google Authenticator 等），服务器要求验证码时弹窗输入；已在真实 2FA 服务端验证。
4. [x] **SSH agent forwarding**：已接通 `ssh_channel_request_auth_agent()` 与 `SSH_AUTH_SOCK` 桥接；默认关闭、仅交互式会话启用；连接前弹出风险警告，默认取消。端到端测试在私有 sshd 上验证远端 `ssh-add -l` 能看到本机 agent 密钥。
5. [ ] **macOS SPICE**：打开构建开关、补依赖与打包验证。
6. [x] **RDP 文件/图片剪贴板**：图片（CF_DIB）和文件（FileGroupDescriptorW + FileContents 流式传输）双向可用；0.9.8 修好了远端复制文件到本地的能力协商（补发 `CB_TEMP_DIRECTORY`、按服务端能力回 `NO_FILE_PATHS`/`HUGE_FILE`、文件列表名双匹配）。目录树、HTML 和超大片暂不支持。
7. [x] **Linux VNC CapsLock**：已停止转发 CapsLock，大小写完全由本地 X11 keysym 决定，与 Windows 分支策略一致。
8. [ ] **macOS 应用内自动更新**：挂载 dmg、替换 `.app`、签名校验与失败回滚，放在后面实现。
9. [x] **UsbDk 随包**：安装器「可选组件」提供 UsbDk 1.0.22（默认不勾选）；MSI 始终装到 `usbdk/` 方便以后手动补装，驱动安装单独提权、失败不影响本体。
10. [x] **Windows SPICE 音频**：GStreamer 播放/录音插件随包（autodetect/directsound/audioconvert/audioresample/app/volume），仅用随包插件即可出声与录音；真实 SPICE 服务端听感待验收。
