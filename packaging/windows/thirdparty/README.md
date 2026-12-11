# Windows 安装器附带的可选组件

这里放**不打进 TatoTerm 进程、只由安装器按需调用**的第三方安装包。

## UsbDk_1.0.22_x64.msi

- 来源：<https://github.com/redhat/UsbDk/releases/tag/v1.0.22>（`UsbDk_1.0.22_x64.msi`）；
- 许可证：Apache License 2.0（见上游仓库 `LICENSE`）；
- 发布者签名：Authenticode 有效，签名者 `CN="Red Hat, Inc."`；
- sha256：`91f6f695e1e13c656024e6d3b55620bf08d8835ef05ee0496935ba6bb62466a5`；
- 用途：SPICE 的 **USB 重定向**需要 UsbDk 内核驱动（spice-gtk 启动时查 `UsbDk` 服务，查不到会打印
  `GSpice-WARNING: UsbDk driver is not installed`，其余功能不受影响）。

安装器（`tatoterm.iss`）把它作为**可选组件**提供，默认不勾选；勾选后由 `msiexec /i ... /qn /norestart`
静默安装，需要管理员权限（会单独弹 UAC）。

**装与不装的差别**：不装时 SPICE 画面、键鼠、剪贴板、目录映射都正常，只有「USB 重定向」不可用；
装了之后仍然需要远端/虚拟机侧把 USB 设备挂给客户机才能看到设备。

升级或卸载 TatoTerm **不会**自动卸载 UsbDk：它是系统级驱动，别的 SPICE 客户端（virt-viewer、
其他云桌面）也可能在用。要卸载请用「应用和功能」里的 *UsbDk Runtime Library*。
