# 单元测试（纯函数 / 纯界面，不需要服务端、不需要真机）

目前有四十五个：`rdp_desktop_size.cpp`、`settings_layout.cpp`、`settings_search.cpp`、
`bundled_font.cpp`、`document_font.cpp`、`profile_refresh.cpp`、`sync_refresh.cpp`、
`upgrade_window.cpp`、`session_tab_key.cpp`、`terminal_selection.cpp`、
`kb_sync_state.cpp`、`kb_footer_sync_state.cpp`、`sync_stats_split.cpp`、
`host_facts.cpp`、`monitor_stats.cpp`、`kb_delete_tombstone.cpp`、`osc133.cpp`、`ai_markdown.cpp`、`terminal_search.cpp`、`terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp`、`sftp_resume_journal.cpp`、`tunnel_rules.cpp`、`command_palette.cpp`、`snippets.cpp`、`terminal_snippet_insert.cpp`、`focus_ring_dialog.cpp`、`monitor_history.cpp`、`deploy_plan.cpp`、`deploy_ai.cpp`、`deploy_ai_stream.cpp`、`ai_tools.cpp`、`host_key_dialog.cpp`、`fingerprint_audit.cpp`、`ssh_agent.cpp`、`session_recording.cpp`、`terminal_recording.cpp`、`team_snippet.cpp`、`accessibility.cpp`、`platform_ui.cpp`、`kb_delete.cpp`、`os_icons.cpp`、`rdp_clipboard.cpp`、`openssl_modules.cpp`
（另有 `autostart_entry.cpp`，只测文件读写）。
`profile_refresh.cpp` 与 `sync_refresh.cpp` 共用一个 `fakesyncserver.h`
（假同步服务端，不是测试本体）。

## `host_facts.cpp` —— 目标系统探测的解析

SSH 连上之后会开一条独立 exec 通道跑一段只读脚本（`src/ssh/sshworker.cpp` 的
`kHostFactsProbeScript`），输出 `TT_KEY=value`，由 `core/hostfacts.cpp` 解析成
`HostFacts`（连接列表的发行版图标、详情面板「系统」一节、以及后面套件部署要用的
facts 都读它）。

这个测试只测解析（纯函数），覆盖：Ubuntu/Debian/Rocky/openEuler/Alpine/Kylin
的家族映射、`ID` 大小写、缺字段时的退化（只剩 `uname` 也算有效）、CRLF、乱序与
多余行、空输出/命令失败输出。真实服务器上的边界在脚本那头（`/etc/os-release`
缺失、登录 shell 是 fish、exec 被禁），那些要靠真机验证，不是这个测试的范围。

```bash
tools/build_against_app.sh tools/unit-tests/host_facts.cpp /tmp/host_facts
/tmp/host_facts
```

## `ssh_config.cpp`、`session_layout.cpp` —— ~/.ssh/config 解析

P0-3 导入的底层：`ssh/sshconfigparser.cpp` 解析 `Host / HostName / User / Port /
IdentityFile / ProxyJump`，支持多别名、`Key=Value`、引号、注释、`~` 展开；通配
Host（`Host *`）不生成条目。

覆盖上述字段与写法。

```bash
tools/build_against_app.sh tools/unit-tests/ssh_config.cpp /tmp/ssh_config
QT_QPA_PLATFORM=offscreen /tmp/ssh_config
```

## `sftp_resume_journal.cpp` —— 断点续传账本

P0-7 的断点续传只对**账本记录过的那次中断**生效：`src/ssh/sftpresumejournal.*`
按「方向 + 本地路径 + 远端路径」记下源的 size + mtime，只有源没被改动过，才
承认目标端那截是同一个源的合法前缀。这个测试只测账本本身（纯文件逻辑，不连
SSH），覆盖：空/损坏 JSON 当空账本、offset 取 `min(源大小, max(账本, 目标端))`、
源 size/mtime/方向/路径任一不匹配就不续传、双方 mtime 都为 0 视为未知但匹配、
成功后删记录、跨实例持久化、两个实例"写前重读合并"、prune 的过期/源文件消失/
download 不按本地文件判。

```bash
tools/build_against_app.sh tools/unit-tests/sftp_resume_journal.cpp /tmp/sftp_resume_journal
QT_QPA_PLATFORM=offscreen /tmp/sftp_resume_journal
```

真正的传输行为（队列快照、从非零偏移续写、编辑回传的并发保护）在
`tools/sftp-tests/` 的端到端测试里，那个要一个能跑的 sshd。

## `tunnel_rules.cpp` —— 端口转发规则的持久化模型

P1-1 的底层：`core/tunnelrules.*` 把本地 / 远程 / SOCKS5 三类规则存进
`ConnectionProfile::protocolOptions["tunnels"]`。这个测试只测模型（纯 JSON，
不连 SSH），覆盖：三种类型往返、可选字段不写进 JSON、空列表删键、非数组/
坏条目跳过、非法规则保存时丢掉、远程端口 0（服务端挑）合法、描述文字带两端。

```bash
tools/build_against_app.sh tools/unit-tests/tunnel_rules.cpp /tmp/tunnel_rules
QT_QPA_PLATFORM=offscreen /tmp/tunnel_rules
```

真的"连上自动启动并过通道回显"在 `tools/tunnel-tests/`，那个要一个能跑的 sshd。

## `snippets.cpp` —— 命令片段模型与本地存储

P1-3 的底层：`core/snippet.*` 解析/渲染 `{{变量}}` / `{{变量:默认值}}`，
`core/snippetstore.*` 把片段存在一个 JSON 文件里（QSaveFile 原子写）。测试覆盖：
没有占位符、变量按出现顺序去重、显式值覆盖默认值、缺值保留占位符、不像变量名
的花括号不动；CRUD、创建时间保留、删除、持久化后重载、坏 JSON 当空且之后还能
写、缺 id 的手工文件自动补一个。

```bash
tools/build_against_app.sh tools/unit-tests/snippets.cpp /tmp/snippets
QT_QPA_PLATFORM=offscreen /tmp/snippets
```

终端插入/右键菜单/管理窗口是界面链路，没放进单测；命令面板那一路在
`command_palette.cpp` 里覆盖。

## `focus_ring_dialog.cpp` —— 焦点环 × 模态弹窗

回归用例：关闭命令面板曾让整个 app 退出。`FocusRingOverlay` 会把自己挂到
焦点控件所在的窗口下，焦点进弹窗时它成了弹窗的子控件；弹窗关闭析构时，
"焦点切回主窗口"的 `focusChanged` 正好在析构过程中触发 `attachTo()`，踩到
正在销毁的窗口 -> SIGSEGV。修法是焦点环不再往 `QDialog` 里挂，并对
QPointer 为空、目标被销毁做保护。测试用最小窗口复现同一时序（键盘焦点 ->
打开模态 QDialog -> 关闭 -> 再转一圈事件循环），修之前这里会段错误。

```bash
tools/build_against_app.sh tools/unit-tests/focus_ring_dialog.cpp /tmp/focus_ring_dialog
QT_QPA_PLATFORM=offscreen /tmp/focus_ring_dialog
```

## `terminal_snippet_insert.cpp` —— 片段插入不自动执行

P1-3 的终端侧：`TermWidget::insertText()` 现在支持多行，整段包在 bracketed
paste 里送进输入行，换行是 paste 负载的一部分，**没有回车（0x0D）**。测试不连
shell：TermWidget 起外部字节流模式，先喂 `\x1b[?2004h` 打开 bracketed paste，
再拦 `outgoingData` 检查——多行内容原样、200~/201~ 标记成对、无 `\r`、末尾
换行被裁掉、单行同样不执行、纯空白不产生输出。

```bash
tools/build_against_app.sh tools/unit-tests/terminal_snippet_insert.cpp /tmp/terminal_snippet_insert
QT_QPA_PLATFORM=offscreen /tmp/terminal_snippet_insert
```

## `command_palette.cpp` —— 全局命令面板的合并/排序

P1-2 的底层（P1-3 把片段接成了第四路来源）：`app/paletteentries.*` 把连接、
知识库文档、命令片段、动作合并成一张带分数的结果表，面板只负责画。测试不构造 QWidget，直接喂数据，覆盖：
空查询的启动器顺序（动作→连接→按更新时间倒序的最近文档）、名字开头命中排在
主机/标签命中前面、`group:`/`proto:` 结构化过滤只作用于连接、文档分类/标签/
摘要也能命中、片段按命令正文命中、无匹配返回空、结果截断到 80 条。

```bash
tools/build_against_app.sh tools/unit-tests/command_palette.cpp /tmp/command_palette
QT_QPA_PLATFORM=offscreen /tmp/command_palette
```

## `terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp` —— 终端可点击链接

识别 URL、`host:port`、`file:line`：悬停时光标变手型并显示提示，Ctrl/Cmd+单击
发出 `linkActivated`（会话层对 URL 打开浏览器，其余复制）。

覆盖三种类型的悬停/激活目标与 kind（0/1/2）。

```bash
tools/build_against_app.sh tools/unit-tests/terminal_links.cpp /tmp/terminal_links
QT_QPA_PLATFORM=offscreen /tmp/terminal_links
```

## `terminal_search.cpp`、`terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp` —— 终端内查找

Ctrl+F 查找条的底层：`TermWidget::findText()` 在**回滚缓冲区 + 当前屏幕**里
做大小写不敏感搜索，选中匹配并滚到可见位置；`clearSearchSelection()` 清匹配。

覆盖：屏幕内第一处/第二处/上一处、找不到返回 false、回滚区里的行也能找到并选中、
清除后无选区。用剪贴板（`copySelection()`）验证当前选中内容。

```bash
tools/build_against_app.sh tools/unit-tests/terminal_search.cpp /tmp/terminal_search
QT_QPA_PLATFORM=offscreen /tmp/terminal_search
```

## `ai_markdown.cpp`、`terminal_search.cpp`、`terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp` —— AI 回答的 Markdown 渲染

聊天区之前把模型输出原样 `insertPlainText`，于是 `## 原因`、```bash 围栏、`**粗体**`
全都以源码形式堆在屏幕上。现在 `src/ai/markdownrender.cpp` 按行渲染成 QTextEdit
能吃的 HTML 子集（标题/段落/列表/围栏代码块/行内代码/粗斜体/链接/引用/分隔线），
流式输出时 80ms 合并重绘一次，未闭合的围栏按"代码块延续到结尾"处理。

```bash
tools/build_against_app.sh tools/unit-tests/ai_markdown.cpp /tmp/ai_markdown
QT_QPA_PLATFORM=offscreen /tmp/ai_markdown
```

覆盖：标题、围栏（含未闭合）、行内代码、粗体、有序/无序列表、链接、HTML 转义、
引用与分隔线。

## `osc133.cpp`、`ai_markdown.cpp`、`terminal_search.cpp`、`terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp` —— Shell 集成：从字节流里捞命令退出码

远端 shell 被注入一行设置后，每条命令结束会发 `OSC 133;D;<exit>`。TermWidget
在 libvterm 的 unrecognised-OSC 回调节点解析它，`shellCommandFinished(int)` 往
上抛；状态栏据此显示「命令失败 · 问 AI」。

这个测试直接喂字节断言信号：标准 D、裸 D（约定 -1 而不是 0）、A/B/C 不误
触发、普通文本不触发、OSC 被拆成两次 write 也能拼起来、标题 OSC 不受影响。

```bash
tools/build_against_app.sh tools/unit-tests/osc133.cpp /tmp/osc133
QT_QPA_PLATFORM=offscreen /tmp/osc133
```

## `kb_delete_tombstone.cpp`、`osc133.cpp`、`ai_markdown.cpp`、`terminal_search.cpp`、`terminal_links.cpp`、`ssh_config.cpp`、`session_layout.cpp` —— 删掉的文档不能被云端版本复活

用户反馈"删除文档弹冲突框，选保留云端/保留本地都删不掉"。根因是一条链：
pull 把刚删掉的文档又落回本地 → 同一批 push 里既推文档又推墓碑 → 服务端按
`updated_at` 判冲突 → 客户端**无条件**清墓碑，删除意图丢失。

修法：有墓碑的 id 不再出现在 `documentsChangedSince()` 里；`applyRemoteDocument()`
遇到墓碑直接拒绝复活（云端更新更晚时把墓碑顶到它之后，让下一轮删除赢）；
SyncClient 只清"服务端真的 applied 了"的墓碑，并立即重推一次。

```bash
tools/build_against_app.sh tools/unit-tests/kb_delete_tombstone.cpp /tmp/kb_delete_tombstone
QT_QPA_PLATFORM=offscreen /tmp/kb_delete_tombstone
```

覆盖：删除后文件消失且留墓碑、墓碑文档不进待推送列表、云端版本落不回来、
墓碑被顶到云端时间之后、冲突后删除意图仍在。

## `platform_ui.cpp` —— macOS 自启 plist 与平台快捷键展示

P2-5 里能在 Linux 上验证的纯逻辑：

- `autostart::macLaunchAgentContents()`：Label/RunAtLoad/`--tray`、路径 XML
  转义（`&` → `&amp;`）、整段是合法 XML；
- `shortcutDisplayText()`：Linux/Windows 显示 Ctrl，macOS 用
  `QKeySequence::NativeText` 显示 ⌘；空绑定显示"未绑定"；
- `tabSwitchShortcutText()`：Ctrl+1…8 / macOS ⌘1…8；
- macOS 菜单动作清单（`platformmenu::macMenus()`）：应用菜单
  About/Preferences/Quit 角色、文件/显示菜单包含新建终端/命令面板。

```bash
tools/build_against_app.sh tools/unit-tests/platform_ui.cpp /tmp/platform_ui
QT_QPA_PLATFORM=offscreen /tmp/platform_ui
```

真实 macOS/Windows 上的签名、公证、安装器升级按
`docs/PORTING_MACOS.md`、`docs/PORTING_WINDOWS.md` 的清单验收。

Windows Authenticode 辅助另有 Python 单测（不需要 Windows）：

```bash
python3 -m unittest discover -s packaging/windows/tests -v
```

## `openssl_modules.cpp` —— OpenSSL legacy provider 路径

RDP 的 NLA/MD4 需要 OpenSSL 3 legacy provider。测试覆盖：
没有候选目录时返回空；Linux 下 `app/lib/ossl-modules` 里的 `legacy.so`
能被找到。Windows/macOS 的候选目录由同一份代码按平台分支处理。

```bash
tools/build_against_app.sh tools/unit-tests/openssl_modules.cpp /tmp/openssl_modules
QT_QPA_PLATFORM=offscreen /tmp/openssl_modules
```

## `rdp_clipboard.cpp` —— RDP 剪贴板文本编解码

RDP cliprdr 的 `CF_UNICODETEXT` 是 UTF-16LE + NUL；测试覆盖中英文、emoji、
BOM（LE/BE）、空数据和奇数长度不越界。真实 RDP 服务端上的通道回调未在本机
验证（需要 Windows/RDP 服务端）。

```bash
tools/build_against_app.sh tools/unit-tests/rdp_clipboard.cpp /tmp/rdp_clipboard
QT_QPA_PLATFORM=offscreen /tmp/rdp_clipboard
```

## `os_icons.cpp` —— 国产发行版图标映射

P2 小优化：银河麒麟（`kylin`/`neokylin`）、统信 UOS（`uos`/`uniontech`）、
openEuler、龙蜥 Anolis、OpenCloudOS 的 os-release ID 映射到自绘 SVG；
未知发行版仍回落到 Tux，原有 ubuntu 映射不回归。

```bash
tools/build_against_app.sh tools/unit-tests/os_icons.cpp /tmp/os_icons
QT_QPA_PLATFORM=offscreen /tmp/os_icons
```

## `kb_delete.cpp` —— 知识库删除幂等

删文档时如果 sidecar 或 `.md` 任意一个已经不存在，旧逻辑会把
`QFile::remove()` 的 false 当成"没删干净"，弹出"请检查磁盘权限"——盘上其实
已经空了。测试覆盖：正常删除、重复删除、只剩正文没有 sidecar 的孤立文件，
都必须返回成功且文件确实不存在。

```bash
tools/build_against_app.sh tools/unit-tests/kb_delete.cpp /tmp/kb_delete
QT_QPA_PLATFORM=offscreen /tmp/kb_delete
```

## `accessibility.cpp` —— 高对比度与屏幕阅读器标签

P2-4：

- 切到 `high-contrast`，检查 `theme::bg()/text()/accent()`、WCAG 对比度
  （正文 ≥7:1、强调 ≥4.5:1）以及 QSS 已加载；
- `SessionStatusBar` 的可见工具按钮都有 accessibleName，状态栏和
  `TermWidget` 都能拿到 `QAccessibleInterface`；
- 用临时 QSettings 目录，不污染真实外观设置；结束恢复 system。

```bash
tools/build_against_app.sh tools/unit-tests/accessibility.cpp /tmp/accessibility
QT_QPA_PLATFORM=offscreen /tmp/accessibility
```

真实主窗口的高对比度观感靠截图检查（图标栏、按钮、表格、搜索框）。

## `team_snippet.cpp` —— 团队片段的 KB 载体

P2-3：片段以共享知识库文档为载体（tags 带 `tatoterm-snippet`，正文里一个
```snippet JSON 块）。测试覆盖 body 生成、roundtrip 字段、缺 name/tags 时用
文档标题/标签兜底、没有 snippet 块/坏 JSON/空命令拒绝。

```bash
tools/build_against_app.sh tools/unit-tests/team_snippet.cpp /tmp/team_snippet
QT_QPA_PLATFORM=offscreen /tmp/team_snippet
```

团队片段窗口自己共享的读本地 KB、别人共享的走 `/api/kb/shared?scope=team`；
界面靠截图/手动验证，服务端共享 API 已有测试。

## `session_recording.cpp` / `terminal_recording.cpp` —— 会话录制与审计

P2-2：

- `session_recording.cpp`：asciinema cast v2 header（尺寸/标题/who/what）、
  事件时间单调、UTF-8 多字节被拆到两个 chunk 也能拼回、旁车 metadata
  finished/事件数、停止后写入忽略、列表字段、导出 cast + 审计 JSON、
  删除、损坏 cast 跳过。
- `terminal_recording.cpp`：真实 `LocalTerminalSession` 开录制，发送
  `echo REC-E2E-OK`，停止后 RecordingStore 能列到一条 finished 的录制，
  cast 里含命令输出。停止时的信息框用定时器关掉，测试保持无头。

```bash
tools/build_against_app.sh tools/unit-tests/session_recording.cpp /tmp/session_recording
QT_QPA_PLATFORM=offscreen /tmp/session_recording
tools/build_against_app.sh tools/unit-tests/terminal_recording.cpp /tmp/terminal_recording
QT_QPA_PLATFORM=offscreen /tmp/terminal_recording
```

## `ssh_agent.cpp` —— SSH agent / FIDO2 公钥解析

P2 安全：`ssh-add -L` 的输出解析成 type/base64/comment，`sk-ssh-*` /
`sk-ecdsa-*` 标为硬件密钥；测试普通 ed25519、两种 SK 类型、空行/注释、
完整公钥行保留；`listKeys()` 在 agent 不可用时返回空/错误一致，不崩。

```bash
tools/build_against_app.sh tools/unit-tests/ssh_agent.cpp /tmp/ssh_agent
QT_QPA_PLATFORM=offscreen /tmp/ssh_agent
```

真正的硬件密钥登录目前受 libssh agent 认证限制，见
`docs/ARCHITECTURE.md` 第 19 节；不要把"能看到 agent 公钥"当成"硬件密钥
已经能登录"。

## `host_key_dialog.cpp` / `fingerprint_audit.cpp` —— 主机指纹强提示

P2 安全的一部分：

- `host_key_dialog.cpp`：Changed 默认「拒绝」，未勾选"已核对"前「仍然继续」
  禁用；旧/新指纹都展示；remember 默认 false，勾选后才 true。Unknown 首次
  连接默认可以继续并记住。Other 同 Changed。
- `fingerprint_audit.cpp`：TrustStore 的 `fingerprint_audit_log` 写入接受/
  拒绝记录，字段完整，重新打开数据库后仍在。

```bash
tools/build_against_app.sh tools/unit-tests/host_key_dialog.cpp /tmp/host_key_dialog
QT_QPA_PLATFORM=offscreen /tmp/host_key_dialog
tools/build_against_app.sh tools/unit-tests/fingerprint_audit.cpp /tmp/fingerprint_audit
QT_QPA_PLATFORM=offscreen /tmp/fingerprint_audit
```

真实换 host key 的链路在 `tools/host-key-tests/`。

## `ai_tools.cpp` —— AI 工具协议与只读安全门

P1-8：模型用 ```tool JSON 提议工具，TatoTerm 解析、校验参数、把诊断命令
限制成单条只读，再走审批。测试覆盖围栏/裸 JSON/未知工具；read_file 绝对
路径与单引号转义；check_service 注入拒绝；`run_diagnostic` 白名单正反例
（restart/rm/管道/串联/命令替换/清日志/改网络/清 dmesg/装包全部拒绝）；
结果文本带退出码和 8KB 截断。

```bash
tools/build_against_app.sh tools/unit-tests/ai_tools.cpp /tmp/ai_tools
QT_QPA_PLATFORM=offscreen /tmp/ai_tools
```

真正的"第二条 SSH 连接执行工具"在 `tools/ai-tool-tests/`。

## `deploy_ai_stream.cpp` —— AI 部署计划的 SSE 链路

本地假 HTTP 服务端返回 `text/event-stream`，把示例计划包在 ```json 围栏里
分块发回；验证 `AiClient` 的 endpoint 拼接、流式拼接、[DONE]、超时，以及
最终 `parseAiDeployPlan()` 能校验通过。不联网、不需要真实 API key。

```bash
tools/build_against_app.sh tools/unit-tests/deploy_ai_stream.cpp /tmp/deploy_ai_stream
QT_QPA_PLATFORM=offscreen /tmp/deploy_ai_stream
```

## `deploy_ai.cpp` —— AI 生成部署计划的提示词与解析

P1-7 的纯逻辑：`core/deployai.*` 生成 system/user prompt，并把模型回复
转成严格校验过的 `DeployPlan`。测试覆盖提示词里的 schema/幂等/回滚/禁止
sudo 等约束、目标 facts 和需求是否带上；解析纯 JSON、```json 围栏、前后
带说明文字；空回复、坏 JSON、空 steps、未知 type 一律拒绝；file 缺省 mode
正常。

```bash
tools/build_against_app.sh tools/unit-tests/deploy_ai.cpp /tmp/deploy_ai
QT_QPA_PLATFORM=offscreen /tmp/deploy_ai
```

真实模型调用需要用户自己的 key，不放进单测；界面（流式输出、校验通过才
能「使用这个计划」）由 `DeployAiDialog` 手动/截图验证。

## `deploy_plan.cpp` —— 部署计划模型与 plan/apply/rollback 脚本

P1-6 的底层：`core/deployplan.*` 校验 JSON 计划；`core/deployscript.*` 生成
每台执行的 shell，并按 `@@TT_STEP` / `@@TT_FILE` / `@@TT_SERVICE` 标记
解析结果。测试覆盖：

- JSON：示例往返、缺 name / 空 steps / 重复 id / 非法 mode / 未知 type；
- 协议：base64 detail 含换行、文件备份元数据、服务原状态；
- **本机真的执行生成的 shell**（临时目录路径带空格）：首次 plan CHANGE、
  apply CHANGED、第二次 apply 全部 SKIPPED、再次 plan OK；回滚恢复原文件、
  删除本次新建文件、执行命令 undo；失败命令退出非 0 且后续不执行；
- package/service 只检查生成脚本里包含安装/启动/卸载/停止命令（真实安装
  需要 root，不放进单测）。

```bash
tools/build_against_app.sh tools/unit-tests/deploy_plan.cpp /tmp/deploy_plan
QT_QPA_PLATFORM=offscreen /tmp/deploy_plan
```

SSH 链路（DeployRunner → BatchRunner → 真 sshd）在
`tools/deploy-tests/`。

## `monitor_history.cpp` —— 监控历史与阈值告警

P1-4 的两个纯逻辑件：`MonitorHistory`（300 点环形、无效样本不进、超出丢最旧）
和 `MonitorAlertTracker`（超限只报一次、掉到阈值 -5 才重新武装、5 分钟冷却）。
覆盖容量/时间戳/网速保留、首次超限、持续超限不重复、回差内不武装、冷却内不
再报、冷却结束再报、内存+磁盘同时超限、无总量数据不误报。

```bash
tools/build_against_app.sh tools/unit-tests/monitor_history.cpp /tmp/monitor_history
QT_QPA_PLATFORM=offscreen /tmp/monitor_history
```

监控面板本身是界面，靠截图 + `tunnel_e2e`（真 sshd 上摘要出现）验证。

## `monitor_stats.cpp` —— 会话内监控的采样解析

SSH 连上之后会开一条常驻 exec 通道跑采样脚本（`src/ssh/sshworker.cpp` 的
`kMonitorScript`），每 ~2 秒吐一个数据块：`/proc/stat` 第一行、MemTotal/
MemAvailable、`/proc/net/dev`，以及带 `DF ` 前缀的全部挂载点、带 `PS_CPU ` /
`PS_MEM ` 前缀的两份 Top 进程。`core/monitorstats.cpp` 把相邻两次采样做差，
算出 CPU 占用和网速；状态栏摘要、监控面板的历史曲线/挂载点/Top 进程都来自它。

钉住的是几个容易算错的地方：第一次采样算不出 CPU%（给 -1 而不是 0）、内存用
Total−Available（不是 MemFree）、`lo` 不计入网速、计数器回绕给 0、垃圾块
valid=false 不崩。

```bash
tools/build_against_app.sh tools/unit-tests/monitor_stats.cpp /tmp/monitor_stats
/tmp/monitor_stats
```

## `rdp_desktop_size.cpp` —— RDP 请求的桌面尺寸

`src/rdp/rdpdesktopsize.{h,cpp}` 决定"向服务端请求多大的桌面"，而这一项决定的
正是**远程桌面的文字看起来多大**。它是从 Rdpsession 里抽出来的纯函数，就是为了
能被这样直接测——因为"要不要乘 devicePixelRatio"这一步很容易搞反，搞反了不报错、
不崩，只在 HiDPI 笔记本上表现为"远程文字只有一半大"（用户实测反馈过：Win7 目标 +
本机 200% 缩放，分辨率太高、字看不清）。

```bash
tools/build_against_app.sh tools/unit-tests/rdp_desktop_size.cpp /tmp/rdp_desktop_size
/tmp/rdp_desktop_size
```

覆盖：1x 屏上两档一致、2x 屏上"跟随本机"不乘缩放比而"物理分辨率"乘、1.5x 要
四舍五入（截断会少一像素）、固定尺寸与屏幕无关、坏值（0x0 / 99999x99999 / 缺高度）
一律兜底 1280x800 而不是把坏数字发给服务端、拿不到屏幕不崩、取值不认识时退回
"文字大小正确"那一档。

## `settings_layout.cpp` —— 设置界面别把东西挤在一起

这个测试是给两个"看得见但编得过、也测不出来"的问题写的，建的是**真的
`SettingsDialog`**（八个分页全在里面），逐页测量：

### 第一轮：控件挤在一起 = 格子撞了，不是空间不够

远程桌面那一页新加「分辨率」之后，用户反馈"设置界面应该是空间不够，所以增加的
rdp->分辨率和其他的挤在一起"。

结论是**真正的原因不是空间不够，是格子撞了**：那一页用的是 `QGridLayout`，
第 4 行早就被"本地音频"勾选框占着（`4, 0, 1, 2`），而新加的「分辨率」标签和
下拉框也放在 `(4,0)` `(4,1)`。**QGridLayout 对同一格放两个控件不报任何错**，
它只是叠在一起画，渲染出来就是「分辨」和「音频」两个字重叠、下拉框盖住勾选框。

为此查两件事：

1. **同一格不能有两个控件**（`checkGridOverlaps`）。叠着不改变 `sizeHint()`，
   所以"尺寸检查"永远查不出来，必须单独遍历 `getItemPosition()` 统计格子占用。
   报错会连控件文字一起打出来，一眼能认出是哪两个。
2. **每个下拉框里每一段文字都放得下**。用样式算出的真实文字区
   （`QStyle::SC_ComboBoxEditField`，已经去掉边框/内边距/右边箭头）跟
   `QFontMetrics::horizontalAdvance()` 比。
   一开始这里写的是"控件宽 × 0.65"这种经验值，**它给出过假报**：`1280 × 800`
   被算成"需要 80px、只有 78px 可用"（于是把空格去掉了），而真实文字区是 94px，
   绰绰有余。去掉空格本身没坏事，但当时的理由不成立——现在改用量出来的值。

### 第二轮：这一页内容太多 = 正文区只有 621px

用户又反馈"设置界面还是拥挤，这一页的内容太多了"。量一下就清楚了——卡片
960×660 是设计稿定死的，减掉 38px 标题栏，正文区只有 **621px**，而各页的**最小**
高度是：

| 分页 | 最小高度 | 结果 |
|---|---|---|
| 通用 | 648 | 超出 27px |
| 外观 | 453 | 放得下 |
| 终端 | 479 | 放得下 |
| 远程桌面 | 720 | 超出 117px |
| 快捷键 | 194 | 放得下 |
| 账号与同步 | 616 | 放得下（只剩 5px） |
| 安全与密钥链 | 399 | 放得下 |
| 关于 | 454 | 放得下 |

`QStackedWidget` 对放不下的页面不报错，直接把页面压到 621，行距和说明文字全被
挤在一起——正是用户看到的样子。

**没选"把卡片加高"**：720 只是远程桌面这一页，而且设计稿定的是 660，再高在
768 行的笔记本上（去掉标题栏/任务栏只剩约 700）就装不下了。改成
`settingswidgets::wrapScrollablePage()` **每页各自套一层滚动区**：页面被撑到
`max(视口, 自身最小高度)`，所以放得下的页根本不出滚动条，只有真放不下才出。

对应新增的检查：**`checkPageNotSqueezed`**（内容超过正文区时必须真的有滚动条，
而且滚动条要可见、有宽度：只写 QSS 的 `handle` 不写 `width` 时滚动条是不画的）、
**`checkNoHorizontalScroll`**（横向不该出现滚动）。溢出的页面会多存一张
"滚到底部"的图，用来确认最后那一节没被裁一半。

### 跑法

```bash
# PNG 默认存到 /tmp/settings-page-*.png，可用 argv[1] 换目录；
# 溢出的页面额外存 settings-page-N-bottom.png
QT_QPA_PLATFORM=offscreen /tmp/settings_layout /tmp
```

**测试里必须加载真实样式表和字体**（`theme::registerBundledFonts()` +
`applyBasePalette()` + `applyStyleSheet()`）：标题栏高度、设置行的行高、字号全在
`assets/qss/*.qss` 里，不加载就量到 Qt 默认样式下的尺寸（正文区会是 629 而不是
621），跟应用里对不上。offscreen 平台会打一行
`This plugin does not support propagateSizeHints()`，无害，忽略即可。

## `settings_search.cpp` —— 设置搜索没被滚动容器挡住

搜索是**遍历分页里的控件**找文字的，而这一轮每个分页外面都套了一层滚动容器。
要是还照 `QStackedWidget::widget(i)` 拿"页面"，拿到的是 `QScrollArea`——它的
layout 里只有视口，推不出"这一页有哪些小节"，于是每条结果的标题都会丢掉
`RDP · ` 这种小节前缀。不报错、不崩，只是搜索结果变难读。

所以固定了几条断言：小节前缀还在（搜「RDP」的结果里有 `RDP · …`）、命中的
`pageIndex` 真的对应那一页（搜「字体」恰好命中外观/终端/远程桌面三页）、
命中的控件确实在它自己那一页的子树里、页名命中时给一条"整页"结果、不存在的词
返回空。

```bash
QT_QPA_PLATFORM=offscreen /tmp/settings_search
```

## `bundled_font.cpp` —— 随包分发的字体真的生效、且没被拉伸

背景见 `assets/fonts/README.md`：界面字体（Barlow Condensed）和中文字体（未来荧黑
压缩体 / Glow Sans SC）都是随包分发的，因为发行版基本不会预装。中文字体还有个
陷阱：它是**压缩字形**（OS/2 `usWidthClass` = 2 = 62.5%），Qt 当它是**回退字体**
时会做合成横向拉伸（×1.55），汉字会被撑宽。

所以这个测试查两头：

1. 字体真的编进了 qrc（`:/fonts/GlowSansSC-Compressed-Regular.otf`，字节数对得上）；
2. `theme::defaultCjkFontFamily()` 拿到族名、`QFontDatabase` 里查得到；
3. **规范化前确实是拉伸的**（1.5~1.7 倍）—— 这条不是在夸现状，是证明"测试量得
   出拉伸"，不然下面那条就没意义；
4. 调 `theme::normalizeCjkFontWidth()` 之后，回退链与单族宽度一致（1.00 倍）；
5. 默认样式表里内置中文字体排在 `"Noto Sans CJK SC"` **前面**（排后面就白搭：
   装了 Noto 的机器上汉字永远被 Noto 抢走）；
6. `headingFont()` 的候选族里它在 `Barlow Condensed` **后面**（反了的话拉丁字符
   会走中文字体里的拉丁字形）；
7. 落到真控件上：QLabel 经 QSS 解析出的字体链里有它，且汉字宽度与单族一致。

**它会在 `/tmp/tatoterm-bundled-font-test` 建一个沙箱并把
`XDG_CONFIG_HOME`/`XDG_DATA_HOME`/`XDG_CACHE_HOME` 指过去**——必须在任何
QSettings 读取之前（`theme.cpp` 那些是函数内 static，第一次读就缓存住了）。这样
测的是"全新安装、什么都没设过"的**默认行为**，不受开发机上
`[appearance] cjkFontFamily` 的影响。

两个模式，**必须在两个进程里跑**（同上的 static 缓存原因）：

```bash
QT_QPA_PLATFORM=offscreen /tmp/bundled_font          # default：什么都没设过
QT_QPA_PLATFORM=offscreen /tmp/bundled_font gone     # 选过一款本机现在没了的字体
```

`gone` 模式是写完测试才发现的**真问题**，值得记下来：拿 fontconfig 问一个不存在
的族名，它**不返回空**，而是给你"最接近的"那款（实测请求一个随便编的名字，拿到
Noto Sans CJK SC），于是旧代码会把一款**无关字体**的副本改掉宽度再注册进去，而
真正要被修复的内置字体仍是没改过的 → 回退链里的汉字依旧被拉伸（实测 79px）。
修完两处：① 定位字体时要比对匹配结果的 `FC_FAMILY` 是否真的含这个族名；② 内置
那款**无论用户选没选都要规范化**（它固定接在回退链里当兜底），且排在用户选的那
款**前面**注册（同族名时晚注册的赢，让用户的选择优先）。gone 模式现在断言：失效
的选择后面紧跟着内置那款、它在 Noto 前面，而且控件上的汉字宽度等于内置字体单族
（36px，而 Noto 是 45px——不是它才算过）。

## `document_font.cpp` —— 知识库文档正文的字体必须是同一个

用户反馈：同一个文档在"普通"和"源码"两个模式下字体不一样。原因是普通模式自己
没有 `font-family`，顺着 QSS 顶部那条 `QWidget` 规则用了界面字体（Barlow Condensed
14px）；源码模式写死 `"IBM Plex Mono", monospace 12px`；团队共享那边的只读正文也是
`QTextBrowser` 默认走界面字体。修法是把三者收敛到 QSS 里**同一条**声明
（`#EditorSource, #EditorPreview, #KbSharedBody { … }`），再让
`theme::applyDocumentFontOverride()` 按新增的"设置 · 外观 · 文档字体"改写它。

这条链子断在哪一环都不报错、不崩，只会表现为"看起来还是两个字体"或"设置点了没
反应"，所以固定了这几条：

1. 样式表里确实有一条几个 objectName **共用**的 `font-family` 声明，选择器列表里
   三处都列全了，而且它们各自**没有**再单独声明一份（又写一份就是"改一条漏一条"
   ——这条提醒自己别写错：共用规则里的 `#EditorPreview {` 只是子串，不算独立规则）；
2. `theme::defaultDocumentFontFamily()`（设置页下拉框的初始值）是本机真实存在的
   族名；
3. 落到**真控件**（`QPlainTextEdit#EditorSource` + `QTextEdit#EditorPreview` +
   `QTextBrowser#KbSharedBody`）上：三处拿到的字体族、字号完全一致；
4. 设过一款文档字体后三处**一起**变（不是只改一个），且界面字体那条
   `Barlow Condensed` 声明没被带偏。

跟 `bundled_font.cpp` 一样在 `/tmp/tatoterm-document-font-test` 建沙箱（必须在任何
QSettings 读取之前指向它），并且必须在两个进程里跑：

```bash
QT_QPA_PLATFORM=offscreen /tmp/document_font          # default：什么都没设过
QT_QPA_PLATFORM=offscreen /tmp/document_font chosen   # 设过一款文档字体（DejaVu Sans Mono）
```

## `profile_refresh.cpp` —— 昵称/头像要能实时刷新（假 HTTP 服务端）

用户反馈：“账号与同步，昵称和头像功能，并不能实时更新，应用退出，再次启动才会
生效。” 根因是 `SyncClient` **只在登录/恢复会话那一次**拉过 `/api/me/`，进程起来
之后就再也不拉了——而昵称和头像是在**网页**账号管理页改的（客户端只有“已同步
设备”/“管理后台”两个跳浏览器的入口，没有编辑界面），所以改完回到应用看到的
一直是旧值。修法两处：① 每轮同步开头刷一遍（`beginPullChain()`）；② 账号面板
显示出来时刷一遍（`AccountSyncPanel::showEvent()`）。另外 `/api/me/` 现在每轮同步
都要走，而 access token 只有 30 分钟寿命，`fetchProfile()` 遇到 401 会先换 token
再重试一次。

这个测试拿一个**假 HTTP 服务端**（`QTcpServer`，实现同步链会碰到的那几个端点）
把这些串起来真跑：用真的 `SyncClient`、真的登录/同步链，只把服务端换成本地说
JSON 的桩。要钉的：

1. 登录后拿得到昵称/头像（基线）；
2. `syncNow()` 会重新拉一遍 `/api/me/`，而且头像 URL **没变**时也会重新下载
   （服务端换头像是覆盖同名文件、URL 不变——按 URL 去重就等于换不了头像）；
3. `refreshProfile()` 能刷新，而且把 `AccountSyncPanel` 真的 `show()` 一下也能
   看到它发请求；
4. access token 过期（服务端开始回 401）时会先换 token 再重试，不是静默失败。

两个坑（都真的踩过，写在这里免得下次再踩）：

* 要用 `QNetworkProxy::setApplicationProxy(NoProxy)`——这台机器上有系统代理，
  不禁掉的话发给 `127.0.0.1` 假服务端的请求会被代理吞掉，表现为“一条请求都没
  到”；
* 解析请求行时想去 query 要判 `indexOf('?') >= 0` 再截，`QByteArray::left(-1)`
  会得到**空数组**（路径全空，全走 401/404）。

```bash
QT_QPA_PLATFORM=offscreen /tmp/profile_refresh
```

## `sync_refresh.cpp` —— 同步的另外几类落地之后，界面靠什么知道

用户问"连接的同步、知识库、团队是不是也实时更新的"。四条链的机制并不一样，这个
测试把四条都钉住（账号资料那条见 `profile_refresh.cpp`）：

| 链 | 怎么通知界面 |
|---|---|
| 连接（`ProfileStore`） | 它**不是 QObject、根本没有变更信号** → `ConnectionManagerView` 在 `syncFinished` 里显式 `refreshAll()` |
| 知识库（`KbDocumentStore`） | `applyRemoteDocument()` 不逐条 emit（一次 pull 可能上百篇）→ `SyncClient` 整批落地后补发一次 `notifyRemoteChangesApplied()` |
| 团队（`TeamStore`） / 消息（`MessageStore`） | 同上，补发 `teamsChanged()`/`messagesChanged()` |

四条链都跑在一个**真的 `ConnectionManagerView`** 上（它构造时会自己 new
`TeamStore`/`MessageStore` 并 attach 给 `SyncClient`、把 `KbDocumentStore` 也接上，
所以是端到端的），服务端是本地假服务端。断言：

1. 另一台设备/网页上新增的连接**自己出现在主机列表里**（不用手动刷新）；
2. 团队/消息/文档落地后各自的变更信号响了，且数据真的在 store 里（未读数、
   "我的团队"、正文落盘）；
3. 远端没变化的那一轮**一个变更信号都不发**（不然每 5 分钟一轮的自动同步会把列表
   反复重建，把用户正在看的选中态/滚动位置顶掉）；
4. **打开着的文档**跟着远端更新（不用重开），但**本地有未保存改动时不被覆盖**；
5. 列表是增量的：再加一条远端连接也照样出现；
6. 账号换过之后本地留着"属于别的账号的 server_id"：服务端在 push 响应里把这条丢进
   `rejected`，客户端要清掉本地那个坏 `server_id`（实测踩到过：不清的话每轮都拿它
   去撞服务端主键，`/api/sync/push/` 回 500，待同步计数永远清不掉，而且同一轮里排
   在连接后面的知识库/团队那两段全都不会执行），**而且要同时把 `updated_at` 顶到
   水位线之后**——只清 server_id 的话它会落到水位线以下、下一轮根本不会被选中重推；
   断言到"下一轮真的以**新** UUID 推上去了"（假服务端回 `applied` 时按真服务端那样
   盖一个"现在"的 `updated_at`，服务端回的 id 又写回本地，所以 `server_id` 变成新值
   就证明这一轮真的推过）。

写完当场验过"测试能不能抓住原来的 bug"：把四处新接线临时注释掉重跑，
上面第 1 条（行数 0）与团队/消息那两条确实报失败；服务端那两处的对应测试见
`server/sync/tests.py` 与 `server/knowledgebase/tests.py`（同样验过"改回旧写法确实报错"）。

```bash
QT_QPA_PLATFORM=offscreen /tmp/sync_refresh
```

### 假服务端的几个坑

`fakesyncserver.h` 里的桩是按 "server/ 的 serializer 会吐什么" 写的，**少一个字段就
会静默变样**：

* pull payload 里每条记录的 `deleted_at` 必须显式给 `null`——客户端判的是
  `!o.value("deleted_at").isNull()`，缺这个 key 时 `value()` 返回 `Undefined`、
  `isNull()` 为 false，于是整条被当成"远端删除"（踩过：连接一条都进不来，
  而且日志上完全看不出）；
* memberships 里 `user` 必须是假 `/api/me/` 返回的那个数字 id，否则
  `applyTeamsPayload()` 的 `isMe` 判不出来，团队不会进"我的团队"。
* `/api/sync/push/` 不是简单回一个空对象了：它会把请求里推上来的 profiles 原样
  回进 `applied`（每条盖一个"现在"的 `updated_at`），`rejectedProfileIds` 里列出的
  id 则回进 `rejected`——测"客户端有没有按服务端给的 id 回写本地"和"收到 rejected
  后有没有自愈"都要靠它。改这个桩的时候注意：客户端只把 `applied` 当"推成功了"，
  真服务端就是这么回的。

## 用哪个脚本编

`tools/build_against_app.sh`（**通用**，不是 assist 专属）：它复用
`build/CMakeFiles/tatoterm.dir/` 里 CMake 生成的编译/链接参数，只把 `main.cpp.o`
换成测试自己的 main——链接的是同一份目标代码，不存在"测试里编的是另一份源码"
这种假通过。前提是先跑过一次 `cmake --build build`。

**注意这里有个反向的坑（踩过）**：既然链接的是构建目录里**已有**的目标文件，
那么**改了 `src/` 下的代码、不重新 `cmake --build build`，测试跑的仍然是旧代码**。
这次的症状是"改了 `syncclient.cpp` 却一点用都没有，断言照旧失败"，而且日志上看不出
任何异常（连新加的那行 `qWarning` 都不打，因为它压根不在测试二进制的代码里）。
改 app 源码之后一定要先重编应用，再编测试。

需要真服务端的两套端到端测试在 `tools/assist-tests/`，跑法见那边的 README。

两个界面测试都要先编再用 `tools/build_against_app.sh` 链接，命令是同一套：

```bash
cmake --build build -j8
for t in settings_layout settings_search rdp_desktop_size bundled_font document_font profile_refresh sync_refresh upgrade_window session_tab_key; do
  bash tools/build_against_app.sh tools/unit-tests/$t.cpp /tmp/$t
done
QT_QPA_PLATFORM=offscreen /tmp/settings_layout /tmp
QT_QPA_PLATFORM=offscreen /tmp/settings_search
QT_QPA_PLATFORM=offscreen /tmp/rdp_desktop_size
QT_QPA_PLATFORM=offscreen /tmp/bundled_font
QT_QPA_PLATFORM=offscreen /tmp/bundled_font gone
QT_QPA_PLATFORM=offscreen /tmp/document_font
QT_QPA_PLATFORM=offscreen /tmp/document_font chosen
QT_QPA_PLATFORM=offscreen /tmp/profile_refresh
QT_QPA_PLATFORM=offscreen /tmp/sync_refresh
QT_QPA_PLATFORM=offscreen /tmp/upgrade_window
QT_QPA_PLATFORM=offscreen /tmp/session_tab_key
```

## `upgrade_window.cpp` —— 左栏"升级"图标点一下会开出两个窗口

用户反馈："点击左侧栏的升级按钮，弹出两个升级窗口"。取现场（临时探针：

真 `ConnectionManagerView` + 假 releases 服务端，点一下数顶层窗口）之后发现：

- 点**一次**只开一个；
- **连点两下**（双击，或者第一下看着像没反应又点了一下）就开出**两个几何位置完全
  相同**的窗口——第二个严丝合缝盖在第一个上面，用户看到的是"点了没反应"，任务栏/
  窗口列表里却是两个，关掉上面那个后面还冒出一个。

根因：升级窗口有三个入口，以前三处各自 `new UpgradeDialog`，谁也没做"已经开着就
提到前面"：① 左栏图标（`ConnectionManagerView::openUpgradeDialog`）；② 设置 · 关于页
的"检查更新"（收到 `updateAvailable(user=true)` 之后）；③ 消息中心系统消息上的
"查看并升级"（最终转到 ①）。现在统一走 `UpgradeDialog::present()`，`static
QPointer` 记着当前那一个：同一版本就 `raise()+activateWindow()`，不同版本就先删旧的
再开新的。

这个测试同时钉住两条容易在修"单实例"时踩坏的性质：

1. **关掉之后还能再打开**——别写成"开过一次就永远打不开"（`WA_DeleteOnClose` 之后
   `QPointer` 会自动置空，这条就是验证它真的置空了）；
2. **开着窗口时服务端又发了一版**，要换成新的版本号，不能继续展示过期那一版。

15 项断言。注意里面的窗口计数用的是 `QApplication::topLevelWidgets()`（真的有几个
窗口），不是 `findChildren<UpgradeDialog*>()`（对象还在但没显示的也算）——用户说的
"两个窗口"是前者。

反过来验过这个测试真的钉得住：先把测试编出来、**不重编应用**（链接到的还是旧目标
代码）跑一遍，正好重现用户的现象（第二下变 2 个窗口、关于页那条变 3 个）；重编应用
之后再跑全过。

## `session_tab_key.cpp` —— Tab 不该被本地焦点链吃掉

用户反馈：在会话里按 Tab 想补全命令，焦点反而从会话里切了出去（终端、远程桌面
(RDP/VNC/SPICE) 都是）。

根因不在各个子类的 `keyPressEvent`——那些里都写着“不调用 `QWidget::keyPressEvent`，
避免这个按键被本地当成 Tab 处理掉”，那句话描述的现象是真的，但防的是另一回事。
**Tab 是在 `QWidget::event()` 里由 `focusNextPrevChild()` 消费掉的**，它返回 true
时这个按键就变成了“切换焦点”、**根本走不到 `keyPressEvent`**。修法是在基类那一层
堵住：`RemoteDisplayView::focusNextPrevChild()` 返回 false（RDP/VNC/SPICE 共用）；
终端侧的 `TermWidget` 本来就是这么做的。

测试走**真实的 QWidget 焦点机制**（会话控件和普通控件放同一个窗口，发一个 Tab 后断言
焦点没动），而不是去检查源码里有没有那几行。关键的一条是**对照组**：普通控件按 Tab
**必须**真的被切走，否则说明 offscreen 下这套窗口根本切不动焦点，后面那些“没切走”
就都只是假通过。

Shift+Tab 另算一段：Qt 把它归一成 `Qt::Key_Backtab` 并且把 ShiftModifier 清掉了，
各协议都得自己补——所以这里用 libvterm 实测了字节序列：Tab 是 `\t`，Shift+Tab 必须
是 CSI Z（`1b 5b 5a`）而不是裸 Tab（如果在远端变成裸 Tab，用户在 vim 里按 Shift+Tab
会往前跳而不是缩进）。10 项断言。

## `terminal_selection.cpp` —— 折行显示的一行，复制出去还得是一行

用户反馈：选中一条长到要折行的输出，复制/中键粘贴之后看起来变成两行；但按 Home
又回到行首——说明回车键没真按下去，shell 的输入缓冲区里多了一个 `\n`（bracketed
paste 下 readline 把它当输入内容）。

根因：`TermWidget::selectedText()` 按**屏幕行**拼文本，每行之间无条件加 `'\n'`，
把"自动换行"当成了"硬换行"。修法是用 libvterm 的 `lineinfo.continuation` 判断：
被折行接上来的那一行前面不写换行。回滚缓冲区里的历史行也得带这个标记，所以推入
回调从旧版 `sb_pushline` 换成了 `sb_pushline4`（旧接口拿不到它）。

```bash
tools/build_against_app.sh tools/unit-tests/terminal_selection.cpp /tmp/terminal_selection
/tmp/terminal_selection
```

覆盖：60 字符长行折成两行（无换行）、两条真独立行（有换行）、**正好占满一行再回车**
（不能被误判成折行，这条挡的是"只看上一行是否满"那种偷懒判法）、折行处的真实空格
不能被裁掉、宽字符跨不过行尾时 libvterm 留下的空白占位不能多复制一个空格、中文
整行折行、逻辑行尾的空白仍然照旧裁掉、以及滚进回滚缓冲区之后的折行。10 项断言。
（测试里换行用 `\r\n`：单独的 `\n` 只下移一行、不回列首。）

## `kb_sync_state.cpp` —— 未确认的文档不能被水位线挡在推送之外

用户反馈"几篇文档一直显示未同步，手动点同步也不行"。那四篇是换登录账号前建的，服务端
每轮都以 `id belongs to another account` 拒收；而 `performKbPush()` 选文档只看
`updatedAt > sync/kbLastSyncedAt`，水位线取自服务端 `server_time` 且每轮都在前进——于是
它们的 `updatedAt` 落到水位线之下之后，push 选不中、pull 用的又是同一个 `since`，界面就
永远停在"待同步"。修法是在 `KbDocumentStore::documentsChangedSince()` 里补上
`|| doc.unsynced()`：只要本地还没被服务端确认过，每轮都重试（服务端把归属改对之后下一轮
就能上去，不用重启应用）。同时 `SyncClient` 对同一个 id 的 rejected 日志只打一次，免得
每 5 分钟刷四行把别的原因淹掉。

```bash
tools/build_against_app.sh tools/unit-tests/kb_sync_state.cpp /tmp/kb_sync_state
/tmp/kb_sync_state
```

覆盖：已同步且老于水位线不重复推送、未确认且老于水位线仍然推送（核心，去掉修复后这条
断言确实失败）、水位线之后的新改动照常推送。

## `kb_footer_sync_state.cpp` —— 底部"待同步/已同步"必须反映真实状态

用户反馈"右下角仍然显示待同步，重新保存和点立即同步都一样"。同步本身是好的（四篇文档的
`syncedAt` 已经被服务端确认过），坏在 `KbEditorView::updateSaveState()` 那一行是 Phase 8b
的占位实现——写死 `setText("本地 · 待同步")`，注释还留着"这轮 syncedAt 恒为 0"，接上真实
同步之后没人改，于是**任何文档、任何时候**都显示待同步。修法：按 store 里的
`unsynced()`/`serverId` 算；另外 push 成功只推进 `syncedAt`、不改 `updatedAt`，
`refreshFromStoreIfUnmodified()` 里的"内容变了才重载"会直接早退，所以在那个函数开头补一次
标签刷新，同步完成后标签才跟着变。

```bash
tools/build_against_app.sh tools/unit-tests/kb_footer_sync_state.cpp /tmp/kb_footer_sync_state
QT_QPA_PLATFORM=offscreen /tmp/kb_footer_sync_state
```

覆盖：已同步的文档显示「已同步」、本地有未确认改动显示「本地 · 待同步」、切回另一篇时标签
跟着变（不是一次性）。真 `KbEditorView` + 临时目录里的真 `KbDocumentStore`，不碰用户数据。

## `sync_stats_split.cpp` —— 同步条数要按"连接 / 知识库"分开算

用户反馈"账号界面的同步显示的条数是连接的数量，应该区分显示"。原来统计卡片只有一行
`连接 N 条 · M 条待同步`：N 是连接数，M 却把分组/标签也算进去，知识库完全不显示——
两个数字对不上，也看不出知识库同步没有。现在卡片是两行 × 三列（总数 / 已同步 / 待同步）：

- **连接与分组**：总数 = 连接 + 分组 + 标签；待同步 = 晚于 `sync/lastSyncedAt` 的这三类
  （跟 `performPush()` 选条逻辑一致）。
- **知识库**：总数 = 文档数；待同步 = `unsynced()`/没 serverId 的文档 + 还没推上去的
  删除墓碑（跟文档列表那个小方块、左栏角标同一个判据）。

```bash
tools/build_against_app.sh tools/unit-tests/sync_stats_split.cpp /tmp/sync_stats_split
QT_QPA_PLATFORM=offscreen /tmp/sync_stats_split
```

真 `AccountSyncPanel` + 假同步服务端（`fakesyncserver.h`）：连接与分组总数按三类相加、
知识库总数按文档数、已同步 + 待同步 = 总数、新建文档后总数与待同步各 +1 而已同步不变。
`/tmp/sync_stats_split.png` 是它抓的一张图，改样式时可以直接看排版。

**踩过的样式坑**：卡片原来在 `theme::styleDynamic()` 里裸写 `border: 1px solid …`，Qt 会把
这条声明套到**所有子控件**上，网格里每个数字各画一圈边框；改成
`QWidget#SyncStatsCard { … }` 才只画外框。另外卡片要 `QSizePolicy::Fixed` 竖向，否则外层
布局把两行数字撑得上下全是空白。

## SSH agent 转发 E2E（不在无头单测里）

`tools/ssh-agent-tests/run_agent_forwarding_e2e.sh` 起私有 sshd + ssh-agent，
验证远端 `ssh-add -l` 能看到本机 agent 的密钥。先运行：

```bash
tools/build_against_app.sh tools/ssh-agent-tests/agent_forwarding.cpp /tmp/agent_forwarding_e2e
tools/ssh-agent-tests/run_agent_forwarding_e2e.sh
```
