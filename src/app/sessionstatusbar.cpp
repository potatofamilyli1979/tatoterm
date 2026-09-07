#include "app/sessionstatusbar.h"

#include <QHBoxLayout>
#include <QLabel>

#include "style/theme.h"

SessionStatusBar::SessionStatusBar(QWidget *parent) : QWidget(parent)
{
    setFixedHeight(theme::kStatusBarHeight);
    setAttribute(Qt::WA_StyledBackground, true);
    // 背景/边框/字体交给 assets/qss/tatoterm-light.qss 的 #StatusBar 规则
    // (跟 HostListView 底部那条状态条共用同一个 objectName，同一套视觉
    // 语言)；m_captureHint 用 #StatusPrimary 拿强调色，m_infoLabel 不设
    // 专门的 objectName，直接继承 #StatusBar 的默认字体/颜色。
    setObjectName(QStringLiteral("StatusBar"));

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    layout->setSpacing(theme::kSpace2());

    m_captureHint = new QLabel(this);
    m_captureHint->setObjectName(QStringLiteral("StatusPrimary"));
    m_captureHint->hide();
    layout->addWidget(m_captureHint);

    layout->addStretch(1);

    m_infoLabel = new QLabel(this);
    layout->addWidget(m_infoLabel);

    hide();
}

void SessionStatusBar::clear()
{
    m_captureHint->hide();
    m_infoLabel->clear();
    hide();
}

void SessionStatusBar::setSessionInfo(const QString &protocolCode, const QString &target, ConnectionState state)
{
    show();
    m_infoLabel->setText(QStringLiteral("%1 · %2 · %3")
                              .arg(protocolCode.toUpper(), target, connectionStateLabel(state)));
}

void SessionStatusBar::setCaptureHintVisible(bool visible, bool supportsCtrlAltDelete)
{
    if (visible) {
        m_captureHint->setText(supportsCtrlAltDelete
                                    ? QStringLiteral("已抓取 · Ctrl+Alt+Enter 释放 · Ctrl+Alt+End 发送 Ctrl+Alt+Del")
                                    : QStringLiteral("已抓取 · Ctrl+Alt+Enter 释放"));
    }
    m_captureHint->setVisible(visible);
}
