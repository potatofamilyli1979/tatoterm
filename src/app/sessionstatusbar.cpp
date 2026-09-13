#include "app/sessionstatusbar.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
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
    m_sidePanelButton->setText(tr("远程文件"));
    m_sidePanelButton->setCheckable(true);
    m_sidePanelButton->setCursor(Qt::PointingHandCursor);
    m_sidePanelButton->setToolTip(tr("远程文件管理 (Ctrl+⇧+B)"));
    m_sidePanelButton->hide();
    connect(m_sidePanelButton, &QToolButton::toggled, this, &SessionStatusBar::sidePanelToggled);
    layout->addWidget(m_sidePanelButton);

    m_captureHint = new QLabel(this);
    m_captureHint->setObjectName(QStringLiteral("StatusPrimary"));
    m_captureHint->hide();
    layout->addWidget(m_captureHint);

    layout->addStretch(1);

    // 传输进度就地显示在状态栏，见 core/sessionview.h 里 transferText() 的
    // 注释。文字 + 细进度条 + 取消，三件一起显隐。
    m_transferLabel = new QLabel(this);
    m_transferLabel->hide();
    layout->addWidget(m_transferLabel);
    m_transferBar = new QProgressBar(this);
    m_transferBar->setObjectName(QStringLiteral("TransferProgress"));
    m_transferBar->setRange(0, 100);
    m_transferBar->setTextVisible(false);
    m_transferBar->hide();
    layout->addWidget(m_transferBar);
    m_transferCancel = new QToolButton(this);
    m_transferCancel->setObjectName(QStringLiteral("SftpToggle"));
    m_transferCancel->setText(tr("取消"));
    m_transferCancel->setCursor(Qt::PointingHandCursor);
    m_transferCancel->hide();
    connect(m_transferCancel, &QToolButton::clicked, this, &SessionStatusBar::transferCancelRequested);
    layout->addWidget(m_transferCancel);

    m_extraLabel = new QLabel(this);
    m_extraLabel->hide();
    layout->addWidget(m_extraLabel);

    // 协助标记放在"附加信息"与"协议/目标"之间，靠强调色突出。选这个位置是
    // 因为它属于"当前这个会话正在发生什么"，跟右边的协议/目标是同一类信息，
    // 而左边那半边是侧面板/抓取/传输这些操作入口。
    m_assistLabel = new QLabel(this);
    m_assistLabel->setObjectName(QStringLiteral("StatusPrimary"));
    m_assistLabel->hide();
    layout->addWidget(m_assistLabel);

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
    // 协助标记也一起清：切到连接 tab 之后状态栏整条隐藏，留着文字下次显示时
    // 会闪一下上一个会话的旧内容。
    m_assistLabel->hide();
    m_assistLabel->clear();
    setTransfer(QString(), -1);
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

void SessionStatusBar::setAssistStatus(const QString &text)
{
    m_assistLabel->setText(text);
    m_assistLabel->setVisible(!text.isEmpty());
}

void SessionStatusBar::setTransfer(const QString &text, int percent)
{
    const bool active = percent >= 0;
    m_transferLabel->setText(text);
    m_transferLabel->setVisible(active);
    m_transferBar->setValue(qBound(0, percent, 100));
    m_transferBar->setVisible(active);
    m_transferCancel->setVisible(active);
}

void SessionStatusBar::setCaptureHintVisible(bool visible, bool supportsCtrlAltDelete)
{
    if (visible) {
        m_captureHint->setText(supportsCtrlAltDelete
                                    ? tr("已抓取 · Ctrl+Alt+Enter 释放 · Ctrl+Alt+End 发送 Ctrl+Alt+Del")
                                    : tr("已抓取 · Ctrl+Alt+Enter 释放"));
    }
    m_captureHint->setVisible(visible);
}
