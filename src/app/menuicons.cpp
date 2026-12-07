#include "app/menuicons.h"

#include <QAction>
#include <QColor>
#include <QIcon>
#include <QMenu>
#include <QPainter>
#include <QPixmap>

#include "style/theme.h"

namespace menuicons
{
namespace
{
QPixmap tintedPixmap(const QString &resourcePath, int logicalSize, int dpr, const QColor &color)
{
    QPixmap pixmap = QIcon(resourcePath).pixmap(QSize(logicalSize, logicalSize), dpr);
    if (pixmap.isNull())
        return {};
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}
} // namespace

QIcon icon(const QString &resourcePath, int logicalSize)
{
    const QColor normal = theme::highContrast() ? QColor(0xff, 0xff, 0xff) : theme::textAlpha(75);
    const QColor selected = theme::highContrast() ? QColor(0x00, 0x00, 0x00) : QColor(0xf2, 0xf2, 0xf3);
    QIcon result;
    for (int dpr = 1; dpr <= 3; ++dpr) {
        const QPixmap normalPixmap = tintedPixmap(resourcePath, logicalSize, dpr, normal);
        const QPixmap selectedPixmap = tintedPixmap(resourcePath, logicalSize, dpr, selected);
        if (!normalPixmap.isNull()) {
            result.addPixmap(normalPixmap, QIcon::Normal);
            result.addPixmap(selectedPixmap, QIcon::Selected);
            result.addPixmap(selectedPixmap, QIcon::Active);
        }
    }
    return result;
}

void setActionIcon(QAction *action, const QString &resourcePath, int logicalSize)
{
    if (action != nullptr)
        action->setIcon(icon(resourcePath, logicalSize));
}

void setMenuIcon(QMenu *menu, const QString &resourcePath, int logicalSize)
{
    if (menu != nullptr)
        menu->setIcon(icon(resourcePath, logicalSize));
}
} // namespace menuicons
