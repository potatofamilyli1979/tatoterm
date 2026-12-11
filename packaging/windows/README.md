# Windows 打包

产出两种包：**便携版 zip**（解压即用，不写注册表，除非用户在设置里打开"开机自动启动"；不做在线升级）
和 **Inno Setup 安装器**（快捷方式、卸载项；装了它的客户端能在线升级）。

## 前提

构建目录已经按 `docs/PORTING_WINDOWS.md` 第 8 节配置好（Qt、vcpkg、qtkeychain、
libvncclient、MSYS2 的路径，以及 SPICE/VNC/RDP 开关）。脚本不替你配置——这些依赖
在每台机器上装的位置都不一样。

在一台干净的 Windows（包括虚拟机）上打包前，先逐项确认这些东西都在：

- **Visual Studio 2022 + MSVC（C++ 桌面开发）+ Windows SDK**、CMake、Ninja；
- **Qt 6.11.2 msvc2022_64**（跟 qtkeychain 用的是同一份）；
- **vcpkg**：`libssh:x64-windows`、`openssl:x64-windows`、`freerdp[client]:x64-windows`；
- **qtkeychain**：自己对着上面那份 Qt 编出来（不能用 vcpkg 的 port，见 PORTING_WINDOWS 第 3 节）；
- 开 VNC 时还要 **MSYS2 编译的 libvncclient 0.9.15**，开 SPICE 时还要 **GStreamer**；
- 生成 `setup.exe` 需要 **Inno Setup 6.5+ 或 7**（`winget install JRSoftware.InnoSetup`）。中文语言包
  **不用另外装**：`packaging/windows/languages/ChineseSimplified.isl` 跟着仓库走，脚本直接引用它。

缺哪一项通常在 CMake 配置阶段就会报出来，不用等打包到一半。版本号取自 `CMakeLists.txt`
的 `project(tatoterm VERSION ...)`，目前是 `0.9.1`，产物名会自动带上它。

**发布包必须带发布公钥**：配置时加 `-DTATOTERM_RELEASE_PUBKEY=<公钥>`（跟服务器 `.env` 里的
`RELEASE_SIGNING_PUBLIC_KEY` 是同一把，公钥不是秘密；它存在构建目录的 CMakeCache 里，配一次即可）。
没配的构建照样能打包，但装上之后不能程序内升级，`package.ps1` 会给出警告。

## 打包

```powershell
powershell -ExecutionPolicy Bypass -File packaging\windows\package.ps1
```

产出：

- `packaging/windows/stage/TatoTerm-<版本>-windows-x64/`——安装目录，可以直接运行里面的 `tatoterm.exe`
- `packaging/windows/dist/TatoTerm-<版本>-windows-x64.zip`——把上面这个目录打成的 zip

参数：`-BuildDir <构建目录>`（默认 `build-win`）、`-Config`（默认 `RelWithDebInfo`）、
`-CMake <cmake.exe>`（默认 PATH 里的，没有就用 `D:\Qt\Tools\CMake_64`）。

## 包里有什么由谁决定

**只由 `cmake/InstallWindows.cmake` 决定**，脚本本身不拷任何文件（跟 Linux 的
`cmake/Install.cmake` + `build-appimage.sh` 同一个原则）：

- 程序本体、字体许可、app-local 的 MSVC 运行库
- Qt 插件按清单装（不用 windeployqt，原因见那个文件的注释）、`qtbase_zh_CN/zh_TW.qm`
- 开 SPICE 时 12 个 GStreamer 插件（远程音频）
- 其余依赖 DLL 在安装时用 `file(GET_RUNTIME_DEPENDENCIES)` 从 exe 和插件出发现算闭包；
  vcpkg 与 MSYS2 同名的 OpenSSL 取 vcpkg 那份；有解析不到的依赖直接失败

## 注意

- `package.ps1` 必须是 **UTF-8 带 BOM**：Windows PowerShell 5.1 读不带 BOM 的脚本按系统
  代码页（中文系统是 GBK）解码，里面的中文会把引号吃掉，报一串 `Unexpected token`。
  编辑器保存时别把 BOM 去掉。
- 构建会重新链接 `tatoterm.exe`，打包前先退出正在运行的 TatoTerm。
- 包里不带 `.pdb`。需要符号时用构建目录里的 `tatoterm.pdb`（跟同一次构建对应）。

## 安装器

装了 Inno Setup 6.5+/7（`winget install JRSoftware.InnoSetup`）时，`package.ps1` 会用
`tatoterm.iss` 把同一个安装目录做成 `TatoTerm-<版本>-windows-x64-setup.exe`：默认按当前用户安装
（不需要管理员），可选为所有用户安装；开始菜单快捷方式、可选桌面快捷方式、卸载项；覆盖升级前清掉
上一版的 DLL/插件目录；卸载时删掉"开机自动启动"写的注册表值。`AppId` 永远不要改。

安装向导的语言：中文 Windows 上整套界面是中文（`languages\ChineseSimplified.isl`，Inno 6 的
Languages 目录里没有这份，所以放在仓库里），英文系统仍然是英文；系统语言两种都对不上时才会先弹
"选择语言"。`ShowLanguageDialog=auto`，中文是第一条（Inno 回退到第一条）。

### 可选组件：UsbDk

SPICE 的 USB 重定向需要 UsbDk 内核驱动。`thirdparty/UsbDk_1.0.22_x64.msi`（Red Hat 签名，
Apache-2.0）由 `cmake/InstallWindows.cmake` 装到 `usbdk/`，安装器把它做成**默认不勾选**的
「可选组件 · UsbDk」：

- 不勾选：驱动不装，MSI 仍在 `{app}\usbdk\`，以后可以手动双击补装；SPICE 其它功能正常，
  仅 USB 重定向不可用；
- 勾选：安装器用 `ShellExec('runas', msiexec, '/i ... /qn /norestart')` 单独提权静默安装
  （安装器本身默认按当前用户装，没有管理员权限），失败只弹提示、不影响 TatoTerm；
- 卸载 TatoTerm 不会删 UsbDk：它是系统级驱动，别的 SPICE 客户端也可能在用。

详见 `thirdparty/README.md`。

## 在线升级

- 服务端平台 `windows-x86_64`、格式 `exe`（`server/releases`）。
- 只有**用安装器装的**客户端会自动升级（exe 旁有 `unins000.exe`）；便携版和开发构建只提示新版本、
  给浏览器下载地址。
- 流程：下载 → SHA-256 + Ed25519 验签 → 点"退出并安装" → TatoTerm 退出（有活动会话先确认）→
  以 `/SILENT /CLOSEAPPLICATIONS /RELAUNCH=1 /CURRENTUSER|/ALLUSERS` 运行安装器 → 装完重新打开。

## 发布签名（两层，顺序不能反）

1. **Authenticode 代码签名**（给 Windows 看：SmartScreen、UAC 里的发布者名）。需要 CA 签发的代码签名
   证书，私钥按 CA/B 论坛要求放在硬件令牌或云 HSM 里。对 `tatoterm.exe` 和 `setup.exe` 用 `signtool`
   签（带 RFC 3161 时间戳），Inno Setup 可以用 `SignTool` 指令顺带把卸载程序也签了。
2. **Ed25519 发布签名**（给 TatoTerm 客户端看）：`sign-release.py sign --version <版本> <setup.exe>`，
   平台/格式按扩展名推断。**必须在第 1 步之后**：代码签名会改写 exe，先签这一步 sha256 就对不上。

没有 Authenticode 证书时第 2 步照样成立，在线升级也照样校验得住；只是用户手动下载运行安装器时，
SmartScreen 会提示"未知发布者"。

## 还没做

- Authenticode 代码签名（等证书；见上面）
- UsbDk 驱动不随包：SPICE 的 USB 重定向需要用户自己装
