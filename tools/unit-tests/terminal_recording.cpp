// 终端会话录制的界面链路（P2-2）：LocalTerminalSession 开录制 → 终端输出
// 被写进 .cast → 停止后 RecordingStore 能列出。
//
// 跑法：
//   tools/build_against_app.sh tools/unit-tests/terminal_recording.cpp /tmp/terminal_recording
//   QT_QPA_PLATFORM=offscreen /tmp/terminal_recording
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPointer>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>
#include <functional>

#include "core/recordingstore.h"
#include "terminal/experimental/termwidget.h"
#include "terminal/localterminalsession.h"

namespace
{
int g_failures = 0;
void check(bool ok, const QString &what, const QString &detail = QString())
{
    std::printf("%s %s%s\n", ok ? "[通过]" : "[失败]", qPrintable(what),
                detail.isEmpty() ? "" : qPrintable(QStringLiteral("（%1）").arg(detail)));
    std::fflush(stdout);
    if (!ok)
        ++g_failures;
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (pred())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    return pred();
}
} // namespace

int main(int argc, char **argv)
{
    QTemporaryDir data;
    qputenv("XDG_DATA_HOME", data.path().toUtf8());
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("TatoTerm");
    QCoreApplication::setApplicationName("TatoTerm");
    QSettings().setValue(QStringLiteral("recordings/warned"), true);

    LocalTerminalSession session(nullptr, nullptr);
    session.resize(900, 600);
    session.show();
    auto *term = session.findChild<TermWidget *>();
    check(term != nullptr, QStringLiteral("找到终端控件"));
    check(waitUntil([&] { return term != nullptr && !term->debugScreenText().isEmpty(); }, 8000),
          QStringLiteral("shell 有提示符"));

    session.toggleRecording();
    check(session.isRecording(), QStringLiteral("开始录制"));
    session.insertCommandText(QStringLiteral("echo REC-E2E-OK"));
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(term, &press);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(term, &release);
    check(waitUntil([&] { return term->debugScreenText().contains(QStringLiteral("REC-E2E-OK")); }, 8000),
          QStringLiteral("命令输出出现"));

    // 停止时会弹"录制已保存"信息框；用定时器在嵌套事件循环里关掉它。
    QPointer<QMessageBox> box;
    QTimer::singleShot(150, [&box]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *message = qobject_cast<QMessageBox *>(widget)) {
                box = message;
                message->accept();
            }
        }
    });
    session.toggleRecording();
    check(!session.isRecording(), QStringLiteral("停止录制"));

    const QVector<RecordingEntry> entries = RecordingStore::list(RecordingStore::defaultDirectory());
    check(entries.size() == 1, QStringLiteral("录制列表有一条"), QString::number(entries.size()));
    if (entries.size() == 1) {
        QFile cast(entries.first().filePath);
        check(cast.open(QIODevice::ReadOnly), QStringLiteral("能打开 cast"));
        const QByteArray content = cast.readAll();
        check(content.contains("REC-E2E-OK"), QStringLiteral("cast 含命令输出"));
        check(content.startsWith("{\"env\""), QStringLiteral("cast 第一行是 JSON header"),
              QString::fromUtf8(content.left(30)));
        check(entries.first().finished, QStringLiteral("metadata 标记完成"));
    }

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
