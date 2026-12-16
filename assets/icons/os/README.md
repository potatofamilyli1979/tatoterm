# 发行版图标

主机列表名称列前面的 16px 小图标，按 SSH 目标探测到的 `/etc/os-release` 的
`ID` 选一个（映射见 `src/style/osicons.cpp` 的 `slugForOsId()`）。

## 来源与许可

大部分来自 [simple-icons](https://simpleicons.org/)，版本 15，**CC0 1.0**
（公共领域贡献）。因此可以随安装包分发，不需要在关于页加署名；不过图标本身
是各发行版的商标，这里的使用方式是"标出探测到的是哪个系统"（指名性使用），
不改图、不暗示官方背书。

**国产发行版**（银河麒麟、统信 UOS、openEuler、龙蜥 Anolis、OpenCloudOS）
不在 simple-icons 里，`kylin.svg` / `uos.svg` / `openeuler.svg` / `anolis.svg` /
`opencloudos.svg` 是本仓库自绘的线框/字母标记，不是官方 logo，只用于在
16px 列表里区分系统；有官方授权矢量图时可以替换同名 SVG。

取法：

```bash
curl -o assets/icons/os/ubuntu.svg https://cdn.jsdelivr.net/npm/simple-icons@15/icons/ubuntu.svg
```

文件名是 simple-icons 的 slug，**和 os-release 的 ID 不完全一样**：

| os-release ID | 文件 |
|---|---|
| `rocky` | `rockylinux.svg` |
| `alpine` | `alpinelinux.svg` |
| `kali` | `kalilinux.svg` |
| `alinux` / `alios` | `alibabacloud.svg` |
| `rhel` / `redhat` | `redhat.svg` |
| `sles` / `sled` | `suse.svg` |
| `kylin` / `neokylin` / `kylin-desktop` | `kylin.svg`（自绘） |
| `uos` / `uniontech` | `uos.svg`（自绘） |
| `openeuler` / `open-euler` | `openeuler.svg`（自绘） |
| `anolis` / `openanolis` | `anolis.svg`（自绘） |
| `opencloudos` | `opencloudos.svg`（自绘） |

没收录的仍回落到 `linux.svg`（Tux）。要补一个发行版：加 SVG 到本目录、
在 `assets/icons.qrc` 里登记一条、在 `slugForOsId()` 里加一行映射即可，
不用改别的地方。

本地终端的标签页图标不走 SSH 探测，直接用 `QSysInfo::productType()`：Windows
返回 `windows`（对应 `windows.svg`，simple-icons 9 的 CC0 图标），macOS 返回
`macos`（对应 `apple.svg`），Linux 返回发行版 ID。之前 `windows` 没映射，才会
在 Windows 的本地终端标签上画出 Linux 企鹅。

## 为什么是单色

SVG 只当**蒙版**用：`src/style/osicons.cpp` 用 `CompositionMode_SourceIn` 把
不透明像素整体换成 `theme::textAlpha(70)`，跟图标栏那套 `tintedRailIcon()` 是
同一个做法。这样深浅色主题共用一套资源，列表里也不会突然出现一排高饱和的
品牌色。真想要品牌色时，只需要改调用方传进来的 `QColor`，资源不用动。
