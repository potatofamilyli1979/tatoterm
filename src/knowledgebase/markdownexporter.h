#pragma once

class QTextDocument;
class QString;

// 把 QTextDocument 直接序列化成 GFM markdown——不走 HTML 中转、不依赖外部工具，
// 移植自 /home/david/MdNote/src/MarkdownExporter.{h,cpp}(纯 QTextDocument 操作，
// 零 app-shell 耦合，逐字搬过来)。普通模式每次保存都要走这个，不能用
// QTextDocument::toMarkdown()——mdnote 不用它是因为有真实 Qt bug(代码块紧跟着
// 表格时会 corrupt)，这里延续同样的规避。
QString exportMarkdown(const QTextDocument *doc);
