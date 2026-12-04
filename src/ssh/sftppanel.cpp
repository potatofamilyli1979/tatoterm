#include "ssh/sftppanel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QKeyEvent>
#include <QShowEvent>
#include <QPainter>
#include <QPalette>
#include <QStyledItemDelegate>
#include <QMessageBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMenu>
#include <QMimeData>
#include <QUrl>
#include <QToolButton>
#include <QTreeWidget>
#include <QDir>
#include <QSettings>
#include <QStyle>
#include <QVBoxLayout>

#include "ssh/shellintegration.h"
#include "ssh/sshworker.h"
#include "style/theme.h"

namespace {
// 树节点上挂的两个数据：完整路径，和"是不是目录"。目录节点要能展开。
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kIsDirRole = Qt::UserRole + 2;
// 目录节点先挂一个占位子项，这样它才显示展开箭头；真正展开时替换成实际内容。
// 不这么做的话空目录和"还没列过的目录"在界面上没法区分。
constexpr int kPlaceholderRole = Qt::UserRole + 3;
// "这一项是终端所在目录"。设计稿里是 #SftpTree::item[cwd="true"] 这条 QSS
// 规则，但树里的 item 不是 widget，QSS 的属性选择器选不到它们。
constexpr int kCwdRole = Qt::UserRole + 4;

// 远端路径的父目录。不用 QFileInfo——那是**本地**路径语义。
QString parentOf(const QString &path)
{
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    if (slash < 0)
        return QStringLiteral(".");
    return slash == 0 ? QStringLiteral("/") : path.left(slash);
}

// 只为了把"终端所在目录"那一行铺上底色。
//
// 直接给 item setBackground() 是**没用的**：qss 里只要给 #SftpTree::item 写过
// 规则（我们写了 height/hover/selected），QStyleSheetStyle 就接管条目背景的
// 绘制，model 里的 Qt::BackgroundRole 笔刷被整个忽略——实测把颜色改成纯红也
// 一个像素都画不出来。所以只能在条目画之前自己铺一层。
class CwdRowDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.siblingAtColumn(0).data(kCwdRole).toBool()
            && !option.state.testFlag(QStyle::State_Selected)) {
            // 浅色 accent100(#eef6ff)/深色 accent800(#2c455d)——跟设计稿
            // #SftpTree::item[cwd="true"] 那条用的是同一个色值。theme 没导出
            // "现在是不是深色"，但 bg() 就是跟着那个状态变的，拿它判断跟直接读
            // 那个标志是同一个结果。
            painter->fillRect(option.rect,
                              theme::bg().lightness() < 128 ? theme::accent800() : theme::accent100());
        }
        QStyledItemDelegate::paint(painter, option, index);
    }
};

QString formatSize(quint64 bytes, bool isDir)
{
    if (isDir)
        return QStringLiteral("—"); // 目录不显示大小：SFTP 给的是目录项本身的字节数，不是内容总和，显示出来会误导
    return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}
} // namespace

SftpPanel::SftpPanel(SshWorker *worker, QWidget *parent) : QWidget(parent), m_worker(worker)
{
    buildUi();

    // **必须带上下文对象 this**——SshWorker 的信号从工作线程发出来，省掉的话
    // 回调会跑在那个线程上碰 GUI 对象。见 ssh/sshworker.h 里的警告。
    connect(m_worker, &SshWorker::sftpReady, this, &SftpPanel::handleSftpReady);
    connect(m_worker, &SshWorker::sftpListed, this, &SftpPanel::handleListed);
    connect(m_worker, &SshWorker::sftpFailed, this, &SftpPanel::handleFailed);
    connect(m_worker, &SshWorker::sftpOperationDone, this, &SftpPanel::handleOperationDone);
}

void SftpPanel::buildUi()
{
    setObjectName(QStringLiteral("SftpPanel"));
    // **必须设这个**：QWidget 子类不设 WA_StyledBackground 的话，qss 里
    // #SftpPanel { background: ... } 那条压根不会画。不画的结果不是"面板变
    // 白"——树的 viewport 自己有底色，看起来一切正常，只有 viewport 盖不到
    // 的地方（**垂直滚动条那一条**）会露出下面终端的黑底。项目多的目录有
    // 滚动条就露、项目少的没滚动条就不露，表现成"只在某些目录有黑边"。
    setAttribute(Qt::WA_StyledBackground, true);
    // 再加一层保险：autoFillBackground + 调色板。QSS 那条 #SftpPanel 的
    // background 依赖样式表真的匹配上这个 widget，而这块的表现说明光靠它不够
    // （黑边一直在）。主窗口是无边框半透明的，任何一层没画底色都会一路透到
    // 窗口底，看起来就是黑的。
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, theme::bg());
    setPalette(pal);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ── 面包屑 + "跟随 cd" 开关 ──
    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("SftpCrumbs"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace2(), theme::kSpace2(), theme::kSpace2());
    headerLayout->setSpacing(theme::kSpace2());
    m_breadcrumb = new QWidget(header);
    auto *crumbLayout = new QHBoxLayout(m_breadcrumb);
    crumbLayout->setContentsMargins(0, 0, 0, 0);
    crumbLayout->setSpacing(2);
    headerLayout->addWidget(m_breadcrumb, 1);

    m_followButton = new QToolButton(header);
    m_followButton->setObjectName(QStringLiteral("FollowCwd"));
    m_followButton->setText(tr("跟随 cd"));
    m_followButton->setCheckable(true);
    m_followButton->setCursor(Qt::PointingHandCursor);
    // 设计稿说默认开启，但**必须等远端真的报过一次工作目录才可用**：跟随的
    // 唯一信息来源是 OSC 7 / OSC 3008，远端 shell 没配这个就永远收不到。
    // 收到之前禁用并说明原因——假装在跟随比没有这个功能更糟。
    m_followButton->setChecked(QSettings().value(QStringLiteral("ssh/followCwd"), true).toBool());
    // 按钮**不禁用**：远端不上报时它是这个功能唯一的入口——点一下会问要不要
    // 启用 shell 集成。禁用的话用户只能看到一个灰按钮，不知道还有救。
    connect(m_followButton, &QToolButton::clicked, this, [this]() {
        if (!m_followAvailable) {
            // 还原勾选状态：这一下点击表达的是"想用这个功能"，不是"打开开关"。
            m_followButton->setChecked(!m_followButton->isChecked());
            promptShellIntegration();
            return;
        }
        QSettings().setValue(QStringLiteral("ssh/followCwd"), m_followButton->isChecked());
        // 已偏离时点一下 = 回到终端所在目录并恢复跟随（设计稿）。这种情况下
        // 按钮本身的勾选状态不该被这一下点击翻掉——用户表达的是"跟回去"，
        // 不是"关掉跟随"。
        if (m_detached && !m_followButton->isChecked()) {
            m_followButton->setChecked(true);
            QSettings().setValue(QStringLiteral("ssh/followCwd"), true);
        }
        if (m_followButton->isChecked())
            syncToTerminalCwd();
        else
            updateFollowButton();
    });
    headerLayout->addWidget(m_followButton);
    root->addWidget(header);

    // ── 文件树 ──
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("SftpTree"));
    m_tree->setItemDelegate(new CwdRowDelegate(m_tree));
    m_tree->setColumnCount(3);
    m_tree->setHeaderLabels({tr("名称"), tr("大小"), tr("修改时间")});
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    // 拖拽上传：本地文件拖到目录树，上传到当前远端目录。目录树自己不吃 drop，
    // 在 viewport 的事件过滤器里处理。
    setAcceptDrops(true);
    m_tree->setAcceptDrops(true);
    m_tree->viewport()->setAcceptDrops(true);
    m_tree->viewport()->installEventFilter(this);
    root->addWidget(m_tree, 1);

    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
        // 按需列目录：展开才去拉，不预先递归——远程目录可能很大。
        if (item->data(0, kPlaceholderRole).toBool() == false)
            return; // 已经填过内容了
        const QString path = item->data(0, kPathRole).toString();
        m_pendingList.insert(path, item);
        m_worker->requestSftpList(path);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        // 双击目录只是打开它，**不会**往终端敲 cd——设计稿明确约定的，要敲得
        // 用右键的"在终端中进入"。
        if (item->data(0, kIsDirRole).toBool())
            item->setExpanded(!item->isExpanded());
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &SftpPanel::showContextMenu);

    // ── 底栏：项数/总大小 + 协议版本 ──
    auto *footer = new QWidget(this);
    footer->setObjectName(QStringLiteral("SftpFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(theme::kSpace3(), theme::kSpace1(), theme::kSpace3(), theme::kSpace1());
    m_summaryLabel = new QLabel(footer);
    footerLayout->addWidget(m_summaryLabel, 1);
    m_protocolLabel = new QLabel(footer);
    footerLayout->addWidget(m_protocolLabel);
    root->addWidget(footer);
}

void SftpPanel::navigateTo(const QString &path)
{
    navigateTo(path, true);
}

void SftpPanel::navigateTo(const QString &path, bool userInitiated)
{
    // "算不算偏离"**不能在这里判**：path 可能是 ""（家目录）这种还没解析的
    // 形式，拿它跟绝对路径的 m_terminalCwd 比必然不相等，一进面板就被误判成
    // 已偏离。真正的判断挪到 handleListed()——那时候才知道服务端把这个路径
    // 解析成了哪个绝对路径，也才知道终端所在目录在不在新列出来的这一层里。
    m_pendingUserNav = userInitiated;
    m_highlighted = nullptr; // 树要重建了，旧指针不能留

    // 空路径 = 家目录。SFTP 的相对路径就是相对家目录的，直接用 "." 最省事，
    // 不需要先问服务端家目录在哪。
    m_currentPath = path.isEmpty() ? QStringLiteral(".") : path;
    m_tree->clear();
    m_pendingList.clear();
    m_pendingList.insert(m_currentPath, nullptr); // nullptr = 填到树的顶层
    m_summaryLabel->setText(tr("正在读取…"));
    m_worker->requestSftpList(m_currentPath);
    rebuildBreadcrumb();
    updateFollowButton();
}

void SftpPanel::handleSftpReady(int protocolVersion)
{
    m_protocolLabel->setText(QStringLiteral("SFTP v%1").arg(protocolVersion));
}

void SftpPanel::handleListed(const QString &requestedPath, const QString &resolvedPath,
                             const QVector<SftpEntry> &entries)
{
    if (!m_pendingList.contains(requestedPath))
        return; // 不是我们在等的（比如面板已经导航去别处了）
    QTreeWidgetItem *parent = m_pendingList.take(requestedPath);
    // 子项路径一律拼在**服务端解析出来的绝对路径**上，不是我们发出去的那个
    // 字符串——发的可能是 "."。
    const QString path = resolvedPath;

    // 目录在前、文件在后，各自按名字排。SFTP 返回的顺序由服务端决定，不排的话
    // 每次刷新顺序都可能不一样。
    QVector<SftpEntry> sorted = entries;
    std::sort(sorted.begin(), sorted.end(), [](const SftpEntry &a, const SftpEntry &b) {
        if (a.isDir != b.isDir)
            return a.isDir;
        return a.name.localeAwareCompare(b.name) < 0;
    });

    QList<QTreeWidgetItem *> children;
    quint64 totalBytes = 0;
    for (const SftpEntry &e : sorted) {
        auto *item = new QTreeWidgetItem();
        item->setText(0, e.isLink ? e.name + QStringLiteral(" →") : e.name);
        item->setText(1, formatSize(e.size, e.isDir));
        item->setText(2, e.modified.isValid() ? e.modified.toString(QStringLiteral("yyyy-MM-dd hh:mm")) : QString());
        item->setData(0, kPathRole, joinPath(path, e.name));
        item->setData(0, kIsDirRole, e.isDir);
        if (!e.permissions.isEmpty())
            item->setToolTip(0, e.permissions);
        if (e.isDir) {
            // 占位子项，让节点显示展开箭头；真正展开时才去列内容。
            item->setData(0, kPlaceholderRole, true);
            item->addChild(new QTreeWidgetItem(QStringList{QStringLiteral("…")}));
        }
        if (!e.isDir)
            totalBytes += e.size;
        children.append(item);
    }

    if (parent == nullptr) {
        m_tree->clear();
        m_tree->addTopLevelItems(children);
        // 现在才知道 "." 到底是哪个目录，面包屑要用这个重画。
        if (m_currentPath != resolvedPath) {
            m_currentPath = resolvedPath;
            rebuildBreadcrumb();
        }
        m_highlighted = nullptr;
        m_summaryLabel->setText(
            tr("%1 项 · %2")
                .arg(sorted.size())
                .arg(QLocale().formattedDataSize(static_cast<qint64>(totalBytes), 1,
                                                  QLocale::DataSizeTraditionalFormat)));
    } else {
        // 先把占位子项清掉再填真内容。
        parent->takeChildren();
        parent->addChildren(children);
        parent->setData(0, kPlaceholderRole, false);
    }
    if (parent == nullptr && m_pendingUserNav) {
        m_pendingUserNav = false;
        // 用户自己点去了别的目录 = 暂时挂起跟随（"已偏离"）。
        //
        // 判断就是"面板根还是不是终端所在目录"，没有例外。早先有一条"点到上一层
        // 不算偏离"的例外，那是配合旧语义（跟随只挪高亮）的；改成"跟随=进到那个
        // 目录里去"之后那条例外会留下一个矛盾状态：显示着在跟随，面板却停在别处，
        // 而且要等到终端下次 cd 才会回去。
        if (followEnabled() && !m_terminalCwd.isEmpty() && resolvedPath != m_terminalCwd)
            m_detached = true;
        updateFollowButton();
    }
    // 新列出来的这一层里可能就有终端所在目录（比如刚 cd 进一个子目录）。
    highlightTerminalCwd();
}

void SftpPanel::setTerminalWorkingDirectory(const QString &path)
{
    if (path.isEmpty())
        return;
    m_terminalCwd = path;
    if (!m_followAvailable) {
        m_followAvailable = true;
        updateFollowButton();
    }
    if (!m_everShown || !followEnabled() || m_detached) {
        // 面板还没打开过：只记下来。这时候去列目录会把 SFTP 通道建起来，而那
        // 条通道说好了是按需建的——面板没打开就不该碰远端。
        //
        // 关着或已偏离：树不动（已偏离期间不打断用户），但**高亮还是挪一下**
        // ——终端跑到哪儿去了，眼前这棵树里看得见的话就标出来。
        highlightTerminalCwd();
        updateFollowButton();
        return;
    }
    syncToTerminalCwd();
}

bool SftpPanel::followEnabled() const
{
    return m_followAvailable && m_followButton->isChecked();
}

void SftpPanel::syncToTerminalCwd()
{
    if (m_terminalCwd.isEmpty())
        return;
    m_detached = false;
    if (m_terminalCwd == m_currentPath) {
        highlightTerminalCwd();
        updateFollowButton();
        return;
    }
    // **进到那个目录里去，列出它的内容**——不是在原地把它高亮一下。设计稿
    // 原文写的是"只改高亮与滚动位置、不折叠用户已经展开的其他节点"，但用户
    // 上手之后明确要求改成"进去"：`cd abc` 之后想直接看到 abc 里面有什么，
    // 而不是在上一层看着 abc 那一行被标了个色。代价是重列会丢掉这棵树上别处
    // 的展开状态，这是用户权衡过之后选的。
    navigateTo(m_terminalCwd, false);
}

void SftpPanel::highlightTerminalCwd()
{
    // 底色由 CwdRowDelegate 画，见那个类上面的注释解释为什么不能用
    // item->setBackground()。
    if (m_highlighted != nullptr) {
        for (int c = 0; c < m_tree->columnCount(); ++c)
            m_highlighted->setBackground(c, QBrush());
    }
    // 跟着终端进去之后，终端所在目录就是面板的根，树里没有对应的行——这时候
    // 高亮本来就无从谈起（面包屑最后一段已经在表达"你在这儿"）。高亮真正有用
    // 的场合是**已偏离**：用户手动点去了别处，终端所在目录正好还在眼前这棵树
    // 里，标出来让人看得见终端跑哪儿去了。
    if (m_terminalCwd.isEmpty() || m_terminalCwd == m_currentPath)
        return;
    QTreeWidgetItem *item = itemForPath(m_terminalCwd);
    if (item == nullptr)
        return;
    item->setData(0, kCwdRole, true);
    m_highlighted = item;
    m_tree->scrollToItem(item);
}

void SftpPanel::promptShellIntegration()
{
    // **这是会改动用户远端 shell 环境的操作**，要显式同意，而且要把到底往那台
    // 机器上敲什么摊开给用户看，不能只说一句"启用集成"。
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("启用 shell 集成"));
    box.setText(tr("这台远端的 shell 不会主动上报当前目录，所以「跟随 cd」用不了。"));
    box.setInformativeText(tr(
        "可以由 TatoTerm 往远端 shell 敲一行设置：每次提示符上报当前目录，"
        "并在每条命令结束时上报退出码——AI 助手靠退出码判断“上一条命令失败了”。\n\n"
        "这会改动**这次会话**的 PROMPT_COMMAND（zsh 是 precmd_functions），不写任何文件，"
        "断开就没了。命令以空格开头，多数系统不会进 history；目前支持 bash 和 zsh。\n\n"
        "选「是」之后，以后新建的 SSH 会话（以及本地终端）也会自动这么做（可以在这个按钮上再点一次关掉）。"));
    box.setDetailedText(shellintegration::promptCommandForDisplay());
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
        return;
    shellintegration::setEnabled(true);
    emit shellIntegrationRequested();
}

QString SftpPanel::highlightedPath() const
{
    return m_highlighted != nullptr ? m_highlighted->data(0, kPathRole).toString() : QString();
}

void SftpPanel::updateFollowButton()
{
    // 三态：关 / 开 / 已偏离。qss 里 #FollowCwd[state="detached"] 靠这个动态
    // 属性上色，改完必须重算样式——Qt 不会自己重新匹配选择器。
    const bool detached = m_detached && followEnabled();
    m_followButton->setProperty("state", detached ? "detached" : "");
    m_followButton->setText(detached ? tr("已偏离") : tr("跟随 cd"));
    if (!m_followAvailable) {
        m_followButton->setText(tr("跟随 cd"));
        m_followButton->setToolTip(tr(
            "这台远端的 shell 没有上报当前目录（需要 OSC 7 或 OSC 3008）。\n点一下可以启用 shell 集成。"));
    } else {
        m_followButton->setToolTip(detached ? tr("已偏离终端所在目录，点一下回去（或按 Home）")
                                            : tr("跟随终端当前目录"));
    }
    m_followButton->style()->unpolish(m_followButton);
    m_followButton->style()->polish(m_followButton);
}

void SftpPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_everShown)
        return;
    m_everShown = true;
    // **首次打开必须自己发起一次列目录**。原来没有这一步，面板打开之后底栏就
    // 一直停在"正在连接…"，因为根本没人请求过内容——自动化测试里是测试代码
    // 手动调的 navigateTo()，正好把这个洞盖住了。
    //
    // 跟随开着且已经知道终端在哪，就直接开在那儿，省得用户开完面板还得自己
    // 找回来。
    if (followEnabled() && !m_terminalCwd.isEmpty())
        navigateTo(m_terminalCwd, false);
    else
        navigateTo(QString(), false);
}

void SftpPanel::keyPressEvent(QKeyEvent *event)
{
    // 设计稿：按 Home 回到终端所在目录并恢复跟随。
    if (event->key() == Qt::Key_Home && m_followAvailable) {
        if (!m_followButton->isChecked())
            m_followButton->setChecked(true);
        syncToTerminalCwd();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void SftpPanel::handleFailed(const QString &operation, const QString &message)
{
    Q_UNUSED(operation)
    // 如实报错，不吞。SFTP 的身份跟终端里 sudo 出来的权限不一样，"权限不够"
    // 是这里最常见的失败，用户需要看到原文才知道发生了什么。
    m_summaryLabel->setText(message);
}

QTreeWidgetItem *SftpPanel::itemForPath(const QString &path) const
{
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
        if ((*it)->data(0, kPathRole).toString() == path)
            return *it;
    }
    return nullptr;
}

QString SftpPanel::joinPath(const QString &base, const QString &name)
{
    if (base.isEmpty() || base == QStringLiteral("."))
        return name;
    if (base.endsWith(QLatin1Char('/')))
        return base + name;
    return base + QLatin1Char('/') + name;
}

void SftpPanel::rebuildBreadcrumb()
{
    auto *layout = qobject_cast<QHBoxLayout *>(m_breadcrumb->layout());
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater(); // 见 core/layoututils.h：不要立即 delete
        }
        delete item;
    }

    const QString path = m_currentPath;
    const bool absolute = path.startsWith(QLatin1Char('/'));
    QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    // 绝对路径最前面补一段 "/"：不补的话根目录点不回去，而且 /home/x 和
    // home/x 在面包屑上长得一模一样。
    if (absolute)
        parts.prepend(QStringLiteral("/"));
    QString accumulated;
    for (int i = 0; i < parts.size(); ++i) {
        if (i > 1) {
            auto *sep = new QLabel(QStringLiteral("›"), m_breadcrumb);
            sep->setStyleSheet(QStringLiteral("color: %1;").arg(theme::cssRgba(theme::textAlpha(45))));
            layout->addWidget(sep);
        }
        auto *crumb = new QToolButton(m_breadcrumb);
        crumb->setText(parts.at(i));
        crumb->setAutoRaise(true);
        crumb->setCursor(Qt::PointingHandCursor);
        accumulated = (absolute && i == 0) ? QStringLiteral("/") : joinPath(accumulated, parts.at(i));
        const QString target = accumulated;
        connect(crumb, &QToolButton::clicked, this, [this, target]() { navigateTo(target); });
        layout->addWidget(crumb);
    }
    layout->addStretch(1);
}

void SftpPanel::showContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = m_tree->itemAt(pos);
    const QString path = item ? item->data(0, kPathRole).toString() : m_currentPath;
    const bool isDir = item ? item->data(0, kIsDirRole).toBool() : true;
    // 新建/上传的落点：右键在目录上就是那个目录，在文件上就是它所在的目录，
    // 空白处就是当前目录。
    const QString targetDir = isDir ? path : parentOf(path);

    // 菜单项按设计稿 9a "04 文件右键菜单" 那一节：
    //   刷新 / 上传▸ / 新建▸ / 下载 / 复制路径 / 其他▸ / 删除
    // 设计稿里去掉了「终端」这一项，但保留了"在终端中进入"这个动作（挪进
    // "其他"）——树里双击目录明确约定**不**往终端敲 cd，需要一个显式入口。
    QMenu menu(this);
    connect(menu.addAction(tr("刷新")), &QAction::triggered, this,
            [this, path, isDir]() { refreshPath(isDir ? path : parentOf(path)); });

    menu.addSeparator();
    QMenu *uploadMenu = menu.addMenu(tr("上传"));
    connect(uploadMenu->addAction(tr("上传文件…")), &QAction::triggered, this,
            [this, targetDir]() { promptUpload(targetDir, false); });
    connect(uploadMenu->addAction(tr("上传文件夹…")), &QAction::triggered, this,
            [this, targetDir]() { promptUpload(targetDir, true); });

    QMenu *createMenu = menu.addMenu(tr("新建"));
    connect(createMenu->addAction(tr("新建文件…")), &QAction::triggered, this,
            [this, targetDir]() { promptCreate(targetDir, false); });
    connect(createMenu->addAction(tr("新建文件夹…")), &QAction::triggered, this,
            [this, targetDir]() { promptCreate(targetDir, true); });

    if (item != nullptr) {
        connect(menu.addAction(tr("下载…")), &QAction::triggered, this,
                [this, path, isDir]() { promptDownload(path, isDir); });
    }

    menu.addSeparator();
    connect(menu.addAction(tr("复制路径")), &QAction::triggered, this,
            [path]() { QApplication::clipboard()->setText(path); });

    QMenu *otherMenu = menu.addMenu(tr("其他"));
    if (isDir) {
        connect(otherMenu->addAction(tr("在此打开")), &QAction::triggered, this,
                [this, path]() { navigateTo(path); });
        connect(otherMenu->addAction(tr("在终端中进入")), &QAction::triggered, this,
                [this, path]() { emit terminalCdRequested(path); });
    }
    QAction *renameAction = otherMenu->addAction(tr("重命名…"));
    renameAction->setEnabled(item != nullptr);
    connect(renameAction, &QAction::triggered, this, [this, path]() { promptRename(path); });

    if (item != nullptr) {
        menu.addSeparator();
        connect(menu.addAction(tr("删除")), &QAction::triggered, this,
                [this, path, isDir]() { promptDelete(path, isDir); });
    }

    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void SftpPanel::refreshPath(const QString &path)
{
    // 刷新不是"用户点去了别处"，不该把跟随挂起。
    if (path == m_currentPath || path.isEmpty()) {
        navigateTo(m_currentPath, false);
        return;
    }
    QTreeWidgetItem *item = itemForPath(path);
    if (item == nullptr) {
        // 这一层不在树里（比如刷的是当前根的父目录）——整棵重列。
        navigateTo(m_currentPath, false);
        return;
    }
    item->takeChildren();
    item->setData(0, kPlaceholderRole, true);
    item->addChild(new QTreeWidgetItem(QStringList{QStringLiteral("…")}));
    m_pendingList.insert(path, item);
    m_worker->requestSftpList(path);
}

void SftpPanel::handleOperationDone(const QString &operation, const QString &path)
{
    Q_UNUSED(operation)
    if (!path.isEmpty())
        refreshPath(path);
}

void SftpPanel::promptCreate(const QString &dirPath, bool folder)
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, folder ? tr("新建文件夹") : tr("新建文件"),
                                                tr("在 %1 下新建：").arg(dirPath), QLineEdit::Normal,
                                                QString(), &ok);
    if (!ok || name.trimmed().isEmpty())
        return;
    // 名字里带 "/" 就不是"新建一项"而是"顺手建一串目录"了，含义不清楚，
    // 直接挡掉比猜用户想干什么好。
    if (name.contains(QLatin1Char('/'))) {
        QMessageBox::warning(this, tr("名字不合法"), tr("名字里不能带 /。"));
        return;
    }
    const QString target = joinPath(dirPath, name.trimmed());
    if (folder)
        m_worker->requestSftpMkdir(target);
    else
        m_worker->requestSftpCreateFile(target);
}

void SftpPanel::promptRename(const QString &path)
{
    const QString oldName = path.section(QLatin1Char('/'), -1);
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("重命名"), tr("新名字："),
                                                QLineEdit::Normal, oldName, &ok);
    if (!ok || name.trimmed().isEmpty() || name == oldName)
        return;
    if (name.contains(QLatin1Char('/'))) {
        QMessageBox::warning(this, tr("名字不合法"), tr("名字里不能带 /。"));
        return;
    }
    m_worker->requestSftpRename(path, joinPath(parentOf(path), name.trimmed()));
}

void SftpPanel::promptDelete(const QString &path, bool isDir)
{
    // 删除不可逆，二次确认，**默认按钮是"取消"**——设计稿明确要求这一项要
    // 二次确认。目录还要额外说清"连里面的东西一起删"，因为树里看到的可能只是
    // 折叠着的一个节点。
    const QString text =
        isDir ? tr("要删除目录 %1 以及它里面的**全部内容**吗？\n\n这个操作不可撤销，远端没有回收站。")
                    .arg(path)
              : tr("要删除 %1 吗？\n\n这个操作不可撤销，远端没有回收站。").arg(path);
    const auto reply = QMessageBox::warning(this, tr("确认删除"), text,
                                             QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (reply != QMessageBox::Yes)
        return;
    m_worker->requestSftpRemove(path, isDir);
}

void SftpPanel::promptUpload(const QString &dirPath, bool folder)
{
    if (folder) {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("选择要上传的文件夹"));
        if (dir.isEmpty())
            return;
        m_worker->requestSftpUpload(dir, dirPath, true);
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("选择要上传的文件"));
    for (const QString &file : files)
        m_worker->requestSftpUpload(file, dirPath, false);
}

void SftpPanel::promptDownload(const QString &path, bool isDir)
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("下载到哪个目录"));
    if (dir.isEmpty())
        return;
    // 目标已经存在就问一句。下载会截断覆盖，静默盖掉别人的文件不行。
    const QString target = QDir(dir).filePath(path.section(QLatin1Char('/'), -1));
    if (QFileInfo::exists(target)) {
        const auto reply = QMessageBox::question(
            this, tr("已经存在"),
            tr("%1 已经存在，要覆盖吗？").arg(target), QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel);
        if (reply != QMessageBox::Yes)
            return;
    }
    m_worker->requestSftpDownload(path, dir, isDir);
}


bool SftpPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_tree->viewport()) {
        if (event->type() == QEvent::DragEnter) {
            auto *drag = static_cast<QDragEnterEvent *>(event);
            if (drag->mimeData()->hasUrls()) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::DragMove) {
            auto *drag = static_cast<QDragMoveEvent *>(event);
            if (drag->mimeData()->hasUrls()) {
                drag->acceptProposedAction();
                return true;
            }
        } else if (event->type() == QEvent::Drop) {
            auto *drop = static_cast<QDropEvent *>(event);
            if (!drop->mimeData()->hasUrls())
                return false;
            for (const QUrl &url : drop->mimeData()->urls()) {
                if (!url.isLocalFile())
                    continue;
                const QString localPath = url.toLocalFile();
                const bool isDir = QFileInfo(localPath).isDir();
                m_worker->requestSftpUpload(localPath, m_currentPath, isDir);
            }
            drop->acceptProposedAction();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}
