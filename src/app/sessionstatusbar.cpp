#include "app/sessionstatusbar.h"

#include <QEvent>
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
    setAccessibleName(tr("会话状态栏"));

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(theme::kSpace3(), 0, theme::kSpace3(), 0);
    layout->setSpacing(theme::kSpace2());

    m_sidePanelButton = new QToolButton(this);
    m_sidePanelButton->setAccessibleName(tr("侧面板"));
    m_sidePanelButton->setObjectName(QStringLiteral("SftpToggle"));
    m_sidePanelButton->setText(tr("远程文件"));
    m_sidePanelButton->setCheckable(true);
    m_sidePanelButton->setCursor(Qt::PointingHandCursor);
    m_sidePanelButton->setToolTip(tr("远程文件管理 (Ctrl+⇧+B)"));
    m_sidePanelButton->hide();
    connect(m_sidePanelButton, &QToolButton::toggled, this, &SessionStatusBar::sidePanelToggled);
    layout->addWidget(m_sidePanelButton);

    // 端口转发入口，紧挨着"远程文件"——两者都是"这条 SSH 连接上的会话级
    // 面板"，位置放一起。复用同一个 objectName，QSS 不用再加一条规则。
    // AI 助手跟「远程文件」共用右侧抽屉，按钮也挨着放；勾选状态由
    // SessionWindow 按"抽屉当前在哪一页"同步。
    m_aiButton = new QToolButton(this);
    m_aiButton->setObjectName(QStringLiteral("SftpToggle"));
    m_aiButton->setText(tr("AI"));
    m_aiButton->setAccessibleName(tr("AI 助手"));
    m_aiButton->setAccessibleDescription(tr("打开右侧 AI 助手面板"));
    m_aiButton->setCheckable(true);
    m_aiButton->setCursor(Qt::PointingHandCursor);
    m_aiButton->setToolTip(tr("AI 助手（与远程文件共用右侧面板）"));
    m_aiButton->hide();
    connect(m_aiButton, &QToolButton::toggled, this, &SessionStatusBar::assistantToggled);
    layout->addWidget(m_aiButton);

    m_tunnelButton = new QToolButton(this);
    m_tunnelButton->setObjectName(QStringLiteral("SftpToggle"));
    m_tunnelButton->setText(tr("隧道"));
    m_tunnelButton->setAccessibleName(tr("端口转发"));
    m_tunnelButton->setAccessibleDescription(tr("打开本地、远程或动态端口转发"));
    m_tunnelButton->setCursor(Qt::PointingHandCursor);
    m_tunnelButton->setToolTip(tr("端口转发（本地 / 远程 / 动态 SOCKS）"));
    m_tunnelButton->hide();
    connect(m_tunnelButton, &QToolButton::clicked, this, &SessionStatusBar::tunnelsRequested);
    layout->addWidget(m_tunnelButton);

    m_recordButton = new QToolButton(this);
    m_recordButton->setObjectName(QStringLiteral("SftpToggle"));
    m_recordButton->setText(tr("录制"));
    m_recordButton->setAccessibleName(tr("会话录制"));
    m_recordButton->setCursor(Qt::PointingHandCursor);
    m_recordButton->setToolTip(tr("录制终端输出（asciinema .cast）"));
    m_recordButton->hide();
    connect(m_recordButton, &QToolButton::clicked, this, &SessionStatusBar::recordingRequested);
    layout->addWidget(m_recordButton);

    // 命令失败提示。shell 集成（OSC 133）报上来才出现，点一下打开 AI 面板。
    m_commandFailButton = new QToolButton(this);
    m_commandFailButton->setCursor(Qt::PointingHandCursor);
    m_commandFailButton->setToolTip(tr("上一条命令非零退出——让 AI 看看最近的输出"));
    m_commandFailButton->setAccessibleName(tr("命令失败，询问 AI"));
    theme::styleDynamic(m_commandFailButton, [this]() {
        m_commandFailButton->setStyleSheet(
            QStringLiteral("QToolButton { border: none; background: transparent; color: #c0392b; font-size: 12px; }"
                           "QToolButton:hover { text-decoration: underline; }"));
    });
    m_commandFailButton->hide();
    connect(m_commandFailButton, &QToolButton::clicked, this, &SessionStatusBar::commandFailureAiRequested);
    layout->addWidget(m_commandFailButton);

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
    m_transferCancel->setAccessibleName(tr("取消文件传输"));
    m_transferCancel->setCursor(Qt::PointingHandCursor);
    m_transferCancel->hide();
    connect(m_transferCancel, &QToolButton::clicked, this, &SessionStatusBar::transferCancelRequested);
    layout->addWidget(m_transferCancel);

    // 监控摘要在传输/附加信息之前，属于"这个会话现在什么样"的信息。
    m_monitorLabel = new QLabel(this);
    m_monitorLabel->hide();
    theme::styleDynamic(m_monitorLabel, [this]() {
        m_monitorLabel->setStyleSheet(QStringLiteral("font: 11px 'IBM Plex Mono'; color: %1;")
                                          .arg(theme::cssRgba(theme::textAlpha(70))));
    });
    // 监控摘要本身是个 QLabel，点它打开监控面板（历史曲线/挂载点/Top 进程）。
    // QLabel 没有 clicked 信号，用事件过滤器接一下，不为了可点就换控件。
    m_monitorLabel->setAccessibleName(tr("会话监控"));
    m_monitorLabel->setAccessibleDescription(tr("点击查看监控曲线、挂载点和 Top 进程"));
    m_monitorLabel->setCursor(Qt::PointingHandCursor);
    m_monitorLabel->setToolTip(tr("点击查看监控曲线、挂载点和 Top 进程"));
    m_monitorLabel->installEventFilter(this);
    layout->addWidget(m_monitorLabel);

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

    // 监控摘要和右边"协议·目标·状态"之间留一段空，否则两段文字会连成
    // 一句（"↓ 3.4 kB/秒 SSH · …"）。
    layout->addSpacing(theme::kSpace4());

    m_infoLabel = new QLabel(this);
    layout->addWidget(m_infoLabel);

    hide();
}

void SessionStatusBar::clear()
{
    m_captureHint->hide();
    m_sidePanelButton->hide();
    m_aiButton->hide();
    m_tunnelButton->hide();
    m_commandFailButton->hide();
    m_extraLabel->hide();
    m_extraLabel->clear();
    m_monitorLabel->hide();
    m_monitorLabel->clear();
    if (m_recordButton != nullptr)
        m_recordButton->hide();
    // 协助标记也一起清：切到连接 tab 之后状态栏整条隐藏，留着文字下次显示时
    // 会闪一下上一个会话的旧内容。
    m_assistLabel->hide();
    m_assistLabel->clear();
    setTransfer(QString(), -1);
    m_infoLabel->clear();
    hide();
}

void SessionStatusBar::setSessionActionsEnabled(bool enabled)
{
    m_sidePanelButton->setEnabled(enabled);
    m_aiButton->setEnabled(enabled);
    m_tunnelButton->setEnabled(enabled);
    m_recordButton->setEnabled(enabled);
}

void SessionStatusBar::setSessionInfo(const QString &protocolCode, const QString &target, ConnectionState state)
{
    // 全屏时不能用状态更新把整条状态栏重新露出来；文字照常更新，退出全屏
    // 后由 SessionWindow 决定是否显示。
    if (!m_fullscreen)
        show();
    m_infoLabel->setText(QStringLiteral("%1 · %2 · %3")
                              .arg(protocolCode.toUpper(), target, connectionStateLabel(state)));
}

void SessionStatusBar::setFullscreen(bool fullscreen)
{
    m_fullscreen = fullscreen;
    if (fullscreen)
        hide();
}

void SessionStatusBar::setSidePanelToggle(bool available, bool checked)
{
    m_sidePanelButton->setVisible(available);
    // 切 tab 时是在"同步显示"，不是用户在点它——静默改勾选状态，别把
    // toggled 发回去反过来去改会话(那会变成切一次 tab 就把面板开关一次)。
    QSignalBlocker blocker(m_sidePanelButton);
    m_sidePanelButton->setChecked(checked);
}

void SessionStatusBar::setAssistantToggle(bool available, bool checked)
{
    m_aiButton->setVisible(available);
    QSignalBlocker blocker(m_aiButton);
    m_aiButton->setChecked(checked);
}

void SessionStatusBar::setTunnelButton(bool available, int count)
{
    m_tunnelButton->setVisible(available);
    m_tunnelButton->setText(count > 0 ? tr("隧道 %1").arg(count) : tr("隧道"));
}

void SessionStatusBar::setRecordingButton(bool available, bool recording)
{
    m_recordButton->setVisible(available);
    m_recordButton->setText(recording ? tr("● 录制中") : tr("录制"));
    m_recordButton->setToolTip(recording ? tr("正在录制终端输出，点击停止并保存")
                                        : tr("录制终端输出（asciinema .cast）"));
    m_recordButton->setStyleSheet(recording
                                      ? QStringLiteral("QToolButton { color: #c0392b; font-weight: 600; }")
                                      : QString());
}

void SessionStatusBar::setCommandFailure(int exitCode)
{
    if (exitCode == 0) {
        m_commandFailButton->hide();
        return;
    }
    const QString text = exitCode > 0 ? tr("命令失败 (%1) · 问 AI").arg(exitCode) : tr("命令失败 · 问 AI");
    m_commandFailButton->setText(text);
    m_commandFailButton->show();
}

bool SessionStatusBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_monitorLabel && event->type() == QEvent::MouseButtonRelease) {
        emit monitorRequested();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void SessionStatusBar::setMonitorText(const QString &text)
{
    m_monitorLabel->setText(text);
    m_monitorLabel->setVisible(!text.isEmpty());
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
