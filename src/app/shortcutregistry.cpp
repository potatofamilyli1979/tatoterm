#include "app/shortcutregistry.h"

#include <QCoreApplication>
#include <QKeySequence>
#include <QSettings>

namespace
{
QString settingsKey(const QString &id)
{
    return QStringLiteral("shortcuts/") + id;
}

const QVector<ShortcutRegistry::ActionDef> &staticActionDefs()
{
    static const QVector<ShortcutRegistry::ActionDef> defs = {
        {QStringLiteral("window.goToConnectionTab"), QCoreApplication::translate("ShortcutRegistry", "回到连接 tab"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::Key_0), true},
        {QStringLiteral("window.goToLastTab"), QCoreApplication::translate("ShortcutRegistry", "跳到最后一个 tab"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::Key_9), true},
        {QStringLiteral("window.cycleTabNext"), QCoreApplication::translate("ShortcutRegistry", "切到下一个 tab"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::Key_Tab), true},
        {QStringLiteral("window.cycleTabPrev"), QCoreApplication::translate("ShortcutRegistry", "切到上一个 tab"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), true},
        {QStringLiteral("window.newLocalTerminal"), QCoreApplication::translate("ShortcutRegistry", "新建本地终端"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T), true},
        {QStringLiteral("window.closeCurrentTab"), QCoreApplication::translate("ShortcutRegistry", "关闭当前 tab"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W), true},
        {QStringLiteral("window.quickConnect"),
         QCoreApplication::translate("ShortcutRegistry", "命令面板 / 快速连接"),
         QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::CTRL | Qt::Key_K), true},
        {QStringLiteral("window.fullscreenToggle"), QCoreApplication::translate("ShortcutRegistry", "切换全屏"), QCoreApplication::translate("ShortcutRegistry", "窗口"),
         QKeySequence(Qt::Key_F11), true},
        {QStringLiteral("terminal.copy"), QCoreApplication::translate("ShortcutRegistry", "复制"), QCoreApplication::translate("ShortcutRegistry", "终端"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), true},
        {QStringLiteral("terminal.paste"), QCoreApplication::translate("ShortcutRegistry", "粘贴"), QCoreApplication::translate("ShortcutRegistry", "终端"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V), true},
        {QStringLiteral("ssh.toggleFilePanel"), QCoreApplication::translate("ShortcutRegistry", "远程文件管理面板"), QCoreApplication::translate("ShortcutRegistry", "终端"),
         QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), true},
        {QStringLiteral("remoteDesktop.toggleCapture"),
         QCoreApplication::translate("ShortcutRegistry", "释放 / 抓取键鼠"),
         QCoreApplication::translate("ShortcutRegistry", "远程桌面"),
         QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Return), false},
        {QStringLiteral("remoteDesktop.sendCtrlAltDel"), QCoreApplication::translate("ShortcutRegistry", "发送 Ctrl+Alt+Del"), QCoreApplication::translate("ShortcutRegistry", "远程桌面"),
         QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_End), false},
        {QStringLiteral("kb.save"), QCoreApplication::translate("ShortcutRegistry", "保存文档"), QCoreApplication::translate("ShortcutRegistry", "知识库"), QKeySequence(QKeySequence::Save),
         true},
        {QStringLiteral("kb.bold"), QCoreApplication::translate("ShortcutRegistry", "粗体"), QCoreApplication::translate("ShortcutRegistry", "知识库"), QKeySequence(QKeySequence::Bold),
         true},
        {QStringLiteral("kb.italic"), QCoreApplication::translate("ShortcutRegistry", "斜体"), QCoreApplication::translate("ShortcutRegistry", "知识库"), QKeySequence(QKeySequence::Italic),
         true},
        {QStringLiteral("kb.underline"), QCoreApplication::translate("ShortcutRegistry", "下划线"), QCoreApplication::translate("ShortcutRegistry", "知识库"),
         QKeySequence(QKeySequence::Underline), true},
    };
    return defs;
}
} // namespace

ShortcutRegistry &ShortcutRegistry::instance()
{
    static ShortcutRegistry registry;
    return registry;
}

ShortcutRegistry::ShortcutRegistry() : m_actions(staticActionDefs()) {}

ShortcutRegistry::ActionDef ShortcutRegistry::actionDef(const QString &id) const
{
    for (const ActionDef &def : m_actions) {
        if (def.id == id)
            return def;
    }
    return ActionDef{};
}

QKeySequence ShortcutRegistry::current(const QString &id) const
{
    const ActionDef def = actionDef(id);
    if (def.id.isEmpty())
        return QKeySequence();
    QSettings settings;
    const QString key = settingsKey(id);
    if (!settings.contains(key))
        return def.defaultSeq;
    return QKeySequence::fromString(settings.value(key).toString(), QKeySequence::PortableText);
}

bool ShortcutRegistry::isCustomized(const QString &id) const
{
    const ActionDef def = actionDef(id);
    if (def.id.isEmpty())
        return false;
    return current(id) != def.defaultSeq;
}

QString ShortcutRegistry::findConflict(const QKeySequence &seq, const QString &excludingId) const
{
    if (seq.isEmpty())
        return QString();
    for (const ActionDef &def : m_actions) {
        if (!def.editable || def.id == excludingId)
            continue;
        if (current(def.id) == seq)
            return def.id;
    }
    return QString();
}

bool ShortcutRegistry::setCurrent(const QString &id, const QKeySequence &seq)
{
    const ActionDef def = actionDef(id);
    if (def.id.isEmpty() || !def.editable)
        return false;
    if (!seq.isEmpty() && !findConflict(seq, id).isEmpty())
        return false;
    QSettings settings;
    settings.setValue(settingsKey(id), seq.toString(QKeySequence::PortableText));
    emit shortcutChanged(id, seq);
    return true;
}

void ShortcutRegistry::resetToDefault(const QString &id)
{
    const ActionDef def = actionDef(id);
    if (def.id.isEmpty() || !def.editable)
        return;
    // 复用 setCurrent() 而不是直接清 QSettings key——这样默认值本身如果
    // 恰好和另一个已经被改过的动作冲突，也会被同一套冲突检查拦下来，不会
    // 悄悄制造出两个相同绑定同时生效的状态(边缘场景：先把 A 从默认值改走、
    // 把 B 改成 A 的默认值、再把 A 改回默认值)。setCurrent() 失败时这里
    // 保持沉默，跟"改键遇到冲突时不落地"是同一种失败语义。
    setCurrent(id, def.defaultSeq);
}

void ShortcutRegistry::resetAllToDefault()
{
    for (const ActionDef &def : m_actions) {
        if (def.editable)
            resetToDefault(def.id);
    }
}
