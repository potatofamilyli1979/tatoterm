#ifndef CONPTYPROCESS_H
#define CONPTYPROCESS_H

// ptyqt 的 Windows 后端，基于 ConPTY(CreatePseudoConsole，Win10 1809+)。
// 从上游 https://github.com/kafeg/ptyqt 的 core/conptyprocess.* 拷来，改动
// 不小——上游那份在读线程的生命周期和 readAll() 语义上有几个实打实的 bug，
// 逐条记在同目录 VENDORED.md 的"conptyprocess 的本地修改"一节里。
//
// 没有拷 winptyprocess.*：那条路要额外链一个 winpty 第三方库，而 ConPTY 是
// 系统自带的，我们支持的最低 Windows 版本(Win10 1809)本来就有。

#include "iptyprocess.h"

#include <windows.h>

#include <QByteArray>
#include <QIODevice>
#include <QMutex>
#include <QThread>
#include <QWinEventNotifier>
#include <atomic>

// 老 SDK 兜底：PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 是 RS5(17763) SDK 才有的。
// 定义了 TOO_OLD_WINSDK 表示这份二进制是用老 SDK 编的，isAvailable() 会直接
// 返回 false——能编过不等于能跑。
#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE ProcThreadAttributeValue(22, FALSE, TRUE, FALSE)
typedef VOID *HPCON;
#define TOO_OLD_WINSDK
#endif

// ConPTY 的三个入口都是运行时从 kernel32 取的，不是链接期符号——这样在没有
// ConPTY 的老系统上程序**还能启动**（isAvailable() 返回 false，调用方给出
// 可读的提示），而不是进程加载阶段就因为找不到导入符号直接起不来。
class WindowsContext
{
public:
    typedef HRESULT (*CreatePseudoConsolePtr)(COORD size, HANDLE hInput, HANDLE hOutput, DWORD dwFlags, HPCON *phPC);
    typedef HRESULT (*ResizePseudoConsolePtr)(HPCON hPC, COORD size);
    typedef VOID (*ClosePseudoConsolePtr)(HPCON hPC);

    bool init();
    QString lastError() const { return m_lastError; }

    CreatePseudoConsolePtr createPseudoConsole = nullptr;
    ResizePseudoConsolePtr resizePseudoConsole = nullptr;
    ClosePseudoConsolePtr closePseudoConsole = nullptr;

private:
    QString m_lastError;
};

// notifier() 对外暴露的 QIODevice。它自己不搬运数据——数据在 ConPtyProcess
// 的 m_readBuffer 里，这个类只负责把 readyRead / readChannelFinished 两个
// 信号从读线程转发到 GUI 线程。
class PtyBuffer : public QIODevice
{
    friend class ConPtyProcess;
    Q_OBJECT

public:
    PtyBuffer() { open(QIODevice::ReadWrite); }

    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override;
    qint64 size() const override { return bytesAvailable(); }

protected:
    // 空实现：这个类只用来发信号，真正的读走 IPtyProcess::readAll()。
    qint64 readData(char *, qint64) override { return 0; }
    qint64 writeData(const char *, qint64) override { return 0; }

private:
    // 从读线程调，把信号排队到本对象所在线程(GUI 线程)。
    void postReadyRead();
    void postReadChannelFinished();

    ConPtyProcess *m_owner = nullptr;
    // 已经排了一次 readyRead 还没被处理时不再重复排队。shell 大量输出时
    // (比如 `find /`)读线程每 512 字节就要通知一次，不做合并的话事件队列里
    // 会堆几万个待处理事件，GUI 线程光是空转这些事件就卡住了。语义上也不需要
    // 重复——readAll() 一次就把缓冲区全取走。
    std::atomic_bool m_readyReadPending{false};
};

class ConPtyProcess : public IPtyProcess
{
    friend class PtyBuffer;

public:
    ConPtyProcess();
    ~ConPtyProcess() override;

    bool startProcess(const QString &shellPath, QStringList environment, qint16 cols, qint16 rows,
                      const QString &workingDirectory = QString()) override;
    bool resize(qint16 cols, qint16 rows) override;
    bool kill() override;
    PtyType type() override { return PtyType::ConPty; }
    QString dumpDebugInfo() override;
    QIODevice *notifier() override { return &m_buffer; }
    QByteArray readAll() override;
    qint64 write(const QByteArray &byteArray) override;
    bool isAvailable() override;
    void moveToThread(QThread *) override {}

private:
    HRESULT createPseudoConsoleAndPipes(HPCON *phPC, HANDLE *phPipeIn, HANDLE *phPipeOut, qint16 cols, qint16 rows);
    HRESULT initializeStartupInfoAttachedToPseudoConsole(STARTUPINFOEX *pStartupInfo, HPCON hPC);
    void closeHandles();
    // 子进程退出时由 m_exitNotifier 触发（GUI 线程），见 cpp 里的说明。
    void onClientExited();

    WindowsContext m_winContext;
    HPCON m_ptyHandler = INVALID_HANDLE_VALUE;
    HANDLE m_hPipeIn = INVALID_HANDLE_VALUE;   // 读：ConPTY -> 我们
    HANDLE m_hPipeOut = INVALID_HANDLE_VALUE;  // 写：我们 -> ConPTY

    // 上游把这两个东西放在 startProcess() 的栈上、再让读线程按引用捕获它们，
    // 线程比函数活得久，清理时访问的是已经销毁的栈帧。放成成员就没这个问题。
    PROCESS_INFORMATION m_client{};
    STARTUPINFOEX m_startupInfo{};

    // 盯子进程句柄，进程一退出就触发。**不能靠读管道 EOF 判断 shell 退出**：
    // 客户端进程退出后 conhost 仍握着管道写端，管道不会断——要等
    // ClosePseudoConsole() 之后才断。实测：PowerShell 早就退了，读线程还阻塞在
    // ReadFile 里，状态栏一直显示"已连接"。
    QWinEventNotifier *m_exitNotifier = nullptr;
    QThread *m_readThread = nullptr;
    QMutex m_bufferMutex;
    QByteArray m_readBuffer;
    PtyBuffer m_buffer;
};

#endif // CONPTYPROCESS_H
