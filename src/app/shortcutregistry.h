#pragma once

#include <QKeySequence>
#include <QObject>
#include <QVector>

// 全局快捷键注册表——统一 4 处原本互相独立的按键机制(窗口级
// ShortcutRouter、终端复制/粘贴、远程桌面抓取/发送 Ctrl+Alt+Del、知识库
// 编辑器标准键)的"当前绑定"这一件事：谁问它某个动作现在绑的是哪个组合键、
// 谁改了绑定，全部走这一个类，不再各自散落一份硬编码字面量。
//
// 远程桌面那两条(释放/抓取键鼠、发送 Ctrl+Alt+Del)登记进来纯粹是为了在
// 设置页统一展示——交互规格钦定"不开放改键"，editable=false，
// setCurrent()/resetToDefault() 对它们一律拒绝，实际按键判断逻辑仍然留在
// RemoteDisplayView::handleCaptureToggleKey()/handleCtrlAltDeleteKey() 里，
// 这个类不参与、也不需要参与那两个方法的判断。
//
// 持久化用 QSettings，key 是 "shortcuts/<id>"，值是
// QKeySequence::toString(QKeySequence::PortableText)；用 QSettings::contains()
// 区分"用户显式清除过(空字符串)"和"从没设置过(退回默认值)"，不能用
// value(key, fallback) 那种写法，那样没法表达"清除"这个状态。
class ShortcutRegistry : public QObject
{
    Q_OBJECT

public:
    struct ActionDef
    {
        QString id;    // 点分小驼峰命名空间，如 "window.newLocalTerminal"
        QString label; // 展示用动作名，如 "新建本地终端"
        QString scope; // "窗口" / "终端" / "远程桌面" / "知识库"
        QKeySequence defaultSeq;
        bool editable = true;
    };

    static ShortcutRegistry &instance();

    const QVector<ActionDef> &actions() const { return m_actions; }
    // 找不到这个 id 时返回一个空 ActionDef(id 也是空的)，调用方用
    // def.id.isEmpty() 判断。
    ActionDef actionDef(const QString &id) const;

    QKeySequence current(const QString &id) const;
    bool isCustomized(const QString &id) const;

    // 除 excludingId 外，当前绑定(current())等于 seq 的第一个可编辑动作
    // id；seq 为空、或者只命中不可编辑动作、或者只命中 excludingId 自己，
    // 都返回空字符串(无冲突)。
    QString findConflict(const QKeySequence &seq, const QString &excludingId) const;

    // 成功返回 true 并 emit shortcutChanged；id 不存在、id 对应动作
    // editable==false、或者 seq 与别的可编辑动作冲突，返回 false、不落地。
    // seq 为空即"显式清除，不绑定"。
    bool setCurrent(const QString &id, const QKeySequence &seq);
    void resetToDefault(const QString &id);
    void resetAllToDefault();

signals:
    void shortcutChanged(const QString &id, const QKeySequence &seq);

private:
    ShortcutRegistry();

    QVector<ActionDef> m_actions;
};
