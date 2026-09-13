#include "app/settingssearch.h"

#include <QAbstractButton>
#include <QComboBox>
#include <QFontComboBox>
#include <QHash>
#include <QLabel>
#include <QLayout>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QStyle>
#include <QTableWidget>

#include "app/settingswidgets.h"

namespace
{
QString cleanText(QString text)
{
    // 按钮文字里的 & 是助记符标记，不是内容
    text.remove(QLatin1Char('&'));
    return text.simplified();
}

bool matchesAll(const QString &haystack, const QStringList &words)
{
    for (const QString &w : words) {
        if (!haystack.contains(w, Qt::CaseInsensitive))
            return false;
    }
    return true;
}

// 匹配规则：所有词都要在「上下文（页名、小节名）+ 自身文字」里出现，**并且
// 至少有一个词命中自身文字**。第二条是后加的：只要求第一条的话，搜"关于"会把
// 关于页上每一个标签都列出来（"test"、版本号、路径……32 条），搜"FreeRDP"会把
// RDP 小节里每一个控件都列出来——词命中的只是上下文，控件本身跟搜的东西毫无
// 关系。上下文的作用是**补齐**其余的词（"rdp 音频"：音频命中复选框自身，rdp
// 由小节标题补上），而不是单独撑起一条结果。只命中页名/小节名的情况，分别由
// "整页"那一条和"小节"那一条表达。
bool matchesWithOwn(const QString &context, const QString &own, const QStringList &words)
{
    if (!matchesAll(context + QLatin1Char(' ') + own, words))
        return false;
    for (const QString &w : words) {
        if (own.contains(w, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

// widget 到 page 之间有没有一层被显式隐藏。不用 isVisible()：对话框还没显示
// 过的时候整棵树 isVisible() 都是 false，那样什么都搜不到。
bool hiddenWithin(const QWidget *widget, const QWidget *page)
{
    for (const QWidget *w = widget; w != nullptr && w != page; w = w->parentWidget()) {
        if (w->isHidden())
            return true;
    }
    return false;
}

// 顺着**布局结构**给控件找所属小节：每个小节是一个 QVBoxLayout，第一个元素
// 是分区标题（makeSectionHeading 打了 settingsSection 属性），后面是这一节的
// 行或网格。标题只影响它所在的那个布局及其嵌套布局，不外溢到兄弟小节。
// 不按几何位置判断——对话框还没显示过的时候控件还没有坐标。
void mapSections(QLayout *layout, const QString &inherited, QHash<const QWidget *, QString> &out)
{
    QString current = inherited;
    for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem *item = layout->itemAt(i);
        if (QWidget *w = item->widget()) {
            if (w->property("settingsSection").toBool()) {
                current = cleanText(static_cast<QLabel *>(w)->text());
                continue;
            }
            out.insert(w, current);
            if (w->layout() != nullptr)
                mapSections(w->layout(), current, out);
        } else if (QLayout *nested = item->layout()) {
            mapSections(nested, current, out);
        }
    }
}

QString sectionOf(const QWidget *widget, const QWidget *page, const QHash<const QWidget *, QString> &sections)
{
    for (const QWidget *w = widget; w != nullptr && w != page; w = w->parentWidget()) {
        auto it = sections.constFind(w);
        if (it != sections.constEnd())
            return it.value();
    }
    return QString();
}

// 结果列表里的标题前缀只取小节名 " · " 前面那段（"RDP · FreeRDP 3" → "RDP"），
// 不然一条结果太长，一行放不下。
QString sectionShort(const QString &section)
{
    const int dot = section.indexOf(QStringLiteral(" · "));
    return dot > 0 ? section.left(dot) : section;
}

QString withSection(const QString &section, const QString &title)
{
    return section.isEmpty() ? title : QStringLiteral("%1 · %2").arg(sectionShort(section), title);
}

QWidget *enclosingRow(QWidget *widget, const QWidget *page)
{
    for (QWidget *w = widget; w != nullptr && w != page; w = w->parentWidget()) {
        if (w->objectName() == QStringLiteral("SettingsRow"))
            return w;
    }
    return nullptr;
}

// 一个控件身上能被搜到的文字。QFontComboBox 的选项**不算**：几百个字体名
// 塞进来，搜 "Noto" 这种词会命中整页。
QStringList textsOf(QWidget *w)
{
    QStringList out;
    if (auto *label = qobject_cast<QLabel *>(w))
        out << cleanText(label->text());
    else if (auto *button = qobject_cast<QAbstractButton *>(w))
        out << cleanText(button->text());
    else if (auto *combo = qobject_cast<QComboBox *>(w); combo != nullptr && qobject_cast<QFontComboBox *>(w) == nullptr) {
        for (int i = 0; i < combo->count(); ++i)
            out << cleanText(combo->itemText(i));
    }
    if (!w->toolTip().isEmpty())
        out << cleanText(w->toolTip());
    out.removeAll(QString());
    return out;
}
} // namespace

QVector<SettingsSearchHit> settingssearch::search(const QStackedWidget *stack, const QStringList &pageNames,
                                                  const QString &needle)
{
    QVector<SettingsSearchHit> hits;
    const QStringList words = needle.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (words.isEmpty() || stack == nullptr)
        return hits;

    for (int p = 0; p < stack->count(); ++p) {
        // 分页外面套了一层滚动区（settingswidgets::wrapScrollablePage）：
        // stack->widget() 拿到的是 QScrollArea，它的 layout 里只有视口，"这一页
        // 有哪些小节"就推不出来，直接往里再取一层。
        QWidget *page = settingswidgets::pageContent(stack->widget(p));
        const QString pageName = pageNames.value(p);
        QHash<const QWidget *, QString> sections;
        if (page->layout() != nullptr)
            mapSections(page->layout(), QString(), sections);

        // 分页名本身命中：给一条"整页"结果，放在这一页最前面
        if (matchesAll(pageName, words))
            hits.append({p, pageName, pageName, nullptr, -1});

        // ⓪ 小节标题本身命中：一节只给一条（指向标题），不把这一节的控件
        //    逐个列出来。
        for (QLabel *heading : page->findChildren<QLabel *>()) {
            if (!heading->property("settingsSection").toBool() || hiddenWithin(heading, page))
                continue;
            const QString text = cleanText(heading->text());
            if (matchesWithOwn(pageName, text, words))
                hits.append({p, pageName, text, heading, -1});
        }

        // ① 标准设置行：整行文字（行名 + 说明 + 行内所有控件文字）拼起来搜，
        //    命中就高亮整行，标题用行名。
        const auto rows = page->findChildren<QWidget *>(QStringLiteral("SettingsRow"));
        for (QWidget *row : rows) {
            if (hiddenWithin(row, page))
                continue;
            QStringList texts;
            for (QWidget *child : row->findChildren<QWidget *>())
                texts << textsOf(child);
            const QString section = sectionOf(row, page, sections);
            if (!matchesWithOwn(pageName + QLatin1Char(' ') + section, texts.join(QLatin1Char(' ')), words))
                continue;
            auto *nameLabel = row->findChild<QLabel *>(QStringLiteral("RowName"));
            const QString name = nameLabel != nullptr ? cleanText(nameLabel->text()) : texts.value(0);
            hits.append({p, pageName, withSection(section, name), row, -1});
        }

        // ② 不在设置行里的零散控件（远程桌面页那几个协议小节是网格排的、分区
        //    标题等）。每个控件单独算一条。
        for (QWidget *w : page->findChildren<QWidget *>()) {
            if (enclosingRow(w, page) != nullptr || hiddenWithin(w, page))
                continue;
            if (qobject_cast<QTableWidget *>(w) != nullptr || w->inherits("QAbstractItemView"))
                continue; // 表格单独处理，见下面
            // 分段控件里的单个按钮不单独成条——它属于某一行
            if (w->parentWidget() != nullptr && w->parentWidget()->objectName() == QStringLiteral("Segmented"))
                continue;
            // 小节标题在上面 ⓪ 里单独处理过了
            if (w->property("settingsSection").toBool())
                continue;
            const QStringList texts = textsOf(w);
            const QString section = sectionOf(w, page, sections);
            if (texts.isEmpty()
                || !matchesWithOwn(pageName + QLatin1Char(' ') + section, texts.join(QLatin1Char(' ')), words))
                continue;
            // 标题取真正命中的那一段，而不是控件的第一段文字（下拉框命中的
            // 往往是某个选项）
            QString title = texts.value(0);
            for (const QString &t : texts) {
                bool hit = false;
                for (const QString &word : words)
                    hit = hit || t.contains(word, Qt::CaseInsensitive);
                if (hit) {
                    title = t;
                    break;
                }
            }
            hits.append({p, pageName, withSection(section, title.left(40)), w, -1});
        }

        // ③ 快捷键表：动作名就是设置项，逐行进索引。安全页那张主机指纹表是
        //    **数据**不是设置，不进——搜设置搜出一堆主机名没有意义。
        if (auto *table = page->findChild<QTableWidget *>(QStringLiteral("ShortcutTable"))) {
            for (int r = 0; r < table->rowCount(); ++r) {
                QStringList cells;
                for (int c = 0; c < table->columnCount(); ++c) {
                    if (QTableWidgetItem *item = table->item(r, c))
                        cells << cleanText(item->text());
                }
                if (cells.isEmpty() || !matchesWithOwn(pageName, cells.join(QLatin1Char(' ')), words))
                    continue;
                hits.append({p, pageName, cells.value(0), table, r});
            }
        }
    }
    return hits;
}

void settingssearch::setHighlighted(QWidget *widget, bool on)
{
    if (widget == nullptr || widget->property("highlight").toBool() == on)
        return;
    widget->setProperty("highlight", on);
    // 动态属性改了 Qt 不会自己重新匹配选择器
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}
