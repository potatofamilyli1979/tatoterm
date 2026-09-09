#pragma once

#include <QPoint>

#include "core/sessionview.h"

class TermWidget;

// 把验证性的 TermWidget(ptyqt + libvterm，见 termwidget.h 顶部注释)包成一个
// 真正的 SessionView，好接进 SessionWindow 现有的 tab/TopBar/状态栏这一整套
// 基础设施——这是"拼出来的原型能不能跑通"之后的下一步："接进主程序、跟
// 现在真正在用的 QTermWidget 本地终端摆在一起对比"，见
// docs/ARCHITECTURE.md 第 8 节、qtvt-poc/README.md。
//
// 明确是临时/实验性质：只支持无参数的 /bin/bash(ptyqt 的
// UnixPtyProcess::startProcess() 现在还不接受 args，见 ptyqt/VENDORED.md)。
// 输入相关的标准终端能力(IME/选区/剪贴板快捷键/回滚)在 TermWidget 内部
// 自己实现(见 termwidget.h)；右键菜单和标题跟随 shell 这两项镜像
// TerminalSessionBase::showContextMenu()/handleTitleChanged() 的做法，在这
// 里接。
class ExperimentalLocalSession : public SessionView
{
    Q_OBJECT

public:
    explicit ExperimentalLocalSession(QWidget *parent = nullptr);

    Protocol protocol() const override { return Protocol::Local; }
    QString tabTitle() const override { return m_title; }
    ConnectionState state() const override { return m_state; }

protected:
    void focusInEvent(QFocusEvent *event) override;

private slots:
    void showContextMenu(const QPoint &pos);

private:
    void setTitleInternal(const QString &title);

    TermWidget *m_term = nullptr;
    ConnectionState m_state = ConnectionState::Connecting;
    QString m_title = QStringLiteral("本地终端(实验:新终端组件)");
};
