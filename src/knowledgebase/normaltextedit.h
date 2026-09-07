#pragma once

#include <QTextEdit>
#include <QHash>
#include <QSet>
#include <QImage>
#include <functional>

class QNetworkAccessManager;
class QMenu;
class QTextTable;

// 知识库"普通"(所见即所得)模式的编辑面——移植自
// /home/david/MdNote/src/NormalTextEdit.{h,cpp}。跟 mdnote 原版的差异：
// contextMenuEvent() 不再手动拼一份菜单专属样式表(setContentIsDark()/
// styleContextMenu() 那套)，TatoTerm 的全局 QSS 本来就有 QMenu 规则，直接吃现成
// 的就行，不需要这层。其余(异步 http(s) 图片加载、Ctrl+click 开链接、图片粘贴、
// 代码块/引用/标题的 paintEvent 叠加绘制、表格右键菜单)原样保留。
class NormalTextEdit : public QTextEdit
{
    Q_OBJECT

public:
    explicit NormalTextEdit(QWidget *parent = nullptr);

    // 把所有行内图片按视口宽度等比缩放，避免宽图撑出横向滚动条。加载完新内容、
    // 视口 resize、异步图片到达后都要调一次。
    void rescaleImages();

    // 隔行底色，新插入的表格/从文件加载的表格/右键菜单加减行列之后都要重新
    // 调一次(加减行列会打乱奇偶)。
    void restyleTable(QTextTable *table);

    // 让外部(KbEditorView，持有格式化/插入相关的高层 action)往这个 widget 自己
    // 建的右键菜单里加条目，NormalTextEdit 不需要知道 KbEditorView 的存在。
    using ContextMenuBuilder = std::function<void(QMenu *)>;
    void setContextMenuBuilder(ContextMenuBuilder builder);

    // 图片相对路径(如 "attachments/<docId>/pasted-xxx.png")解析用的根目录——
    // KbEditorView 在 openDocument()/clearDocument() 时告知，通常就是
    // KbDocumentStore::rootDir()。NormalTextEdit 本身不认识"文档"这个概念，
    // 只知道"拼相对路径要用的一个目录"。
    void setResourceBaseDir(const QString &dir);

Q_SIGNALS:
    // 剪贴板里的原始图片要先落盘成文件才能变成真正的 QTextImageFormat 引用——
    // KbEditorView 知道当前文档该存到哪个 attachments 目录，由它来存文件+真正
    // 调 cursor.insertImage()。
    void imagePasted(const QImage &image);
    // 粘贴 HTML 落地的内容还没走过 KbEditorView 的后处理(代码块/表格/标题样式)，
    // KbEditorView 收到这个信号后要重新跑一遍那套后处理，让粘贴进来的表格/
    // 围栏代码块也套上跟从文件加载一样的样式。
    void richContentPasted();

protected:
    QVariant loadResource(int type, const QUrl &url) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    // 画两样 QTextBlockFormat 本身没有对应属性的装饰：引用块左侧的强调竖条，
    // H1/H2 下方的细分隔线——纯粹是画在正常文字排版之上的叠加层，不碰文档
    // 本身，不会影响编辑或 markdown 导出。
    void paintEvent(QPaintEvent *event) override;

private:
    void buildTableMenu(QMenu *menu, QTextTable *table);

    QNetworkAccessManager *m_network;
    QHash<QUrl, QImage> m_imageCache;
    QSet<QUrl> m_pendingRequests;
    ContextMenuBuilder m_menuBuilder;
    QString m_resourceBaseDir;
};
