#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QString>

// 一台 SSH 目标主机的「事实」——连上之后通过一条独立的 exec 通道探测一次，
// 结果缓存在本地 SQLite（见 core/profilestore.h 的 host_facts 表）。
//
// **只读、不需要 sudo**：探测脚本只读 /etc/os-release、/proc、uname，不写
// 任何东西，也不需要提权。探测失败（exec 被禁用、服务器是 sftp-only 账号、
// 网络中途断掉）不算连接失败，只是列表上没有发行版图标、详情面板没有「系统」
// 一节，连接本身照常可用。
//
// 这份结构同时也是后面「套件部署」的 facts 底座：部署计划要靠 family/
// packageManager/init 决定用 apt 还是 dnf、用 systemctl 还是别的。所以这里
// 除了展示用的字段，顺手把部署要用的几个也一起采了——多采几个字段的代价
// 基本为零，分开采第二次才是浪费。
struct HostFacts
{
    QString osId;        // /etc/os-release 的 ID（"ubuntu" / "rocky" / "openEuler"）
    QString osName;      // NAME（"Debian GNU/Linux"）
    QString prettyName;  // PRETTY_NAME（"Ubuntu 24.04.1 LTS"，展示首选）
    QString version;     // VERSION_ID（"24.04"）
    QString codename;    // VERSION_CODENAME（"noble"）
    QString family;      // debian / rhel / suse / arch / alpine / other，见 hostFamilyForOsId()
    QString sysName;     // uname -s（"Linux" / "FreeBSD"）
    QString kernel;      // uname -r
    QString arch;        // uname -m（"x86_64" / "aarch64"）
    QString init;        // /proc/1/comm（"systemd" / "init" / 容器里的应用名）
    QString packageManager; // apt-get / dnf / yum / zypper / apk / pacman（探测到的第一个）
    bool hasSudo = false;   // 只是"装没装 sudo"，不代表当前用户有权限——那要 sudo -n 才知道
    bool isContainer = false;
    qint64 detectedAt = 0; // epoch 秒

    // 至少拿到了内核版本才算数——os-release 缺失（非 Linux、极简容器）时
    // 前六个字段会全空，但 uname 一般还在。
    bool isValid() const { return !osId.isEmpty() || !kernel.isEmpty(); }

    // "Ubuntu 24.04.1 LTS" 这种一行展示串，按 pretty → name+version → sysName 退化。
    QString displayName() const;
};

// 解析探测脚本的 TT_KEY=value 输出。纯函数，方便单元测试
// （tools/unit-tests/host_facts.cpp）——探测脚本的输出格式是这里唯一的输入契约。
HostFacts hostFactsFromProbe(const QByteArray &output);

// os-release 的 ID 归一到包管理/服务管理意义上的"家族"。部署引擎按家族选
// 适配器，不按 ID 选——否则每加一个衍生发行版就要加一个分支。
QString hostFamilyForOsId(const QString &osId);

Q_DECLARE_METATYPE(HostFacts)
