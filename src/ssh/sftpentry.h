#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>
#include <QVector>

// SFTP 目录里的一项。字段只保留面板真正要显示的那些，不是 sftp_attributes
// 的完整映射——那个结构体里大半字段（uid/gid/flags/acl…）在这个界面上没有
// 展示位置，带过来只会让跨线程传递变重。
struct SftpEntry
{
    QString name;
    bool isDir = false;
    // 符号链接单独标出来：设计稿的文件树里链接要跟普通文件区分显示，而且
    // 双击一个指向目录的链接应该能进去（isDir 对链接本身是 false）。
    bool isLink = false;
    quint64 size = 0;
    QDateTime modified;
    // "rwxr-xr-x" 这种形式，直接显示用。SFTP 通道的身份跟终端里 sudo 出来的
    // 权限是两回事（见 docs/ARCHITECTURE.md 第 9 节），权限位是用户判断
    // "为什么这个操作失败"的主要线索，值得带上。
    QString permissions;
};

Q_DECLARE_METATYPE(SftpEntry)
Q_DECLARE_METATYPE(QVector<SftpEntry>)
