#include "app/sessionlayout.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

QByteArray SessionLayout::toJson() const
{
    QJsonArray array;
    for (const SessionLayoutEntry &entry : tabs) {
        QJsonObject object;
        object.insert(QStringLiteral("profile"), QString::number(entry.profileId));
        object.insert(QStringLiteral("side"), entry.sidePanel);
        array.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("tabs"), array);
    root.insert(QStringLiteral("active"), activeIndex);
    root.insert(QStringLiteral("geometry"), QString::fromLatin1(geometry.toBase64()));
    root.insert(QStringLiteral("maximized"), maximized);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

SessionLayout SessionLayout::fromJson(const QByteArray &json, bool *ok)
{
    SessionLayout layout;
    const QJsonDocument document = QJsonDocument::fromJson(json);
    if (!document.isObject()) {
        if (ok)
            *ok = false;
        return layout;
    }
    const QJsonObject root = document.object();
    for (const QJsonValue &value : root.value(QStringLiteral("tabs")).toArray()) {
        const QJsonObject object = value.toObject();
        SessionLayoutEntry entry;
        entry.profileId = object.value(QStringLiteral("profile")).toString().toLongLong();
        entry.sidePanel = object.value(QStringLiteral("side")).toBool();
        layout.tabs.append(entry);
    }
    layout.activeIndex = root.value(QStringLiteral("active")).toInt(-1);
    layout.geometry = QByteArray::fromBase64(root.value(QStringLiteral("geometry")).toString().toLatin1());
    layout.maximized = root.value(QStringLiteral("maximized")).toBool();
    if (ok)
        *ok = true;
    return layout;
}
