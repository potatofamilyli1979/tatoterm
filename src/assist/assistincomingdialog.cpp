#include "assist/assistincomingdialog.h"

#include <QDialogButtonBox>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "assist/assistapi.h"
#include "core/syncclient.h"
#include "style/theme.h"

namespace
{
QLabel *makeCaption(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(
            QStringLiteral("font-size: 12px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    return label;
}

QLabel *makeBody(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(
            QStringLiteral("font-size: 13px; color: %1;").arg(theme::cssRgba(theme::textAlpha(88))));
    });
    return label;
}

QString describeTargets(const QJsonObject &session)
{
    const QJsonArray labels = session.value(QStringLiteral("target_labels")).toArray();
    QStringList names;
    for (const QJsonValue &value : labels) {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
            names << text;
    }
    if (names.isEmpty())
        return QObject::tr("一个会话（对方没有标注是哪个）");
    return names.join(QStringLiteral("、"));
}
} // namespace

AssistIncomingDialog::AssistIncomingDialog(SyncClient *sync, const QJsonObject &session, QWidget *parent)
    : FramelessDialog(parent), m_sync(sync)
{
    m_api = new AssistApi(sync, this);
    m_sessionId = AssistApi::sessionIdOf(session);
    setWindowTitle(tr("有人请你协助"));
    setFixedWidth(440);
    buildUi(session);
}

void AssistIncomingDialog::buildUi(const QJsonObject &session)
{
    auto *layout = bodyLayout();
    layout->setContentsMargins(theme::kSpace4(), theme::kSpace4(), theme::kSpace4(), theme::kSpace3());
    layout->setSpacing(theme::kSpace3());

    const QString ownerName = session.value(QStringLiteral("owner_nickname")).toString();
    const QString ownerEmail = session.value(QStringLiteral("owner_email")).toString();
    const QString who = ownerName.isEmpty() ? ownerEmail : tr("%1（%2）").arg(ownerName, ownerEmail);
    const bool canOperate =
        session.value(QStringLiteral("requested_scope")).toString() == QStringLiteral("control");

    auto *title = new QLabel(tr("%1 请求你远程协助").arg(who), this);
    theme::styleDynamic(title, [title]() {
        title->setStyleSheet(
            QStringLiteral("font-size: 15px; font-weight: 600; color: %1;")
                .arg(theme::cssRgba(theme::textAlpha(100))));
    });
    title->setWordWrap(true);
    layout->addWidget(title);

    layout->addWidget(makeCaption(tr("想共享"), this));
    layout->addWidget(makeBody(describeTargets(session), this));

    layout->addWidget(makeCaption(tr("你能做什么"), this));
    // 说清楚"看到的是实时画面、敲的键会真的进对方机器"——协助不是看录像，
    // 这一点必须在接受之前讲明白。
    layout->addWidget(
        makeBody(canOperate ? tr("看对方的屏幕，并且**可以操作**（键盘输入会真的进对方机器）。"
                                "同一时刻只有一方能操作，控制权默认在对方手里。")
                            : tr("只能看对方的屏幕，无法输入。"),
                 this));
    layout->addWidget(makeCaption(tr("对方随时可以结束共享，也可以收回操作权限。"), this));

    m_hintLabel = makeBody(QString(), this);
    m_hintLabel->hide();
    layout->addWidget(m_hintLabel);

    auto *buttonBox = new QDialogButtonBox(this);
    m_declineButton = buttonBox->addButton(tr("拒绝"), QDialogButtonBox::RejectRole);
    theme::styleButton(m_declineButton, theme::ButtonVariant::Secondary);
    m_acceptButton = buttonBox->addButton(tr("接受并加入"), QDialogButtonBox::AcceptRole);
    theme::styleButton(m_acceptButton, theme::ButtonVariant::Primary);
    layout->addWidget(buttonBox);

    connect(m_declineButton, &QPushButton::clicked, this, [this]() {
        // 拒绝走 REST（服务端要记审计、还要通知主人）。失败也照样关窗口：这条
        // 邀请在服务端有 30 分钟有效期，最多就是对方多等一会儿看到"过期"。
        m_api->decline(m_sessionId, [](bool, const QJsonObject &, const QString &) {});
        reject();
    });
    connect(m_acceptButton, &QPushButton::clicked, this, [this]() {
        m_acceptButton->setEnabled(false);
        m_declineButton->setEnabled(false);
        m_api->accept(m_sessionId, [this](bool ok, const QJsonObject &payload, const QString &error) {
            if (!ok) {
                // 服务端判出来的原因要原样显示：可能是"主人已经关了允许被协助"、
                // "邀请过期了"、"会话已经被别人接受了"——这些用户需要知道。
                m_acceptButton->setEnabled(true);
                m_declineButton->setEnabled(true);
                showError(error);
                return;
            }
            // 变量别叫 accepted——会遮住同名信号（编译器报的是"无法调用
            // QJsonObject"，看着完全不像命名冲突）。
            const QJsonObject acceptedSession = payload.value(QStringLiteral("session")).toObject();
            emit accepted(m_sessionId, acceptedSession.isEmpty() ? QJsonObject() : acceptedSession);
            accept();
        });
    });
}

void AssistIncomingDialog::showError(const QString &message)
{
    m_hintLabel->setText(message);
    m_hintLabel->show();
}
