#include "app/settingsswitch.h"

#include <QPainter>

#include "style/theme.h"

namespace
{
constexpr int kTrackWidth = 32;
constexpr int kTrackHeight = 18;
constexpr int kKnobSize = 14;
constexpr int kInset = 2;
} // namespace

SettingsSwitch::SettingsSwitch(QWidget *parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFixedSize(sizeHint());
}

QSize SettingsSwitch::sizeHint() const
{
    return QSize(kTrackWidth, kTrackHeight);
}

void SettingsSwitch::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, false);

    const QRect track(0, 0, kTrackWidth, kTrackHeight);
    painter.fillRect(track, isChecked() ? theme::accent() : theme::neutral300());

    const int knobY = (kTrackHeight - kKnobSize) / 2;
    const int knobX = isChecked() ? kTrackWidth - kInset - kKnobSize : kInset;
    painter.fillRect(QRect(knobX, knobY, kKnobSize, kKnobSize), theme::bg());
}
