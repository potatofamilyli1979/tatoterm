// 主机指纹强提示（P2 安全）：Changed 默认拒绝、必须勾选"已核对"才能继续；
// 更新 known_hosts 还要单独勾选；Unknown 首次连接默认记住。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/host_key_dialog.cpp /tmp/host_key_dialog
//   QT_QPA_PLATFORM=offscreen /tmp/host_key_dialog
#include <QApplication>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <cstdio>

#include "app/hostkeydialog.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    if (!ok)
        ++g_failures;
}

QString allLabelText(const QWidget &widget)
{
    QString text;
    for (const QLabel *label : widget.findChildren<QLabel *>())
        text += label->text() + QLatin1Char('\n');
    return text;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    // ── 指纹变化：默认拒绝，必须确认 ──
    {
        HostKeyDialog dialog(SshWorker::HostKeyStatus::Changed, QStringLiteral("example.com"), 22,
                             QStringLiteral("SHA256:newnewnew"), QStringLiteral("SHA256:oldoldold"));
        dialog.show();
        QApplication::processEvents();
        auto *ack = dialog.findChild<QCheckBox *>(QStringLiteral("HostKeyAck"));
        auto *remember = dialog.findChild<QCheckBox *>(QStringLiteral("HostKeyRemember"));
        auto *keep = dialog.findChild<QPushButton *>(QStringLiteral("HostKeyContinue"));
        auto *reject = dialog.findChild<QPushButton *>(QStringLiteral("HostKeyReject"));
        check(ack != nullptr && remember != nullptr && keep != nullptr && reject != nullptr,
              QStringLiteral("变化对话框控件齐全"));
        check(keep != nullptr && !keep->isEnabled(), QStringLiteral("未确认前「仍然继续」不可用"));
        check(remember != nullptr && !remember->isChecked(),
              QStringLiteral("变化场景默认不改写 known_hosts"));
        check(allLabelText(dialog).contains(QStringLiteral("SHA256:oldoldold"))
                  && allLabelText(dialog).contains(QStringLiteral("SHA256:newnewnew")),
              QStringLiteral("旧/新指纹并列展示"));

        if (ack != nullptr)
            ack->setChecked(true);
        QApplication::processEvents();
        check(keep != nullptr && keep->isEnabled(), QStringLiteral("勾选核对后可以继续"));
        if (remember != nullptr)
            remember->setChecked(true);
        if (keep != nullptr)
            keep->click();
        QApplication::processEvents();
        check(dialog.result() == QDialog::Accepted && dialog.accepted(),
              QStringLiteral("确认后 accepted=true"));
        check(dialog.remember(), QStringLiteral("勾选更新后 remember=true"));
    }

    // ── 指纹变化：拒绝 ──
    {
        HostKeyDialog dialog(SshWorker::HostKeyStatus::Changed, QStringLiteral("example.com"), 22,
                             QStringLiteral("SHA256:new"), QStringLiteral("SHA256:old"));
        dialog.show();
        QApplication::processEvents();
        if (auto *reject = dialog.findChild<QPushButton *>(QStringLiteral("HostKeyReject")))
            reject->click();
        QApplication::processEvents();
        check(dialog.result() == QDialog::Rejected && !dialog.accepted(),
              QStringLiteral("拒绝后 accepted=false"));
    }

    // ── 换密钥类型同变化处理 ──
    {
        HostKeyDialog dialog(SshWorker::HostKeyStatus::Other, QStringLiteral("example.com"), 2222,
                             QStringLiteral("SHA256:new"), QString());
        dialog.show();
        QApplication::processEvents();
        check(dialog.findChild<QPushButton *>(QStringLiteral("HostKeyContinue")) != nullptr
                  && !dialog.findChild<QPushButton *>(QStringLiteral("HostKeyContinue"))->isEnabled(),
              QStringLiteral("Other 也默认拒绝"));
    }

    // ── 首次连接：默认可以继续并记住 ──
    {
        HostKeyDialog dialog(SshWorker::HostKeyStatus::Unknown, QStringLiteral("example.com"), 22,
                             QStringLiteral("SHA256:first"), QString());
        dialog.show();
        QApplication::processEvents();
        auto *keep = dialog.findChild<QPushButton *>(QStringLiteral("HostKeyContinue"));
        auto *remember = dialog.findChild<QCheckBox *>(QStringLiteral("HostKeyRemember"));
        check(keep != nullptr && keep->isEnabled(), QStringLiteral("首次连接默认可以继续"));
        check(remember != nullptr && remember->isChecked(), QStringLiteral("首次连接默认记住"));
        if (keep != nullptr)
            keep->click();
        QApplication::processEvents();
        check(dialog.result() == QDialog::Accepted && dialog.remember(),
              QStringLiteral("首次连接 accepted + remember"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
