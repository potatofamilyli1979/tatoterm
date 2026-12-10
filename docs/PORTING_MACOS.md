# macOS 移植与发布

macOS 的构建/打包已有 GitHub Actions（`.github/workflows/build-macos.yml`，
Intel/Apple Silicon 双架构）；菜单栏、⌘ 快捷键和开机自启已在真实 Mac 上验证。
签名/公证、应用内自动更新和 SPICE 仍未完成。

## 已有

- **构建**：macos-15 / macos-15-intel，Qt 6.8.3 + libssh/FreeRDP/libvncserver/
  fontconfig/openssl，qtkeychain 0.15 对同一份 Qt 编译；SPICE 关闭，RDP/VNC 开。
- **打包**：`macdeployqt` 产出 dmg；未配证书时 ad-hoc 签名（`-codesign=-`）。
- **RDP NLA 的 OpenSSL legacy provider**：Homebrew 的 OpenSSL 3 把 MD4 放在
  `lib/ossl-modules/legacy.dylib`，`macdeployqt` 不会自动打包；workflow 会把它
  放进 `Contents/Resources/ossl-modules/`，把依赖改到 bundle 内的 libcrypto，
  启动时 `opensslmodules::configure()` 设置 `OPENSSL_MODULES`。缺了它连只接受
  NLA 的 RDP 服务器会在认证阶段失败。
- **开机自启**：`src/app/autostart.cpp` 写
  `~/Library/LaunchAgents/com.tatoterm.app.plist`，登录时以 `--tray` 启动；
  plist 内容由 `autostart::macLaunchAgentContents()` 生成，XML 转义有单测。
- **快捷键展示**：`app/shortcutdisplay.*` 用 `QKeySequence::NativeText`，
  macOS 显示 ⌘；实际按键仍走 `ShortcutRegistry` 的 `Qt::CTRL`（Qt 在 macOS
  映射为 Command）。
- **Cmd 快捷键**：Qt 的 `Qt::CTRL` 在 macOS 就是 Command，现有 Ctrl+K /
  Ctrl+Shift+T 等绑定在 macOS 上自动变成 ⌘K / ⇧⌘T；设置页显示也跟着换。
- **原生菜单栏**：`app/platformmenu.*` 定义应用菜单（About/Preferences/Quit）、
  文件（新建本地终端/关闭当前标签页）、显示（命令面板/全屏）、窗口
  （最小化/缩放）；`SessionWindow` 在 `Q_OS_MACOS` 下挂到 QMenuBar，应用
  菜单用 QAction 的 About/Preferences/QuitRole。动作清单有单测。**已在真实
  Mac 上验证菜单栏、⌘ 快捷键和开机自启。**

## 构建验证记录

2026-12-06 通过 GitHub Actions（run `47636951004`，workflow_dispatch）在
`macos-15` / `macos-15-intel` 两个 runner 上编译成功并产出 dmg，**未签名
（ad-hoc）**；同一次修掉了 clang 下终端搜索选区的 `int` 窄化编译错误
（`4a17d58`）。

2026-12-10 用户已在真实 Mac 上验证基本运行、菜单栏、⌘ 快捷键和开机自启；
仍使用未签名 dmg。这不等同于签名/公证或自动更新完成。

## 签名 + 公证（需要 GitHub Secrets）

在仓库 Settings → Secrets and variables → Actions 配：

| Secret | 内容 |
|---|---|
| `MACOS_CERT_P12_BASE64` | Developer ID Application 证书 + 私钥导出的 .p12 的 base64 |
| `MACOS_CERT_PASSWORD` | .p12 密码 |
| `MACOS_SIGN_IDENTITY` | 例如 `Developer ID Application: Your Name (TEAMID)` |
| `MACOS_NOTARY_APPLE_ID` | Apple ID |
| `MACOS_NOTARY_PASSWORD` | App 专用密码（不是登录密码） |
| `MACOS_NOTARY_TEAM_ID` | Team ID |

工作流会：导入证书到临时 keychain（有证书时）→ `macdeployqt -codesign=...`
→ `codesign --verify --deep --strict` → `notarytool submit --wait` →
`stapler staple/validate`。没有证书/公证凭据时自动退回 ad-hoc，不阻塞普通构建。

**目前没有在真实 macOS runner 上跑过这套 secret 流程**；第一次配好后要看
Actions 日志，重点确认 `codesign --verify` 和 `stapler validate` 都通过。

## 还没做

- **SSH 配置导入**：macOS 默认不存在 `~/.ssh/config`，v0.9.4 起在 macOS 上
  隐藏「导入」入口；Linux/Windows 保留。需要导入时可在 macOS 手动创建 config
  后再用其它方式处理（当前没有 UI 入口）。
- **应用内自动更新**：`UpdateService::installKind()` 在 macOS 返回
  Unsupported，升级窗口只给 dmg 下载地址；没有挂载 dmg/替换 .app。
- **SPICE**：macOS workflow 目前 `TATOTERM_WITH_SPICE=OFF`，只构建 RDP/VNC；
  需要在后续版本补依赖、打包和实机验证。
- **Gatekeeper 首次启动**：依赖公证；未公证的包用户要右键打开。
- **USB/硬件密钥**：与安全项同一个 libssh agent 限制，见
  ARCHITECTURE 第 19 节。

## 在 macOS 上的手工验收清单

1. `cmake --build` 无警告失败；`macdeployqt` 产物在未装 Qt 的机器上能启动。
2. `codesign -dv --verbose=4 TatoTerm.app` 显示 Developer ID；`spctl -a -vv`
   通过；`stapler validate` 通过。
3. ⌘K 打开命令面板、⇧⌘T 新建本地终端、⌘, 打开设置；菜单栏
   About/Preferences/Quit 角色落在系统应用菜单里。
4. 设置里打开"开机自动启动"，注销再登录：托盘出现、主窗口不弹。
5. 升级窗口在 macOS 上给出 dmg 下载（自动安装尚未支持）。
