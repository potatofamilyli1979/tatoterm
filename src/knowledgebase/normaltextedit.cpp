#include "knowledgebase/normaltextedit.h"
#include "knowledgebase/codehighlighter.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextImageFormat>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QPainter>
#include <QSignalBlocker>
#include <QTextTable>
#include <QTextTableCell>
#include <QTextTableCellFormat>
#include <QTextTableFormat>
#include <QAbstractTextDocumentLayout>
#include <QScrollBar>
#include <QPaintEvent>
#include <QMenu>
#include <QList>
#include <QMimeData>
#include <QToolTip>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>

#include "style/theme.h"

// 移植自 /home/david/MdNote/src/NormalTextEdit.cpp，逻辑跟原版一致；跟原版的
// 差异集中标注在下面几处注释里(取色换成 theme::、菜单不再手动拼样式表、
// insertFromMimeData() 新增 hasUrls() 分支处理拖拽)。

namespace
{
// 去掉浏览器/office 应用粘贴板 HTML 里的表现层噪音(内联样式/<style>/<script>/
// 字体/颜色/尺寸/对齐属性)，保留结构(标题/加粗斜体/链接/列表/表格)——不是真正
// 的 HTML 净化器(不检查标签闭合，不涉及 XSS，因为这段内容只会喂给
// QTextDocument::setHtml()，不会被执行)，够用来防止粘贴进来的页面自带样式跟
// 应用主题打架就行。
QString sanitizeHtml(QString html)
{
    static const QRegularExpression styleBlock(QStringLiteral("<style[^>]*>.*?</style>"),
                                                 QRegularExpression::CaseInsensitiveOption |
                                                     QRegularExpression::DotMatchesEverythingOption);
    html.remove(styleBlock);

    static const QRegularExpression scriptBlock(QStringLiteral("<script[^>]*>.*?</script>"),
                                                  QRegularExpression::CaseInsensitiveOption |
                                                      QRegularExpression::DotMatchesEverythingOption);
    html.remove(scriptBlock);

    static const QRegularExpression comment(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
    html.remove(comment);

    static const QRegularExpression fontTag(QStringLiteral("</?font[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    html.remove(fontTag);

    static const QRegularExpression presentationalAttr(
        QStringLiteral("\\s(?:style|class|bgcolor|color|face|size|align|valign|"
                       "width|height|border|cellpadding|cellspacing)\\s*=\\s*(\"[^\"]*\"|'[^']*')"),
        QRegularExpression::CaseInsensitiveOption);
    html.remove(presentationalAttr);

    return html;
}

QImage placeholderImage()
{
    QImage img(120, 60, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setPen(QColor(128, 128, 128, 160));
    p.drawRect(0, 0, img.width() - 1, img.height() - 1);
    p.drawText(img.rect(), Qt::AlignCenter, QStringLiteral("..."));
    return img;
}

const QStringList &imageExtensions()
{
    static const QStringList exts = {QStringLiteral("png"),  QStringLiteral("jpg"),  QStringLiteral("jpeg"),
                                      QStringLiteral("gif"),  QStringLiteral("bmp"),  QStringLiteral("webp")};
    return exts;
}
} // namespace

NormalTextEdit::NormalTextEdit(QWidget *parent) : QTextEdit(parent), m_network(new QNetworkAccessManager(this))
{
    setMouseTracking(true);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setLineWrapMode(QTextEdit::WidgetWidth);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

void NormalTextEdit::insertFromMimeData(const QMimeData *source)
{
    if (source->hasImage()) {
        const QImage image = qvariant_cast<QImage>(source->imageData());
        if (!image.isNull()) {
            Q_EMIT imagePasted(image);
            return;
        }
    }

    // 拖拽本地图片文件进来——mdnote 原版没有拖拽支持，这是设计稿明确要求的
    // "粘贴或拖入"里"拖入"那一半，这轮新加的。QTextEdit 的默认拖放处理最终也是
    // 走 insertFromMimeData()，跟粘贴共用同一个入口，不需要单独重写
    // dragEnterEvent()/dropEvent()。复用 imagePasted 信号而不是新开一个——对
    // KbEditorView 来说"存文件+插入"这步逻辑跟粘贴完全一样，不用区分来源。
    if (source->hasUrls()) {
        for (const QUrl &url : source->urls()) {
            if (!url.isLocalFile())
                continue;
            const QString path = url.toLocalFile();
            if (!imageExtensions().contains(QFileInfo(path).suffix().toLower()))
                continue;
            const QImage image(path);
            if (!image.isNull()) {
                Q_EMIT imagePasted(image);
                return;
            }
        }
    }

    if (source->hasHtml()) {
        insertHtml(sanitizeHtml(source->html()));
        Q_EMIT richContentPasted();
        return;
    }
    if (source->hasText()) {
        insertPlainText(source->text());
        return;
    }

    QToolTip::showText(mapToGlobal(cursorRect().center()), tr("这种格式不支持粘贴"), this, rect(), 2000);
}

QVariant NormalTextEdit::loadResource(int type, const QUrl &url)
{
    if (type == QTextDocument::ImageResource && (url.scheme() == QStringLiteral("http") || url.scheme() == QStringLiteral("https"))) {
        auto it = m_imageCache.constFind(url);
        if (it != m_imageCache.constEnd())
            return *it;

        if (!m_pendingRequests.contains(url)) {
            m_pendingRequests.insert(url);
            QNetworkReply *reply = m_network->get(QNetworkRequest(url));
            connect(reply, &QNetworkReply::finished, this, [this, url, reply] {
                reply->deleteLater();
                m_pendingRequests.remove(url);
                QImage image;
                if (reply->error() == QNetworkReply::NoError)
                    image.loadFromData(reply->readAll());
                if (image.isNull())
                    return;
                m_imageCache.insert(url, image);
                document()->addResource(QTextDocument::ImageResource, url, image);
                rescaleImages();
                document()->markContentsDirty(0, document()->characterCount());
            });
        }
        return placeholderImage();
    }

    // 相对路径的本地图片(贴图存下来的引用，形如 "attachments/<docId>/xxx.png")
    // ——Qt 默认的 loadResource() 实现在 name.toLocalFile() 为空时会直接把
    // name.toString() 当文件名交给 QFile/QImage,相对路径就会被解释成"相对于
    // 进程当前工作目录",不是我们想要的"相对于知识库根目录"。这里在真正落到
    // 默认实现之前,把相对路径拼成绝对路径再交给基类,行为上跟原本"本地绝对
    // 路径直接原样交给 Qt 默认实现"一致，只是多了一步拼接。
    if (type == QTextDocument::ImageResource) {
        const QString raw = url.toString();
        if (!raw.isEmpty() && url.scheme().isEmpty() && !QDir::isAbsolutePath(raw) && !m_resourceBaseDir.isEmpty()) {
            const QString absolutePath = QDir(m_resourceBaseDir).filePath(raw);
            return QTextEdit::loadResource(type, QUrl::fromLocalFile(absolutePath));
        }
    }

    return QTextEdit::loadResource(type, url);
}

void NormalTextEdit::rescaleImages()
{
    const qreal maxWidth = viewport()->width() - 2 * document()->documentMargin();
    if (maxWidth <= 0)
        return;

    QTextDocument *doc = document();

    struct Resize
    {
        int position;
        int length;
        QTextImageFormat format;
    };
    QList<Resize> pending;

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid() || !fragment.charFormat().isImageFormat())
                continue;

            QTextImageFormat imgFmt = fragment.charFormat().toImageFormat();
            const QImage image = doc->resource(QTextDocument::ImageResource, QUrl(imgFmt.name())).value<QImage>();
            const qreal naturalWidth = !image.isNull() ? image.width() : imgFmt.width();
            const qreal naturalHeight = !image.isNull() ? image.height() : imgFmt.height();
            if (naturalWidth <= 0 || naturalHeight <= 0)
                continue;

            qreal targetWidth = naturalWidth;
            qreal targetHeight = naturalHeight;
            if (naturalWidth > maxWidth) {
                targetWidth = maxWidth;
                targetHeight = naturalHeight * (maxWidth / naturalWidth);
            }
            if (qFuzzyCompare(imgFmt.width(), targetWidth) && qFuzzyCompare(imgFmt.height(), targetHeight))
                continue;

            imgFmt.setWidth(targetWidth);
            imgFmt.setHeight(targetHeight);
            pending.append({fragment.position(), fragment.length(), imgFmt});
        }
    }

    if (pending.isEmpty())
        return;

    const QSignalBlocker blocker(this);
    for (const Resize &resize : std::as_const(pending)) {
        QTextCursor cursor(doc);
        cursor.setPosition(resize.position);
        cursor.setPosition(resize.position + resize.length, QTextCursor::KeepAnchor);
        cursor.setCharFormat(resize.format);
    }
}

void NormalTextEdit::resizeEvent(QResizeEvent *event)
{
    QTextEdit::resizeEvent(event);
    rescaleImages();
}

void NormalTextEdit::paintEvent(QPaintEvent *event)
{
    QTextDocument *doc = document();
    QAbstractTextDocumentLayout *layout = doc->documentLayout();
    const int yOffset = verticalScrollBar()->value();
    const QRect visible = event->rect();

    // 代码块的底色框要画在文字下面，所以在 QTextEdit 自己的 paintEvent()(把
    // 文字画上去)之前先跑一遍；引用条/标题分隔线可以事后画，跟文字本身不会
    // 叠在一起。
    {
        QPainter painter(viewport());
        const qreal boxLeft = doc->documentMargin() - 4;
        const qreal boxRight = viewport()->width() - doc->documentMargin() + 4;

        bool inRun = false;
        qreal runTop = 0;
        qreal runBottom = 0;
        auto flushRun = [&] {
            if (!inRun)
                return;
            const QRectF box(boxLeft, runTop - CodeBlockChrome::kVerticalPadding, boxRight - boxLeft,
                              (runBottom - runTop) + 2 * CodeBlockChrome::kVerticalPadding);
            if (box.bottom() >= visible.top() && box.top() <= visible.bottom())
                painter.fillRect(box, CodeBlockChrome::kBackground);
            inRun = false;
        };

        for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
            const bool isCode = block.blockFormat().property(CodeHighlighter::kLanguageProperty).isValid();
            if (!isCode) {
                flushRun();
                continue;
            }
            QRectF rect = layout->blockBoundingRect(block);
            rect.translate(0, -yOffset);
            if (!inRun) {
                inRun = true;
                runTop = rect.top();
            }
            runBottom = rect.bottom();
        }
        flushRun();
    }

    QTextEdit::paintEvent(event);

    QPainter painter(viewport());
    const QColor quoteBarColor = theme::accent();
    // hr/标题下划线用 dividerColor()，会跟着深浅色主题自动变——每次 paintEvent
    // 都重新读，不用额外包 theme::styleDynamic()。
    const QColor hrColor = theme::dividerColor();

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        const QTextBlockFormat bfmt = block.blockFormat();
        const int quoteLevel = bfmt.intProperty(QTextFormat::BlockQuoteLevel);
        const int headingLevel = bfmt.headingLevel();
        const bool isRule = bfmt.hasProperty(QTextFormat::BlockTrailingHorizontalRulerWidth);
        if (quoteLevel <= 0 && (headingLevel <= 0 || headingLevel > 2) && !isRule)
            continue;

        QRectF rect = layout->blockBoundingRect(block);
        rect.translate(0, -yOffset);
        if (rect.bottom() < visible.top() || rect.top() > visible.bottom())
            continue;

        if (isRule) {
            const qreal ruleY = rect.top() + rect.height() / 2.0;
            painter.fillRect(QRectF(doc->documentMargin(), ruleY - 1, viewport()->width() - 2 * doc->documentMargin(), 2.0),
                              hrColor);
        } else if (quoteLevel > 0) {
            const qreal barX = qMax(doc->documentMargin() + bfmt.leftMargin() - 14.0, 2.0);
            painter.fillRect(QRectF(barX, rect.top() + 1, 3.0, rect.height() - 2), quoteBarColor);
        } else {
            const qreal ruleY = rect.bottom() - 1;
            painter.fillRect(QRectF(doc->documentMargin(), ruleY, viewport()->width() - 2 * doc->documentMargin(), 1.0),
                              hrColor);
        }
    }
}

void NormalTextEdit::restyleTable(QTextTable *table)
{
    QTextTableFormat tableFmt = table->format();
    tableFmt.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    table->setFormat(tableFmt);

    const QColor altColor(128, 128, 128, 30);
    const QColor headerColor(90, 140, 200, 55);
    const QColor accentColor(90, 140, 200, 220);

    for (int row = 0; row < table->rows(); ++row) {
        for (int col = 0; col < table->columns(); ++col) {
            QTextTableCell cell = table->cellAt(row, col);
            QTextTableCellFormat cellFmt = cell.format().toTableCellFormat();
            if (row == 0) {
                cellFmt.setBackground(headerColor);
                cellFmt.setFontWeight(QFont::DemiBold);
                cellFmt.setTopBorder(2.0);
                cellFmt.setTopBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                cellFmt.setTopBorderBrush(accentColor);
            } else {
                cellFmt.setFontWeight(QFont::Normal);
                cellFmt.setBackground(row % 2 == 0 ? QBrush(altColor) : QBrush(Qt::NoBrush));
                cellFmt.setTopBorder(0.0);
            }
            cell.setFormat(cellFmt);
        }
    }
}

void NormalTextEdit::mouseMoveEvent(QMouseEvent *event)
{
    const bool overLink = (event->modifiers() & Qt::ControlModifier) && !anchorAt(event->pos()).isEmpty();
    viewport()->setCursor(overLink ? Qt::PointingHandCursor : Qt::IBeamCursor);
    setToolTip(overLink ? anchorAt(event->pos()) : QString());
    QTextEdit::mouseMoveEvent(event);
}

void NormalTextEdit::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        const QString href = anchorAt(event->pos());
        if (!href.isEmpty()) {
            QDesktopServices::openUrl(QUrl(href));
            return;
        }
    }
    QTextEdit::mouseReleaseEvent(event);
}

void NormalTextEdit::setContextMenuBuilder(ContextMenuBuilder builder)
{
    m_menuBuilder = std::move(builder);
}

void NormalTextEdit::setResourceBaseDir(const QString &dir)
{
    m_resourceBaseDir = dir;
}

void NormalTextEdit::contextMenuEvent(QContextMenuEvent *event)
{
    if (!textCursor().hasSelection())
        setTextCursor(cursorForPosition(event->pos()));
    QTextTable *table = textCursor().currentTable();

    // createStandardContextMenu() 自带剪切/复制/粘贴/撤销/重做/全选，状态也是
    // 对的，下面只管往后面追加。样式交给全局 QSS 的 QMenu 规则，不用像 mdnote
    // 那样手动拼一份菜单专属样式表。
    QMenu *menu = createStandardContextMenu(event->pos());
    menu->addSeparator();
    if (m_menuBuilder)
        m_menuBuilder(menu);
    if (table) {
        QMenu *tableMenu = menu->addMenu(tr("表格"));
        buildTableMenu(tableMenu, table);
    }
    menu->exec(event->globalPos());
    menu->deleteLater();
}

void NormalTextEdit::buildTableMenu(QMenu *menu, QTextTable *table)
{
    const QTextTableCell cell = table->cellAt(textCursor());
    const int row = cell.row();
    const int col = cell.column();

    QAction *insertRowAbove = menu->addAction(tr("在上方插入行"));
    QAction *insertRowBelow = menu->addAction(tr("在下方插入行"));
    QAction *insertColLeft = menu->addAction(tr("在左侧插入列"));
    QAction *insertColRight = menu->addAction(tr("在右侧插入列"));
    menu->addSeparator();
    QAction *deleteRow = menu->addAction(tr("删除行"));
    deleteRow->setEnabled(table->rows() > 1);
    QAction *deleteCol = menu->addAction(tr("删除列"));
    deleteCol->setEnabled(table->columns() > 1);
    menu->addSeparator();
    QAction *deleteTable = menu->addAction(tr("删除表格"));

    connect(insertRowAbove, &QAction::triggered, this, [this, table, row] {
        table->insertRows(row, 1);
        restyleTable(table);
    });
    connect(insertRowBelow, &QAction::triggered, this, [this, table, row] {
        table->insertRows(row + 1, 1);
        restyleTable(table);
    });
    connect(insertColLeft, &QAction::triggered, this, [this, table, col] {
        table->insertColumns(col, 1);
        restyleTable(table);
    });
    connect(insertColRight, &QAction::triggered, this, [this, table, col] {
        table->insertColumns(col + 1, 1);
        restyleTable(table);
    });
    connect(deleteRow, &QAction::triggered, this, [this, table, row] {
        table->removeRows(row, 1);
        restyleTable(table);
    });
    connect(deleteCol, &QAction::triggered, this, [this, table, col] {
        table->removeColumns(col, 1);
        restyleTable(table);
    });
    connect(deleteTable, &QAction::triggered, this, [this, table] {
        QTextCursor removeCursor(document());
        removeCursor.setPosition(table->firstPosition() - 1);
        removeCursor.setPosition(table->lastPosition() + 1, QTextCursor::KeepAnchor);
        removeCursor.removeSelectedText();
    });
}
