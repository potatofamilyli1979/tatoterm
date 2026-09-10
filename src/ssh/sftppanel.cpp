#include "ssh/sftppanel.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "ssh/sshworker.h"
#include "style/theme.h"

namespace {
// 树节点上挂的两个数据：完整路径，和"是不是目录"。目录节点要能展开。
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kIsDirRole = Qt::UserRole + 2;
// 目录节点先挂一个占位子项，这样它才显示展开箭头；真正展开时替换成实际内容。
// 不这么做的话空目录和"还没列过的目录"在界面上没法区分。
constexpr int kPlaceholderRole = Qt::UserRole + 3;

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
}

void SftpPanel::buildUi()
{
    setObjectName(QStringLiteral("SftpPanel"));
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
    m_followButton->setText(QStringLiteral("跟随 cd"));
    m_followButton->setCheckable(true);
    m_followButton->setCursor(Qt::PointingHandCursor);
    // 先禁用：跟随 cd 依赖远端 shell 上报当前目录（OSC 7 或 systemd 的
    // OSC 3008），这一轮还没接。设计稿里那个"读 /proc/<pid>/cwd"的做法是按
    // "spawn ssh + 本地 pty"写的——换成 libssh 之后本地根本没有那个进程，
    // 机制必须换成远端上报。禁用而不是隐藏：位置先占住，也让用户知道有这功能。
    m_followButton->setEnabled(false);
    m_followButton->setToolTip(QStringLiteral("跟随终端当前目录（尚未接入，需要远端 shell 上报工作目录）"));
    headerLayout->addWidget(m_followButton);
    root->addWidget(header);

    // ── 文件树 ──
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("SftpTree"));
    m_tree->setColumnCount(3);
    m_tree->setHeaderLabels({QStringLiteral("名称"), QStringLiteral("大小"), QStringLiteral("修改时间")});
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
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
    m_summaryLabel = new QLabel(QStringLiteral("正在连接…"), footer);
    footerLayout->addWidget(m_summaryLabel, 1);
    m_protocolLabel = new QLabel(footer);
    footerLayout->addWidget(m_protocolLabel);
    root->addWidget(footer);
}

void SftpPanel::navigateTo(const QString &path)
{
    // 空路径 = 家目录。SFTP 的相对路径就是相对家目录的，直接用 "." 最省事，
    // 不需要先问服务端家目录在哪。
    m_currentPath = path.isEmpty() ? QStringLiteral(".") : path;
    m_tree->clear();
    m_pendingList.clear();
    m_pendingList.insert(m_currentPath, nullptr); // nullptr = 填到树的顶层
    m_summaryLabel->setText(QStringLiteral("正在读取…"));
    m_worker->requestSftpList(m_currentPath);
    rebuildBreadcrumb();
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
        m_summaryLabel->setText(
            QStringLiteral("%1 项 · %2")
                .arg(sorted.size())
                .arg(QLocale().formattedDataSize(static_cast<qint64>(totalBytes), 1,
                                                  QLocale::DataSizeTraditionalFormat)));
    } else {
        // 先把占位子项清掉再填真内容。
        parent->takeChildren();
        parent->addChildren(children);
        parent->setData(0, kPlaceholderRole, false);
    }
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

    // 菜单项按设计稿 9a "04 文件右键菜单" 那一节。设计稿里去掉了「终端」这一
    // 项，但保留了"在终端中进入"这个动作（在"其他"下）——因为树里双击目录
    // 明确约定**不**往终端敲 cd，需要一个显式入口。
    QMenu menu(this);
    connect(menu.addAction(QStringLiteral("刷新")), &QAction::triggered, this, [this, item, path, isDir]() {
        if (item == nullptr || !isDir) {
            navigateTo(m_currentPath);
            return;
        }
        item->takeChildren();
        item->setData(0, kPlaceholderRole, true);
        item->addChild(new QTreeWidgetItem(QStringList{QStringLiteral("…")}));
        m_pendingList.insert(path, item);
        m_worker->requestSftpList(path);
    });

    if (isDir) {
        connect(menu.addAction(QStringLiteral("在此打开")), &QAction::triggered, this,
                [this, path]() { navigateTo(path); });
        connect(menu.addAction(QStringLiteral("在终端中进入")), &QAction::triggered, this,
                [this, path]() { emit terminalCdRequested(path); });
    }

    menu.addSeparator();
    connect(menu.addAction(QStringLiteral("复制路径")), &QAction::triggered, this,
            [path]() { QApplication::clipboard()->setText(path); });

    // 上传/下载/新建/重命名/删除还没做——这一轮先把浏览这条路走通。不放灰掉
    // 的占位菜单项：点了没反应比没有更让人困惑。
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}
