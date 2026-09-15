# Windows 打包

目前产出**便携版 zip**：解压即用，不写注册表（除非用户在设置里打开"开机自动启动"）。
安装器（开始菜单快捷方式、卸载项）还没做，见文末。

## 前提

构建目录已经按 `docs/PORTING_WINDOWS.md` 第 8 节配置好（Qt、vcpkg、qtkeychain、
libvncclient、MSYS2 的路径，以及 SPICE/VNC/RDP 开关）。脚本不替你配置——这些依赖
在每台机器上装的位置都不一样。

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

## 还没做

- 安装器（计划用 Inno Setup：开始菜单/桌面快捷方式、卸载项、升级时覆盖安装）
- 代码签名（没有证书时 SmartScreen 会提示"未知发布者"）
- 在线升级：服务端 `server/releases` 目前只有 `linux-x86_64` 平台
- UsbDk 驱动不随包：SPICE 的 USB 重定向需要用户自己装
