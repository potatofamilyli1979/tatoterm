#pragma once

#include <QVector>

#include "app/framelessdialog.h"
#include "core/tunnelrules.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

// 编辑一条连接里保存的端口转发规则（连接设置里「端口转发规则…」打开的
// 那个小窗口）。规则只改内存里的 QVector，点「保存」才 accept()，由
// ConnectionDialog 写回 protocol_options["tunnels"]。
//
// 跟运行时的 TunnelDialog 是两份东西：这里编辑的是**配置**（下次连上自动
// 启动），TunnelDialog 里看到的是**当前会话已经跑起来的**规则，临时加的不
// 会写回配置。这样"临时开一个"和"以后每次都要"是两件明确的事。
class TunnelRulesDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit TunnelRulesDialog(const QVector<TunnelRule> &rules, QWidget *parent = nullptr);

    QVector<TunnelRule> rules() const { return m_rules; }

private:
    void buildUi();
    void updateFormForType();
    void addRule();
    void removeSelected();
    void rebuildTable();

    QVector<TunnelRule> m_rules;

    QComboBox *m_type = nullptr;
    QLabel *m_bindLabel = nullptr;
    QLineEdit *m_bindAddress = nullptr;
    QLabel *m_listenLabel = nullptr;
    QLineEdit *m_listenPort = nullptr;
    QLabel *m_targetLabel = nullptr;
    QLineEdit *m_targetHost = nullptr;
    QLineEdit *m_targetPort = nullptr;
    QLabel *m_errorLabel = nullptr;
    QPushButton *m_addButton = nullptr;
    QPushButton *m_removeButton = nullptr;
    QTableWidget *m_table = nullptr;
};
