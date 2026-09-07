#include "app/closesessionsdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

#include "style/theme.h"

CloseSessionsDialog::CloseSessionsDialog(const QVector<Item> &items, QWidget *parent) : FramelessDialog(parent)
{
    setWindowTitle(QStringLiteral("关闭窗口"));
    setFixedWidth(420);

    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace3());
    layout->setSpacing(theme::kSpace3());

    auto *hint = new QLabel(
        QStringLiteral("以下连接仍处于活动状态。勾选的会在关闭窗口时断开；取消勾选的 SSH/本地终端会"
                       "保留在后台继续运行(远程桌面协议必须断开，不能保留)。"),
        this);
    hint->setWordWrap(true);
    theme::styleDynamic(hint, [hint]() {
        hint->setStyleSheet(QStringLiteral("font-size: 13px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    layout->addWidget(hint);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setMaximumHeight(260);
    auto *listHost = new QWidget(scrollArea);
    auto *listLayout = new QVBoxLayout(listHost);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->setSpacing(theme::kSpace2());

    for (const Item &item : items) {
        auto *row = new QWidget(listHost);
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(theme::kSpace2());

        auto *checkBox = new QCheckBox(row);
        checkBox->setChecked(true); // 默认全部勾选=断开，跟"点了关闭窗口"这个动作的默认意图一致
        if (!item.canKeepInBackground) {
            // 远程桌面协议必须断开，不给"保留后台"这个选项——见类头注释。
            checkBox->setEnabled(false);
        }
        m_checkboxes << checkBox;
        rowLayout->addWidget(checkBox);

        const QString labelText = item.canKeepInBackground
                                       ? QStringLiteral("[%1] %2").arg(item.protocolCode.toUpper(), item.title)
                                       : QStringLiteral("[%1] %2 (远程桌面，必须断开)")
                                             .arg(item.protocolCode.toUpper(), item.title);
        auto *label = new QLabel(labelText, row);
        const bool keepable = item.canKeepInBackground;
        theme::styleDynamic(label, [label, keepable]() {
            label->setStyleSheet(QStringLiteral("font-size: 13px; color: %1;")
                                      .arg(theme::cssRgba(theme::textAlpha(keepable ? 100 : 55))));
        });
        rowLayout->addWidget(label, 1);

        listLayout->addWidget(row);
    }
    listLayout->addStretch(1);
    scrollArea->setWidget(listHost);
    layout->addWidget(scrollArea);

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto *closeButton = buttonBox->addButton(QStringLiteral("关闭窗口"), QDialogButtonBox::AcceptRole);
    theme::styleButton(closeButton, theme::ButtonVariant::Primary);
    if (auto *cancelButton = buttonBox->button(QDialogButtonBox::Cancel))
        theme::styleButton(cancelButton, theme::ButtonVariant::Secondary);
    connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttonBox);
}

QVector<bool> CloseSessionsDialog::disconnectFlags() const
{
    QVector<bool> flags;
    flags.reserve(m_checkboxes.size());
    for (QCheckBox *checkBox : m_checkboxes)
        flags << checkBox->isChecked();
    return flags;
}
