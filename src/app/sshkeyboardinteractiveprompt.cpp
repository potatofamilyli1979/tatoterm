#include "app/sshkeyboardinteractiveprompt.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace sshprompt
{
bool promptKeyboardInteractive(QWidget *parent, const QString &name, const QString &instruction,
                               const QStringList &prompts, const QVector<int> &echoFlags,
                               QStringList *answers)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("SSH 验证"));
    dialog.setModal(true);
    auto *layout = new QVBoxLayout(&dialog);

    if (!name.isEmpty()) {
        auto *nameLabel = new QLabel(name, &dialog);
        nameLabel->setWordWrap(true);
        layout->addWidget(nameLabel);
    }
    if (!instruction.isEmpty()) {
        auto *instructionLabel = new QLabel(instruction, &dialog);
        instructionLabel->setWordWrap(true);
        layout->addWidget(instructionLabel);
    }

    auto *form = new QFormLayout();
    QVector<QLineEdit *> edits;
    for (int i = 0; i < prompts.size(); ++i) {
        auto *edit = new QLineEdit(&dialog);
        const bool echo = i < echoFlags.size() && echoFlags.at(i) != 0;
        if (!echo)
            edit->setEchoMode(QLineEdit::Password);
        const QString label = prompts.at(i).isEmpty() ? QObject::tr("验证码") : prompts.at(i);
        edit->setAccessibleName(label);
        form->addRow(label, edit);
        edits.append(edit);
    }
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (!edits.isEmpty())
        edits.first()->setFocus();

    if (dialog.exec() != QDialog::Accepted)
        return false;
    QStringList result;
    result.reserve(edits.size());
    for (QLineEdit *edit : edits)
        result.append(edit->text());
    if (answers != nullptr)
        *answers = result;
    return true;
}
} // namespace sshprompt
