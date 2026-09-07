#include "connectionmanager/detailpanel.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "core/profilestore.h"
#include "style/theme.h"

DetailPanel::DetailPanel(ProfileStore *store, QWidget *parent) : QWidget(parent), m_store(store)
{
    setFixedWidth(theme::kDetailPanelWidth);
    setAttribute(Qt::WA_StyledBackground, true);
    // 背景/边框/宽度交给 assets/qss/tatoterm-light.qss 的 #DetailPanel 规则。
    setObjectName(QStringLiteral("DetailPanel"));

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_emptyHint = new QLabel(QStringLiteral("选中左侧一台主机查看详情"), this);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setWordWrap(true);
    m_emptyHint->setContentsMargins(theme::kSpace4(), theme::kSpace6(), theme::kSpace4(), theme::kSpace4());
    theme::styleDynamic(m_emptyHint, [this]() {
        m_emptyHint->setStyleSheet(
            QStringLiteral("color: %1; font-size: 13px;").arg(theme::cssRgba(theme::textAlpha(55))));
    });
    outer->addWidget(m_emptyHint);

    m_content = new QWidget(this);
    auto *contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    auto *header = new QWidget(m_content);
    header->setAttribute(Qt::WA_StyledBackground, true);
    // 选择器必须用 #objectName 精确点这一个 widget——裸属性(不带选择器)
    // 等价于用 "*" 通配符，作用域是 header 自己 + 它所有子孙，之前这行
    // 直接把 border-bottom 套到了 header 内部的 kicker/title/address 三个
    // QLabel 上，看起来像是"每一行都有一条线"，其实是同一条规则被重复
    // 应用了四次(header 自己 + 三个子 QLabel)。
    header->setObjectName(QStringLiteral("detailPanelHeader"));
    theme::styleDynamic(header, [header]() {
        header->setStyleSheet(QStringLiteral("#detailPanelHeader { border-bottom: 1px solid %1; }")
                                   .arg(theme::cssRgba(theme::dividerColor())));
    });
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace4(), theme::kSpace3(), theme::kSpace3());
    headerLayout->setSpacing(theme::kSpace2());

    m_kicker = new QLabel(header);
    m_kicker->setObjectName(QStringLiteral("Kicker"));
    headerLayout->addWidget(m_kicker);

    m_title = new QLabel(header);
    m_title->setObjectName(QStringLiteral("DetailTitle"));
    m_title->setWordWrap(true);
    headerLayout->addWidget(m_title);

    m_address = new QLabel(header);
    theme::styleDynamic(m_address, [this]() {
        m_address->setStyleSheet(
            QStringLiteral("font: 12px 'IBM Plex Mono'; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    headerLayout->addWidget(m_address);

    auto *buttonRow = new QHBoxLayout();
    buttonRow->setSpacing(theme::kSpace2());
    m_primaryButton = new QPushButton(header);
    theme::styleButton(m_primaryButton, theme::ButtonVariant::Primary);
    connect(m_primaryButton, &QPushButton::clicked, this, &DetailPanel::connectRequested);
    buttonRow->addWidget(m_primaryButton, 1);

    m_secondaryButton = new QPushButton(header);
    theme::styleButton(m_secondaryButton, theme::ButtonVariant::Secondary);
    connect(m_secondaryButton, &QPushButton::clicked, this, [this]() {
        if (m_connected)
            emit connectAgainRequested();
        else
            emit editRequested();
    });
    buttonRow->addWidget(m_secondaryButton);
    headerLayout->addLayout(buttonRow);

    contentLayout->addWidget(header);

    auto *infoHost = new QWidget(m_content);
    m_infoLayout = new QVBoxLayout(infoHost);
    m_infoLayout->setContentsMargins(theme::kSpace3(), theme::kSpace3(), theme::kSpace3(), theme::kSpace3());
    m_infoLayout->setSpacing(theme::kSpace3());
    contentLayout->addWidget(infoHost);
    contentLayout->addStretch(1);

    outer->addWidget(m_content, 1);

    m_content->hide();
}

void DetailPanel::setProfile(const std::optional<ConnectionProfile> &profile)
{
    m_profile = profile;
    rebuild();
}

void DetailPanel::setConnected(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    rebuild();
}

void DetailPanel::addSectionHeading(const QString &text)
{
    auto *label = new QLabel(text, this);
    theme::styleDynamic(label, [label]() {
        label->setStyleSheet(QStringLiteral("font: 500 11px 'Barlow Condensed'; letter-spacing: 1px; color: %1;")
                                  .arg(theme::cssRgba(theme::textAlpha(60))));
    });
    m_infoLayout->addWidget(label);
}

void DetailPanel::addDivider()
{
    auto *line = new QWidget(this);
    line->setFixedHeight(1);
    line->setAttribute(Qt::WA_StyledBackground, true);
    theme::styleDynamic(line, [line]() {
        line->setStyleSheet(QStringLiteral("background: %1;").arg(theme::cssRgba(theme::dividerColor())));
    });
    m_infoLayout->addWidget(line);
}

void DetailPanel::addTagsRow(const QStringList &tags)
{
    auto *row = new QWidget(this);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    for (const QString &tag : tags) {
        auto *chip = new QLabel(tag, row);
        theme::styleDynamic(chip, [chip]() {
            chip->setStyleSheet(QStringLiteral("background: %1; color: %2; font-size: 11px; padding: 3px 10px;")
                                     .arg(theme::cssRgba(theme::textAlpha(10)), theme::text().name()));
        });
        layout->addWidget(chip);
    }
    layout->addStretch(1);
    m_infoLayout->addWidget(row);
}

void DetailPanel::addKeyValueRow(const QString &label, const QString &value)
{
    auto *row = new QWidget(this);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(theme::kSpace2());

    auto *labelWidget = new QLabel(label, row);
    theme::styleDynamic(labelWidget, [labelWidget]() {
        labelWidget->setStyleSheet(
            QStringLiteral("font-size: 13px; color: %1;").arg(theme::cssRgba(theme::textAlpha(70))));
    });
    layout->addWidget(labelWidget);
    layout->addStretch(1);

    auto *valueWidget = new QLabel(value, row);
    valueWidget->setStyleSheet(QStringLiteral("font: 12px 'IBM Plex Mono';"));
    valueWidget->setWordWrap(true);
    valueWidget->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    layout->addWidget(valueWidget);

    m_infoLayout->addWidget(row);
}

void DetailPanel::rebuild()
{
    if (!m_profile.has_value()) {
        m_emptyHint->show();
        m_content->hide();
        return;
    }
    m_emptyHint->hide();
    m_content->show();

    const ConnectionProfile &p = *m_profile;

    QString groupName;
    if (p.groupId != 0) {
        for (const ConnectionGroup &g : m_store->listGroups()) {
            if (g.id == p.groupId) {
                groupName = g.name;
                break;
            }
        }
    }
    m_kicker->setText(groupName.isEmpty() ? connectionProtocolCode(p.protocol).toUpper()
                                           : QStringLiteral("%1 · %2").arg(
                                                 connectionProtocolCode(p.protocol).toUpper(), groupName));
    m_title->setText(p.name);

    QString addr;
    if (p.protocol == ConnectionProtocol::Local) {
        addr = QStringLiteral("本地终端");
    } else {
        if (!p.username.isEmpty())
            addr = p.username + QStringLiteral("@");
        addr += p.host;
        if (p.port != 0)
            addr += QStringLiteral(":") + QString::number(p.port);
    }
    m_address->setText(addr);

    m_primaryButton->setText(m_connected ? QStringLiteral("切到该 tab") : QStringLiteral("连接"));
    m_secondaryButton->setText(m_connected ? QStringLiteral("再开一个") : QStringLiteral("编辑"));

    QLayoutItem *item = nullptr;
    while ((item = m_infoLayout->takeAt(0)) != nullptr) {
        delete item->widget();
        delete item;
    }

    // 设计稿把详情面板分成"连接/本次会话/标签"三段，段与段之间一条 1px
    // 分隔线——之前是所有字段(含"登录后执行")混在同一个列表里没有分组，
    // "口令"这一行完全没做，"本次会话"整段没做。hasPreviousSection 记的是
    // "前面有没有已经写出来的分组"，只在真有内容时才补分隔线，不然空面板
    // 或者只有一段内容时会平白多出一条线贴在顶部/底部。
    bool hasPreviousSection = false;

    if (p.protocol != ConnectionProtocol::Local) {
        addSectionHeading(QStringLiteral("连接"));
        if (p.protocol == ConnectionProtocol::Ssh) {
            if (p.jumpHostId != 0) {
                QString jumpName;
                if (auto jump = m_store->findProfile(p.jumpHostId))
                    jumpName = jump->name;
                addKeyValueRow(QStringLiteral("跳板机"), jumpName.isEmpty() ? QStringLiteral("—") : jumpName);
            }
            addKeyValueRow(QStringLiteral("认证"),
                           p.authMethod == SshAuthMethod::PrivateKey
                               ? (p.privateKeyPath.isEmpty() ? QStringLiteral("私钥")
                                                              : QFileInfo(p.privateKeyPath).fileName())
                               : QStringLiteral("密码"));
        }
        // 口令(密钥链保存与否)对 SSH/RDP/SPICE/VNC 都适用——它们都走同一套
        // CredentialStore，不是 SSH 独有的字段。
        addKeyValueRow(QStringLiteral("口令"),
                       p.credentialRef.isEmpty() ? QStringLiteral("未保存") : QStringLiteral("密钥链"));
        if (p.protocol == ConnectionProtocol::Ssh && !p.loginCommand.isEmpty())
            addKeyValueRow(QStringLiteral("登录后执行"), p.loginCommand);
        hasPreviousSection = true;
    } else if (!p.loginCommand.isEmpty()) {
        addSectionHeading(QStringLiteral("连接"));
        addKeyValueRow(QStringLiteral("登录后执行"), p.loginCommand);
        hasPreviousSection = true;
    }

    if (m_connected) {
        if (hasPreviousSection)
            addDivider();
        addSectionHeading(QStringLiteral("本次会话"));
        // RTT/已连接时长/终端窗口尺寸这些需要会话对象把运行时状态传回来
        // (目前 DetailPanel 只读 ProfileStore 里的静态数据，够不着任何一个
        // 活跃 SessionView)，属于连接生命周期状态栏那部分基础设施，先只显示
        // 拿得到的"已连接"，不编造假数据。
        addKeyValueRow(QStringLiteral("状态"), QStringLiteral("已连接"));
        hasPreviousSection = true;
    }

    if (!p.tags.isEmpty()) {
        if (hasPreviousSection)
            addDivider();
        addSectionHeading(QStringLiteral("标签"));
        addTagsRow(p.tags);
    }
}
