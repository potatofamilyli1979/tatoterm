#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>

// 服务端 /api/releases/check/ 返回的一条可升级版本。字段跟
// server/releases/api.py 的响应一一对应。
struct ReleaseInfo
{
    QString version;
    QString channel; // stable / beta
    QString notes;   // Markdown
    QDateTime publishedAt;
    // 低于服务端设定的"最低支持版本"：不能跳过，只能升级。
    bool mandatory = false;

    QString assetId;
    QString assetUrl; // 走服务端计数的下载地址，302 到真正的文件
    QString platform;
    QString packageFormat; // appimage / deb
    qint64 size = 0;
    QString sha256;
    QString signature; // Ed25519，base64，签的是清单（见 server/releases/signing.py）

    bool isValid() const { return !version.isEmpty(); }
};

Q_DECLARE_METATYPE(ReleaseInfo)
