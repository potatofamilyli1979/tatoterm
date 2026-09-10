#include "app/sessionstatusbar.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QToolButton>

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

    m_sidePanelButton = new QToolButton(this);
    m_sidePanelButton->setObjectName(QStringLiteral("SftpToggle"));
    m_sidePanelButton->setText(QStringLiteral("远程文件"));
    m_sidePanelButton->setCheckable(true);
    m_sidePanelButton->setCursor(Qt::PointingHandCursor);
    m_sidePanelButton->setToolTip(QStringLiteral("远程文件管理 (Ctrl+⇧+B)"));
    m_sidePanelButton->hide();
    connect(m_sidePanelButton, &QToolButton::toggled, this, &SessionStatusBar::sidePanelToggled);
    layout->addWidget(m_sidePanelButton);

    m_captureHint = new QLabel(this);
    m_captureHint->setObjectName(QStringLiteral("StatusPrimary"));
    m_captureHint->hide();
    layout->addWidget(m_captureHint);

    layout->addStretch(1);

    m_extraLabel = new QLabel(this);
    m_extraLabel->hide();
    layout->addWidget(m_extraLabel);

    m_infoLabel = new QLabel(this);
    layout->addWidget(m_infoLabel);

    hide();
}

void SessionStatusBar::clear()
{
    m_captureHint->hide();
    m_sidePanelButton->hide();
    m_extraLabel->hide();
    m_extraLabel->clear();
    m_infoLabel->clear();
    hide();
}

void SessionStatusBar::setSessionInfo(const QString &protocolCode, const QString &target, ConnectionState state)
{
    show();
    m_infoLabel->setText(QStringLiteral("%1 · %2 · %3")
                              .arg(protocolCode.toUpper(), target, connectionStateLabel(state)));
}

void SessionStatusBar::setSidePanelToggle(bool available, bool checked)
{
    m_sidePanelButton->setVisible(available);
    // 切 tab 时是在"同步显示"，不是用户在点它——静默改勾选状态，别把
    // toggled 发回去反过来去改会话(那会变成切一次 tab 就把面板开关一次)。
    QSignalBlocker blocker(m_sidePanelButton);
    m_sidePanelButton->setChecked(checked);
}

void SessionStatusBar::setExtraStatus(const QString &text)
{
    m_extraLabel->setText(text);
    m_extraLabel->setVisible(!text.isEmpty());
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
