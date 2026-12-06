#include "app/snippetprompt.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

#include <QCoreApplication>

#include "app/framelessdialog.h"
#include "style/theme.h"

namespace
{
class SnippetPromptDialog : public FramelessDialog
{
public:
    SnippetPromptDialog(const Snippet &snippet, const QStringList &variables,
                        const QHash<QString, QString> &defaults, QWidget *parent)
        : FramelessDialog(parent)
    {
        setWindowTitle(QCoreApplication::translate("SnippetPrompt", "填写片段参数 · %1").arg(snippet.name));
        setFixedWidth(460);

        auto *layout = bodyLayout();
        layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace4());
        layout->setSpacing(theme::kSpace3());

        auto *hint = new QLabel(QCoreApplication::translate("SnippetPrompt", "插入到终端输入行，不会自动执行。"), this);
        hint->setWordWrap(true);
        theme::styleDynamic(hint, [hint]() {
            hint->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;")
                                    .arg(theme::cssRgba(theme::textAlpha(60))));
        });
        layout->addWidget(hint);

        auto *form = new QGridLayout;
        form->setHorizontalSpacing(theme::kSpace3());
        form->setVerticalSpacing(theme::kSpace2());
        int row = 0;
        for (const QString &variable : variables) {
            form->addWidget(new QLabel(variable, this), row, 0);
            auto *edit = new QLineEdit(defaults.value(variable), this);
            edit->setFont(theme::monoFont(10));
            form->addWidget(edit, row, 1);
            m_edits.insert(variable, edit);
            ++row;
        }
        layout->addLayout(form);

        auto *buttons = new QHBoxLayout;
        buttons->addStretch(1);
        auto *cancel = new QPushButton(QCoreApplication::translate("SnippetPrompt", "取消"), this);
        theme::styleButton(cancel, theme::ButtonVariant::Ghost);
        buttons->addWidget(cancel);
        auto *insert = new QPushButton(QCoreApplication::translate("SnippetPrompt", "插入"), this);
        theme::styleButton(insert, theme::ButtonVariant::Primary);
        buttons->addWidget(insert);
        layout->addLayout(buttons);

        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(insert, &QPushButton::clicked, this, &QDialog::accept);
        if (!variables.isEmpty())
            m_edits.value(variables.first())->setFocus();
    }

    QHash<QString, QString> values() const
    {
        QHash<QString, QString> out;
        for (auto it = m_edits.constBegin(); it != m_edits.constEnd(); ++it)
            out.insert(it.key(), it.value()->text());
        return out;
    }

private:
    QHash<QString, QLineEdit *> m_edits;
};
} // namespace

bool promptSnippetValues(const Snippet &snippet, QWidget *parent, QHash<QString, QString> *values)
{
    const QStringList variables = snippetVariables(snippet.command);
    if (variables.isEmpty()) {
        if (values != nullptr)
            values->clear();
        return true;
    }
    SnippetPromptDialog dialog(snippet, variables, snippetDefaults(snippet.command), parent);
    if (dialog.exec() != QDialog::Accepted)
        return false;
    if (values != nullptr)
        *values = dialog.values();
    return true;
}
