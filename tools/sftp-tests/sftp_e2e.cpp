// SFTP 端到端：真实的 SshWorker + 真实的 SftpPanel，连一个私有的测试 sshd
// （由 run_sftp_e2e.sh 用临时 host key / authorized_keys 拉起来，非 root，
// 不动系统 sshd 和用户的 ~/.ssh）。
//
// 这里验的是**真窗口、真连接**下才会暴露的东西：队列快照的先后顺序、进度
// 信号带的 itemId 能不能对上队列行、断点续传是不是真的从非零偏移接着写、
// 编辑副本保存后是不是真的回传到同一个远端路径、远端被别人改过时是不是
// 拒绝覆盖。纯函数那部分在 tools/unit-tests/sftp_resume_journal.cpp。
//
// 跑法（**不要**自己拼参数，脚本负责起 sshd 和隔离 HOME）：
//   tools/build_against_app.sh tools/sftp-tests/sftp_e2e.cpp /tmp/sftp_e2e
//   tools/sftp-tests/run_sftp_e2e.sh
//
// 参数：<port> <user> <clientKey> <remoteRoot>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMimeData>
#include <QThread>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>

#include <cstdio>
#include <functional>

#include "ssh/sftppanel.h"
#include "ssh/sftpresumejournal.h"
#include "ssh/sshworker.h"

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

// 等一个条件成立。worker 的信号是跨线程队列连接，必须让事件循环转起来才能
// 收到——在这里 sleep 死等会永远等不到。
bool waitUntil(const std::function<bool()> &pred, int timeoutMs, const QString &what)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (pred())
            return true;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(5);
    }
    if (pred())
        return true;
    std::printf("  [超时] %s（%d ms）\n", qPrintable(what), timeoutMs);
    std::fflush(stdout);
    return false;
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
}

bool appendFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Append) && file.write(data) == data.size();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

// 逐字节比两个文件。大文件不整块读进内存，免得测试自己先把内存吃满。
bool filesEqual(const QString &a, const QString &b)
{
    if (QFileInfo(a).size() != QFileInfo(b).size())
        return false;
    QFile fa(a);
    QFile fb(b);
    if (!fa.open(QIODevice::ReadOnly) || !fb.open(QIODevice::ReadOnly))
        return false;
    while (!fa.atEnd()) {
        const QByteArray ca = fa.read(1 << 20);
        const QByteArray cb = fb.read(1 << 20);
        if (ca != cb)
            return false;
    }
    return true;
}

// 生成一份内容可分辨的大文件：每个字节都跟偏移有关，续传如果从错误的位置
// 接着写，结果一定对不上（全填 'x' 的话错了也看不出来）。
void writePatternFile(const QString &path, int size)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    QByteArray chunk(1 << 20, Qt::Uninitialized);
    quint32 x = 0x12345678u;
    int written = 0;
    while (written < size) {
        const int n = qMin(chunk.size(), size - written);
        for (int i = 0; i < n; ++i) {
            x = x * 1664525u + 1013904223u;
            chunk[i] = static_cast<char>(x >> 24);
        }
        file.write(chunk.constData(), n);
        written += n;
    }
}

struct State
{
    bool connected = false;
    QString error;
    bool finished = false;
    bool finishedOk = false;
    QString finishedMessage;
    SftpTransferQueue queue;
    int queueSignals = 0;

    struct Progress
    {
        QString name;
        int itemId = 0;
        quint64 done = 0;
        quint64 total = 0;
    };
    QVector<Progress> progress;

    struct Completion
    {
        bool ok = false;
        bool upload = true;
        QString remotePath;
        QString localPath;
        QString tag;
        QString message;
        qint64 remoteMtimeSec = 0;
    };
    QVector<Completion> completions;

    void resetTransfer()
    {
        finished = false;
        finishedOk = false;
        finishedMessage.clear();
        queue = SftpTransferQueue{};
        queueSignals = 0;
        progress.clear();
        completions.clear();
    }

    quint64 maxDoneFor(const QString &name) const
    {
        quint64 best = 0;
        for (const Progress &p : progress) {
            if (p.name == name)
                best = qMax(best, p.done);
        }
        return best;
    }

    // 只看**第一次**进度：续传时 startTransfer() 一开始就带着目标端已有的
    // 字节数发一次，这是"确实从中间接着传"最直接的证据。
    quint64 firstDoneFor(const QString &name) const
    {
        for (const Progress &p : progress) {
            if (p.name == name)
                return p.done;
        }
        return 0;
    }

    bool hasCompletion(const QString &prefix) const
    {
        for (const Completion &c : completions) {
            if (c.tag.startsWith(prefix))
                return true;
        }
        return false;
    }

    Completion lastCompletion(const QString &prefix) const
    {
        for (int i = completions.size() - 1; i >= 0; --i) {
            if (completions.at(i).tag.startsWith(prefix))
                return completions.at(i);
        }
        return Completion{};
    }

    bool hasResumedQueueItem(const QString &remotePath) const
    {
        for (const SftpTransferItem &item : queue.items) {
            if (item.remotePath == remotePath && item.resumedFrom > 0)
                return true;
        }
        return false;
    }
};

bool journalHasRecord(const QString &remotePath, quint64 *partial = nullptr)
{
    SftpResumeJournal journal; // 默认路径；测试进程的 XDG_DATA_HOME 已被脚本隔离
    for (const SftpResumeRecord &record : journal.records()) {
        if (record.remotePath != remotePath)
            continue;
        if (partial != nullptr)
            *partial = record.partialBytes;
        return true;
    }
    return false;
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("TatoTerm"));
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTerm"));

    if (argc < 5) {
        std::printf("用法: %s <port> <user> <clientKey> <remoteRoot>\n", argv[0]);
        return 2;
    }
    const quint16 port = static_cast<quint16>(QByteArray(argv[1]).toUShort());
    const QString user = QString::fromLocal8Bit(argv[2]);
    const QString clientKey = QString::fromLocal8Bit(argv[3]);
    const QString remoteRoot = QString::fromLocal8Bit(argv[4]);

    if (!QDir().mkpath(remoteRoot)) {
        std::printf("建不了远端根目录 %s\n", qPrintable(remoteRoot));
        return 2;
    }
    QTemporaryDir localTmp(QDir::tempPath() + QStringLiteral("/tatoterm-sftp-e2e-local-XXXXXX"));
    if (!localTmp.isValid()) {
        std::printf("建不了本地临时目录\n");
        return 2;
    }

    SshWorker::ConnectParams params;
    params.host = QStringLiteral("127.0.0.1");
    params.port = port;
    params.username = user;
    params.privateKeyPath = clientKey;
    params.cols = 80;
    params.rows = 24;

    State state;
    SshWorker worker(params);
    QObject::connect(&worker, &SshWorker::connected, &app, [&state]() { state.connected = true; });
    QObject::connect(&worker, &SshWorker::errorOccurred, &app,
                     [&state](const QString &message) { state.error = message; });
    // 私有 sshd 的 host key 每次都是新的：接受这一次，但**不记住**（remember
    // = false），不会往任何 known_hosts 里写东西。
    QObject::connect(&worker, &SshWorker::hostKeyConfirmationNeeded, &app,
                     [&worker](SshWorker::HostKeyStatus, const QString &) {
                         worker.answerHostKey(true, false);
                     });
    QObject::connect(&worker, &SshWorker::sftpTransferFinished, &app,
                     [&state](bool ok, const QString &message) {
                         state.finished = true;
                         state.finishedOk = ok;
                         state.finishedMessage = message;
                     });
    QObject::connect(&worker, &SshWorker::sftpTransferQueue, &app,
                     [&state](const SftpTransferQueue &queue) {
                         state.queue = queue;
                         ++state.queueSignals;
                     });
    QObject::connect(&worker, &SshWorker::sftpTransferProgress, &app,
                     [&state](bool, const QString &name, quint64 done, quint64 total, double, int, int itemId) {
                         state.progress.append({name, itemId, done, total});
                     });
    QObject::connect(&worker, &SshWorker::sftpTransferCompleted, &app,
                     [&state](bool ok, bool upload, const QString &remotePath, const QString &localPath,
                              const QString &tag, const QString &message, qint64 mtime) {
                         state.completions.append({ok, upload, remotePath, localPath, tag, message, mtime});
                     });

    worker.start();
    if (!waitUntil([&] { return state.connected || !state.error.isEmpty(); }, 15000,
                   QStringLiteral("连接测试 sshd"))) {
        std::printf("连接超时\n");
        return 1;
    }
    if (!state.connected) {
        std::printf("连接失败：%s\n", qPrintable(state.error));
        return 1;
    }
    check(true, QStringLiteral("连上测试 sshd"));

    // ── 1. 队列 / 进度 / 基本上传 ──
    {
        const QString local = localTmp.filePath(QStringLiteral("hello.txt"));
        const QByteArray content = QByteArrayLiteral("hello sftp 你好\n");
        check(writeFile(local, content), QStringLiteral("准备本地文件"));
        state.resetTransfer();
        worker.requestSftpUpload(local, remoteRoot, false);
        check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("上传完成")),
              QStringLiteral("上传完成信号"));
        check(state.finishedOk, QStringLiteral("上传成功"), state.finishedMessage);
        check(readFile(QDir(remoteRoot).filePath(QStringLiteral("hello.txt"))) == content,
              QStringLiteral("远端文件内容逐字节一致"));
        check(state.queueSignals >= 2, QStringLiteral("传输队列发过快照"),
              QStringLiteral("%1 次").arg(state.queueSignals));
        bool doneItem = false;
        for (const SftpTransferItem &item : state.queue.items) {
            if (item.name == QStringLiteral("hello.txt") && item.state == SftpTransferItem::State::Done)
                doneItem = true;
        }
        check(doneItem, QStringLiteral("队列里这一项最终是「完成」"));
        check(!state.progress.isEmpty(), QStringLiteral("收到过进度信号"));
        check(!journalHasRecord(QDir(remoteRoot).filePath(QStringLiteral("hello.txt"))),
              QStringLiteral("成功后续传账本里没有残留记录"));
    }

    // ── 2. 下载 ──
    {
        const QString dlDir = localTmp.filePath(QStringLiteral("downloads"));
        QDir().mkpath(dlDir);
        state.resetTransfer();
        worker.requestSftpDownload(QDir(remoteRoot).filePath(QStringLiteral("hello.txt")), dlDir, false);
        check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("下载完成")),
              QStringLiteral("下载完成信号"));
        check(state.finishedOk, QStringLiteral("下载成功"), state.finishedMessage);
        check(readFile(QDir(dlDir).filePath(QStringLiteral("hello.txt")))
                  == QByteArrayLiteral("hello sftp 你好\n"),
              QStringLiteral("下载内容正确"));
    }

    // ── 3. 递归上传：队列里每一项都要出现 ──
    {
        const QString tree = localTmp.filePath(QStringLiteral("tree"));
        QDir().mkpath(tree + QStringLiteral("/sub"));
        check(writeFile(tree + QStringLiteral("/a.txt"), "A") && writeFile(tree + QStringLiteral("/b.txt"), "B")
                  && writeFile(tree + QStringLiteral("/sub/c.txt"), "C"),
              QStringLiteral("准备上传目录"));
        state.resetTransfer();
        worker.requestSftpUpload(tree, remoteRoot, true);
        check(waitUntil([&] { return state.finished; }, 20000, QStringLiteral("目录上传完成")),
              QStringLiteral("目录上传完成信号"));
        check(state.finishedOk, QStringLiteral("目录上传成功"), state.finishedMessage);
        const QString remoteTree = QDir(remoteRoot).filePath(QStringLiteral("tree"));
        check(readFile(remoteTree + QStringLiteral("/a.txt")) == "A"
                  && readFile(remoteTree + QStringLiteral("/b.txt")) == "B"
                  && readFile(remoteTree + QStringLiteral("/sub/c.txt")) == "C",
              QStringLiteral("目录里的三层文件都到了远端"));
        int doneCount = 0;
        for (const SftpTransferItem &item : state.queue.items) {
            if (item.state == SftpTransferItem::State::Done)
                ++doneCount;
        }
        check(doneCount >= 3, QStringLiteral("队列快照包含目录里的每个文件"),
              QStringLiteral("完成项 %1").arg(doneCount));
    }

    // ── 4. 断点续传（上传）──
    {
        const QString local = localTmp.filePath(QStringLiteral("resume-up.bin"));
        const int bigSize = 96 * 1024 * 1024;
        writePatternFile(local, bigSize);
        const QString remote = QDir(remoteRoot).filePath(QStringLiteral("resume-up.bin"));

        state.resetTransfer();
        worker.requestSftpUpload(local, remoteRoot, false);
        const bool reached = waitUntil([&] { return state.maxDoneFor(QStringLiteral("resume-up.bin")) >= 4ull * 1024 * 1024; },
                                       30000, QStringLiteral("上传推进到 4MB"));
        check(reached, QStringLiteral("大文件上传推进到 4MB"));
        worker.cancelSftpTransfers();
        check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("取消后收尾")),
              QStringLiteral("取消后收到结束信号"));
        check(!state.finishedOk, QStringLiteral("取消被如实报成失败"), state.finishedMessage);
        const qint64 partialSize = QFileInfo(remote).size();
        check(partialSize > 0 && partialSize < bigSize, QStringLiteral("目标端留下了半截文件"),
              QStringLiteral("%1 字节").arg(partialSize));
        quint64 partialBytes = 0;
        const bool journaled = journalHasRecord(remote, &partialBytes);
        check(journaled && partialBytes > 0,
              QStringLiteral("账本记下了中断位置"), QStringLiteral("%1").arg(partialBytes));

        state.resetTransfer();
        worker.requestSftpUpload(local, remoteRoot, false);
        check(waitUntil([&] { return state.finished; }, 90000, QStringLiteral("续传上传完成")),
              QStringLiteral("续传上传完成信号"));
        check(state.finishedOk, QStringLiteral("续传上传成功"), state.finishedMessage);
        check(state.firstDoneFor(QStringLiteral("resume-up.bin")) > 0,
              QStringLiteral("续传从非零偏移开始"),
              QStringLiteral("首条进度 done=%1").arg(state.firstDoneFor(QStringLiteral("resume-up.bin"))));
        check(state.hasResumedQueueItem(remote), QStringLiteral("队列快照带上了 resumedFrom"));
        check(filesEqual(local, remote), QStringLiteral("续传后内容逐字节一致"));
        check(!journalHasRecord(remote), QStringLiteral("续传成功后账本记录被清掉"));
    }

    // ── 5. 断点续传（下载）──
    {
        const QString remote = QDir(remoteRoot).filePath(QStringLiteral("resume-down.bin"));
        const QString source = localTmp.filePath(QStringLiteral("resume-down-source.bin"));
        const int bigSize = 96 * 1024 * 1024;
        writePatternFile(source, bigSize);
        QFile::remove(remote);
        check(QFile::copy(source, remote), QStringLiteral("准备远端大文件"));
        const QString dlDir = localTmp.filePath(QStringLiteral("resume-dl"));
        QDir().mkpath(dlDir);
        const QString local = QDir(dlDir).filePath(QStringLiteral("resume-down.bin"));

        state.resetTransfer();
        worker.requestSftpDownload(remote, dlDir, false);
        const bool reached = waitUntil([&] { return state.maxDoneFor(QStringLiteral("resume-down.bin")) >= 4ull * 1024 * 1024; },
                                       30000, QStringLiteral("下载推进到 4MB"));
        check(reached, QStringLiteral("大文件下载推进到 4MB"));
        worker.cancelSftpTransfers();
        check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("下载取消后收尾")),
              QStringLiteral("下载取消后收到结束信号"));
        check(!state.finishedOk, QStringLiteral("下载取消被如实报成失败"), state.finishedMessage);
        const qint64 partialSize = QFileInfo(local).size();
        check(partialSize > 0 && partialSize < bigSize, QStringLiteral("本地留下了半截文件"),
              QStringLiteral("%1 字节").arg(partialSize));
        quint64 partialBytes = 0;
        const bool journaled = journalHasRecord(remote, &partialBytes);
        check(journaled && partialBytes > 0,
              QStringLiteral("下载账本记下了中断位置"), QStringLiteral("%1").arg(partialBytes));

        state.resetTransfer();
        worker.requestSftpDownload(remote, dlDir, false);
        check(waitUntil([&] { return state.finished; }, 90000, QStringLiteral("续传下载完成")),
              QStringLiteral("续传下载完成信号"));
        check(state.finishedOk, QStringLiteral("续传下载成功"), state.finishedMessage);
        check(state.firstDoneFor(QStringLiteral("resume-down.bin")) > 0,
              QStringLiteral("下载续传从非零偏移开始"),
              QStringLiteral("首条进度 done=%1").arg(state.firstDoneFor(QStringLiteral("resume-down.bin"))));
        check(filesEqual(remote, local), QStringLiteral("下载续传后内容逐字节一致"));
        check(!journalHasRecord(remote), QStringLiteral("下载续传成功后账本记录被清掉"));
    }

    // ── 6. 编辑回传 + 并发保护 ──
    qint64 lastSaveMtime = 0;
    {
        const QString remote = QDir(remoteRoot).filePath(QStringLiteral("edit.txt"));
        const QString local = localTmp.filePath(QStringLiteral("edit-copy.txt"));
        check(writeFile(remote, "v1\n"), QStringLiteral("准备远端编辑文件"));

        state.resetTransfer();
        worker.requestSftpDownloadTo(remote, local, QStringLiteral("edit-dl:test"));
        check(waitUntil([&] { return state.hasCompletion(QStringLiteral("edit-dl:")); }, 15000,
                        QStringLiteral("编辑副本下载完成")),
              QStringLiteral("编辑副本下载完成信号"));
        const State::Completion dl = state.lastCompletion(QStringLiteral("edit-dl:"));
        check(dl.ok && QFileInfo::exists(local), QStringLiteral("编辑副本下载成功"));
        check(dl.remoteMtimeSec > 0, QStringLiteral("下载带回了远端 mtime"),
              QStringLiteral("%1").arg(dl.remoteMtimeSec));

        check(appendFile(local, "v2\n"), QStringLiteral("模拟编辑器保存"));
        state.resetTransfer();
        worker.requestSftpUploadEdit(local, remote, dl.remoteMtimeSec, QStringLiteral("edit-save:test"));
        check(waitUntil([&] { return state.hasCompletion(QStringLiteral("edit-save:")); }, 15000,
                        QStringLiteral("保存回传完成")),
              QStringLiteral("保存回传完成信号"));
        const State::Completion save = state.lastCompletion(QStringLiteral("edit-save:"));
        check(save.ok, QStringLiteral("保存回传成功"), save.message);
        check(readFile(remote) == QByteArrayLiteral("v1\nv2\n"), QStringLiteral("远端内容被保存覆盖"));
        lastSaveMtime = save.remoteMtimeSec;

        // 远端在编辑期间被别人改了：把 mtime 往后拨一下，模拟一次真实的并发
        // 修改（同一秒内写入可能 mtime 不变，那样测不出来）。
        check(appendFile(remote, "external\n"), QStringLiteral("模拟他人在远端修改"));
        QFile remoteFile(remote);
        check(remoteFile.open(QIODevice::ReadWrite)
                  && remoteFile.setFileTime(QDateTime::currentDateTime().addSecs(30),
                                            QFileDevice::FileModificationTime),
              QStringLiteral("把远端 mtime 拨到未来"));
        remoteFile.close();

        state.resetTransfer();
        worker.requestSftpUploadEdit(local, remote, lastSaveMtime, QStringLiteral("edit-save:conflict"));
        check(waitUntil([&] { return state.hasCompletion(QStringLiteral("edit-save:")); }, 15000,
                        QStringLiteral("并发冲突检查完成")),
              QStringLiteral("并发冲突检查有结果"));
        const State::Completion conflict = state.lastCompletion(QStringLiteral("edit-save:"));
        check(!conflict.ok, QStringLiteral("远端被修改过时拒绝覆盖"));
        check(conflict.message.contains(QStringLiteral("修改")), QStringLiteral("失败原因说清了是远端被改过"),
              conflict.message);
        check(readFile(remote) == QByteArrayLiteral("v1\nv2\nexternal\n"),
              QStringLiteral("拒绝覆盖后远端内容原样保留"));
    }

    // ── 7. 面板：队列 UI + 编辑副本保存自动回传 ──
    {
        // 给拖拽上传准备一个真的远端子目录：落点要按光标下面那一行算，
        // 拖到目录上就该进那个目录。
        check(QDir().mkpath(QDir(remoteRoot).filePath(QStringLiteral("dropdir"))),
              QStringLiteral("准备远端 dropdir"));
        SftpPanel panel(&worker);
        panel.resize(360, 560);
        panel.show();
        panel.navigateTo(remoteRoot);
        auto findTreeItem = [&panel](const QString &name) -> QTreeWidgetItem * {
            auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("SftpTree"));
            if (tree == nullptr)
                return nullptr;
            for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                if ((*it)->text(0) == name)
                    return *it;
            }
            return nullptr;
        };
        check(waitUntil([&] { return findTreeItem(QStringLiteral("dropdir")) != nullptr; }, 15000,
                        QStringLiteral("目录树列出 dropdir")),
              QStringLiteral("目录树列出了远端 dropdir"));
        // 上传一笔，让队列 UI 有东西可显示。
        const QString local = localTmp.filePath(QStringLiteral("panel-queue.txt"));
        check(writeFile(local, "panel queue\n"), QStringLiteral("准备面板队列上传文件"));
        state.resetTransfer();
        worker.requestSftpUpload(local, remoteRoot, false);
        check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("面板队列上传完成")),
              QStringLiteral("面板队列上传完成"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);

        auto *queue = panel.findChild<QWidget *>(QStringLiteral("SftpQueue"));
        auto *queueTree = panel.findChild<QTreeWidget *>(QStringLiteral("SftpQueueTree"));
        check(queue != nullptr && queue->isVisible(), QStringLiteral("面板显示了传输队列"));
        check(queueTree != nullptr && queueTree->topLevelItemCount() >= 1,
              QStringLiteral("队列里有行"),
              queueTree ? QStringLiteral("%1 行").arg(queueTree->topLevelItemCount()) : QString());
        bool sawDone = false;
        if (queueTree != nullptr) {
            for (int i = 0; i < queueTree->topLevelItemCount(); ++i) {
                if (queueTree->topLevelItem(i)->text(2) == QStringLiteral("完成"))
                    sawDone = true;
            }
        }
        check(sawDone, QStringLiteral("队列行显示了「完成」"));

        // ── 拖拽上传：不只是看代码里有没有 eventFilter，真的往 viewport 上
        // 发一对 DragEnter/Drop，看文件是不是落到了远端。 ──
        const QString draggedLocal = localTmp.filePath(QStringLiteral("dropped.txt"));
        const QByteArray draggedContent = QByteArrayLiteral("dropped by drag\n");
        check(writeFile(draggedLocal, draggedContent), QStringLiteral("准备拖拽上传的本地文件"));
        auto *fileTree = panel.findChild<QTreeWidget *>(QStringLiteral("SftpTree"));
        check(fileTree != nullptr, QStringLiteral("找到文件树"));
        if (fileTree != nullptr) {
            QMimeData mime;
            mime.setUrls({QUrl::fromLocalFile(draggedLocal)});
            state.resetTransfer();
            // 刚上传完一笔，面板刷新过目录树（异步），等 dropdir 那行重新出现
            // 再算落点。
            check(waitUntil([&] { return findTreeItem(QStringLiteral("dropdir")) != nullptr; }, 10000,
                            QStringLiteral("目录树再次列出 dropdir")),
                  QStringLiteral("刷新后目录树还有 dropdir"));
            QTreeWidgetItem *dropItem = findTreeItem(QStringLiteral("dropdir"));
            check(dropItem != nullptr, QStringLiteral("找到要拖进去的目录行"));
            const QRect rowRect = dropItem != nullptr ? fileTree->visualItemRect(dropItem) : QRect(10, 10, 10, 10);
            const QPoint dropPos = rowRect.center();
            QDragEnterEvent enter(dropPos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(fileTree->viewport(), &enter);
            check(enter.isAccepted(), QStringLiteral("拖入时 viewport 接受了这个 drag"));
            auto *overlay = panel.findChild<QWidget *>(QStringLiteral("SftpDropOverlay"));
            auto *hint = panel.findChild<QLabel *>(QStringLiteral("SftpDropHint"));
            check(overlay != nullptr && overlay->isVisible(), QStringLiteral("拖入时显示整面板高亮"));
            check(hint != nullptr && hint->text().contains(QStringLiteral("dropdir")),
                  QStringLiteral("高亮层写着落点是 dropdir"),
                  hint != nullptr ? hint->text() : QString());
            // 离开 viewport：高亮要收掉，否则拖走之后那块颜色会一直盖着。
            QDragLeaveEvent leave;
            QApplication::sendEvent(fileTree->viewport(), &leave);
            check(overlay != nullptr && !overlay->isVisible(), QStringLiteral("拖出后高亮收掉"));

            QDragEnterEvent enterAgain(dropPos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(fileTree->viewport(), &enterAgain);
            QDropEvent drop(QPointF(dropPos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(fileTree->viewport(), &drop);
            check(drop.isAccepted(), QStringLiteral("放下时 viewport 接受了这个 drop"));
            check(overlay != nullptr && !overlay->isVisible(), QStringLiteral("放下后高亮收掉"));
            check(waitUntil([&] { return state.finished; }, 15000, QStringLiteral("拖拽上传完成")),
                  QStringLiteral("拖拽上传完成信号"));
            check(state.finishedOk, QStringLiteral("拖拽上传成功"), state.finishedMessage);
            check(readFile(QDir(remoteRoot).filePath(QStringLiteral("dropdir/dropped.txt"))) == draggedContent,
                  QStringLiteral("拖到目录行上：文件落进了 dropdir"));
        }

        // 编辑副本：不走系统编辑器（openWithSystemHandler=false），直接改
        // 临时副本，验证面板的 watcher → 防抖 → 回传整条链路。
        const QString remote = QDir(remoteRoot).filePath(QStringLiteral("panel-edit.txt"));
        check(writeFile(remote, "panel-v1\n"), QStringLiteral("准备面板编辑文件"));
        state.resetTransfer();
        panel.editRemoteFile(remote, false);
        check(waitUntil([&] { return state.hasCompletion(QStringLiteral("edit-dl:")); }, 15000,
                        QStringLiteral("面板下载编辑副本")),
              QStringLiteral("面板下载编辑副本完成"));
        const State::Completion dl = state.lastCompletion(QStringLiteral("edit-dl:"));
        check(dl.ok && QFileInfo::exists(dl.localPath), QStringLiteral("面板编辑副本落到本地"));
        check(appendFile(dl.localPath, "panel-v2\n"), QStringLiteral("直接改面板的临时副本"));
        check(waitUntil(
                  [&] {
                      return state.hasCompletion(QStringLiteral("edit-save:"))
                             && state.lastCompletion(QStringLiteral("edit-save:")).ok;
                  },
                  15000, QStringLiteral("面板自动回传")),
              QStringLiteral("面板：保存后自动回传"));
        check(readFile(remote) == QByteArrayLiteral("panel-v1\npanel-v2\n"),
              QStringLiteral("面板回传后的远端内容正确"), readFile(remote));
        panel.hide();
    }

    worker.requestStop();
    worker.wait(5000);

    std::printf("\n%s（失败 %d 项）\n", g_failures == 0 ? "全部通过" : "有失败", g_failures);
    return g_failures == 0 ? 0 : 1;
}
