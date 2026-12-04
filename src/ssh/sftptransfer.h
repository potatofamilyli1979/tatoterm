#pragma once

#include <QMetaType>
#include <QString>
#include <QVector>

// 传输队列里的一项。**SshWorker 是唯一权威**：面板只负责显示，不自己维护
// 队列状态。一个目录上传会在 worker 里展开成几百笔任务，界面上再存一份同样
// 的状态，两边迟早对不上——比如递归展开的规模、取消时清了哪些、续传从哪个
// 偏移开始，这些只有 worker 知道。
//
// worker 在队列发生变化（有新任务、开始传、传完、取消）时发一次完整的快照
// （sftpTransferQueue），进度更新则用单独的 sftpTransferProgress 按 id 增量
// 发——大目录有几千项时，每次进度都重发整张表受不了。
struct SftpTransferItem
{
    int id = 0;
    QString name;       // 显示名（文件名，不含目录）
    QString remotePath;
    bool upload = true;
    quint64 done = 0;
    quint64 total = 0;
    // 这一笔是从目标端已有的这个字节数接着传的。0 = 从头传。界面上用它标
    // 「续传」，否则用户看到进度条一上来就是 40% 会以为出了什么怪事。
    quint64 resumedFrom = 0;
    enum class State {
        Queued,    // 排着，还没开始
        Active,    // 正在传
        Done,      // 传完了
        Failed,    // 这一笔失败（后面的队列已按失败中止）
        Cancelled  // 用户取消，或者因为前面的失败被清掉
    };
    State state = State::Queued;
};

Q_DECLARE_METATYPE(SftpTransferItem)
Q_DECLARE_METATYPE(QVector<SftpTransferItem>)

// 一次完整的队列快照。
//
// items 只装**要显示的行**：一个几万文件的目录展开之后，给每一笔都建一行
// 既没有意义（没人会去滚）又会让面板卡住。真实计数放在 remaining/done/
// failed 里——标题上的「剩余 N 项」必须来自计数，不能拿 items.size() 冒充。
struct SftpTransferQueue
{
    QVector<SftpTransferItem> items;
    int remaining = 0; // 正在传 + 排队中（文件数，不是树任务）
    int done = 0;      // 这一批已经成功
    int failed = 0;    // 这一批失败或被取消
};

Q_DECLARE_METATYPE(SftpTransferQueue)
