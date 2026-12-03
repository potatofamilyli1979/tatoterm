#pragma once

#include <QWidget>
#include <optional>

#include "core/connectionprofile.h"

class ProfileStore;
class QLabel;
class QPushButton;
class QVBoxLayout;

// 右侧详情面板(266px)——选中主机列表里的一行时显示。按钮组合跟着
// "这条 profile 是不是已经有 tab 开着"切换：没开着显示"连接/编辑"，已经
// 开着显示"切到该 tab/再开一个"，对应交互规格"04 已连接的主机…Enter 是
// 切到那个 tab 而不是再连一次"这条规则。
class DetailPanel : public QWidget
{
    Q_OBJECT

public:
    explicit DetailPanel(ProfileStore *store, QWidget *parent = nullptr);

    void setProfile(const std::optional<ConnectionProfile> &profile);
    void setConnected(bool connected);

signals:
    void connectRequested();      // "连接" 或 "切到该 tab"
    void connectAgainRequested(); // "再开一个"(仅已连接时才会出现这个按钮)
    void editRequested();
    // 删除这条连接。真正的确认与落库在 ConnectionManagerView 里做（它还知道
    // 这条 profile 有没有会话开着，见 handleDeleteRequested()）。
    void deleteRequested();

private:
    void rebuild();
    void addSectionHeading(const QString &text);
    void addDivider();
    void addKeyValueRow(const QString &label, const QString &value);
    void addTagsRow(const QStringList &tags);

    ProfileStore *m_store = nullptr;
    std::optional<ConnectionProfile> m_profile;
    bool m_connected = false;

    QLabel *m_emptyHint = nullptr;
    QWidget *m_content = nullptr;
    QLabel *m_kicker = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_address = nullptr;
    QPushButton *m_primaryButton = nullptr;
    QPushButton *m_secondaryButton = nullptr;
    QPushButton *m_deleteButton = nullptr;
    QVBoxLayout *m_infoLayout = nullptr;
};
