#include "app/shortcutcapturedialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "app/shortcutcaptureedit.h"
#include "style/theme.h"

ShortcutCaptureDialog::ShortcutCaptureDialog(const QString &actionLabel, const QKeySequence &current,
                                              QWidget *parent)
    : FramelessDialog(parent)
{
    setWindowTitle(QStringLiteral("编辑快捷键"));
    setFixedWidth(360);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
    layout->setSpacing(theme::kSpace3());

    auto *promptLabel = new QLabel(QStringLiteral("为「%1」按下新的组合键…").arg(actionLabel), this);
    promptLabel->setWordWrap(true);
    layout->addWidget(promptLabel);

    m_captureEdit = new ShortcutCaptureEdit(this);
    m_captureEdit->setObjectName(QStringLiteral("ShortcutCapture"));
    m_captureEdit->setKeySequence(current);
    m_captureEdit->setMinimumHeight(36);
    layout->addWidget(m_captureEdit);

    auto *hint = new QLabel(QStringLiteral("Backspace 清除绑定 · Esc 取消录入"), this);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(QStringLiteral("color: %1; font-family: 'IBM Plex Mono', monospace; font-size: 11px;")
                                 .arg(theme::cssRgba(theme::textAlpha(55))));
    });
    layout->addWidget(hint);

    auto *footer = new QHBoxLayout();
    footer->addStretch(1);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), this);
    theme::styleButton(cancelButton, theme::ButtonVariant::Ghost);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    footer->addWidget(cancelButton);
    layout->addLayout(footer);

    connect(m_captureEdit, &ShortcutCaptureEdit::committed, this, [this](const QKeySequence &seq) {
        m_resultSequence = seq;
        accept();
    });
    connect(m_captureEdit, &ShortcutCaptureEdit::cancelled, this, &QDialog::reject);

    // exec() 进入事件循环之后再抢焦点——构造函数这里 setFocus() 太早，
    // 弹窗还没真的显示、Qt 还没确定好焦点链，实测抢不到。
    QMetaObject::invokeMethod(
        this, [this]() { m_captureEdit->setFocus(); }, Qt::QueuedConnection);
}
