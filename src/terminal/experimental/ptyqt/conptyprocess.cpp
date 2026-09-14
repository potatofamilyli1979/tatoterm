#include "conptyprocess.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QMutexLocker>
#include <QSysInfo>

#include <vector>

// ---------------------------------------------------------------------------
// WindowsContext
// ---------------------------------------------------------------------------

bool WindowsContext::init()
{
    if (createPseudoConsole)
        return true;

    HMODULE kernel32 = LoadLibraryW(L"kernel32.dll");
    if (!kernel32) {
        m_lastError = QStringLiteral("ConPty 错误：加载 kernel32.dll 失败");
        return false;
    }

    createPseudoConsole = reinterpret_cast<CreatePseudoConsolePtr>(
        reinterpret_cast<void *>(GetProcAddress(kernel32, "CreatePseudoConsole")));
    resizePseudoConsole = reinterpret_cast<ResizePseudoConsolePtr>(
        reinterpret_cast<void *>(GetProcAddress(kernel32, "ResizePseudoConsole")));
    closePseudoConsole = reinterpret_cast<ClosePseudoConsolePtr>(
        reinterpret_cast<void *>(GetProcAddress(kernel32, "ClosePseudoConsole")));

    if (!createPseudoConsole || !resizePseudoConsole || !closePseudoConsole) {
        createPseudoConsole = nullptr; // 别留一半，下次 init() 要重新试
        m_lastError = QStringLiteral("ConPty 错误：kernel32 里没有 ConPTY 接口（需要 Windows 10 1809 及以上）");
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// PtyBuffer
// ---------------------------------------------------------------------------

qint64 PtyBuffer::bytesAvailable() const
{
    if (!m_owner)
        return 0;
    QMutexLocker locker(&m_owner->m_bufferMutex);
    return m_owner->m_readBuffer.size();
}

void PtyBuffer::postReadyRead()
{
    // 已经排了一次还没处理完就不再排（见头文件里这个标志的说明）。
    if (m_readyReadPending.exchange(true))
        return;
    QMetaObject::invokeMethod(
        this,
        [this]() {
            m_readyReadPending.store(false);
            emit readyRead();
        },
        Qt::QueuedConnection);
}

void PtyBuffer::postReadChannelFinished()
{
    QMetaObject::invokeMethod(this, [this]() { emit readChannelFinished(); }, Qt::QueuedConnection);
}

// ---------------------------------------------------------------------------
// ConPtyProcess
// ---------------------------------------------------------------------------

ConPtyProcess::ConPtyProcess() : IPtyProcess()
{
    m_buffer.m_owner = this;
}

ConPtyProcess::~ConPtyProcess()
{
    kill();
}

HRESULT ConPtyProcess::createPseudoConsoleAndPipes(HPCON *phPC, HANDLE *phPipeIn, HANDLE *phPipeOut, qint16 cols,
                                                    qint16 rows)
{
    HRESULT hr{E_UNEXPECTED};
    HANDLE hPipePTYIn{INVALID_HANDLE_VALUE};
    HANDLE hPipePTYOut{INVALID_HANDLE_VALUE};

    if (CreatePipe(&hPipePTYIn, phPipeOut, NULL, 0) && CreatePipe(phPipeIn, &hPipePTYOut, NULL, 0)) {
        hr = m_winContext.createPseudoConsole({cols, rows}, hPipePTYIn, hPipePTYOut, 0, phPC);

        // ConPTY 端的句柄在这里就能关：CreatePseudoConsole 已经把它们 dup 进
        // conhost 了，ConPTY 销毁时那边会释放。
        if (INVALID_HANDLE_VALUE != hPipePTYOut)
            CloseHandle(hPipePTYOut);
        if (INVALID_HANDLE_VALUE != hPipePTYIn)
            CloseHandle(hPipePTYIn);
    }
    return hr;
}

HRESULT ConPtyProcess::initializeStartupInfoAttachedToPseudoConsole(STARTUPINFOEX *pStartupInfo, HPCON hPC)
{
    if (!pStartupInfo)
        return E_UNEXPECTED;

    SIZE_T attrListSize{};
    pStartupInfo->StartupInfo.cb = sizeof(STARTUPINFOEX);

    // 第一次调用只为问出需要多大的缓冲区，它必然"失败"（ERROR_INSUFFICIENT_BUFFER），
    // 这是这个 API 的约定用法。
    InitializeProcThreadAttributeList(NULL, 1, 0, &attrListSize);

    pStartupInfo->lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(malloc(attrListSize));
    if (!pStartupInfo->lpAttributeList)
        return E_OUTOFMEMORY;

    if (!InitializeProcThreadAttributeList(pStartupInfo->lpAttributeList, 1, 0, &attrListSize)) {
        free(pStartupInfo->lpAttributeList);
        pStartupInfo->lpAttributeList = nullptr;
        return HRESULT_FROM_WIN32(GetLastError());
    }

    if (!UpdateProcThreadAttribute(pStartupInfo->lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hPC,
                                    sizeof(HPCON), NULL, NULL)) {
        const HRESULT hr = HRESULT_FROM_WIN32(GetLastError());
        DeleteProcThreadAttributeList(pStartupInfo->lpAttributeList);
        free(pStartupInfo->lpAttributeList);
        pStartupInfo->lpAttributeList = nullptr;
        return hr;
    }
    return S_OK;
}

bool ConPtyProcess::startProcess(const QString &shellPath, QStringList environment, qint16 cols, qint16 rows,
                                  const QString &workingDirectory)
{
    if (!isAvailable()) {
        m_lastError = m_winContext.lastError();
        return false;
    }
    if (m_ptyHandler != INVALID_HANDLE_VALUE) {
        m_lastError = QStringLiteral("ConPty 错误：本对象已经起过一个进程");
        return false;
    }

    QFileInfo fi(shellPath);
    if (fi.isRelative() || !QFile::exists(shellPath)) {
        m_lastError = QStringLiteral("ConPty 错误：shell 路径必须是存在的绝对路径（给的是 %1）").arg(shellPath);
        return false;
    }

    m_shellPath = shellPath;
    m_size = QPair<qint16, qint16>(cols, rows);

    HRESULT hr = createPseudoConsoleAndPipes(&m_ptyHandler, &m_hPipeIn, &m_hPipeOut, cols, rows);
    if (S_OK != hr) {
        m_lastError = QStringLiteral("ConPty 错误：CreatePseudoConsole 失败（0x%1）").arg(quint32(hr), 0, 16);
        closeHandles();
        return false;
    }

    m_startupInfo = STARTUPINFOEX{};
    hr = initializeStartupInfoAttachedToPseudoConsole(&m_startupInfo, m_ptyHandler);
    if (S_OK != hr) {
        m_lastError = QStringLiteral("ConPty 错误：初始化进程属性列表失败（0x%1）").arg(quint32(hr), 0, 16);
        closeHandles();
        return false;
    }

    // 全程宽字符。上游走的是 ANSI 那套(QString::toStdString() + LPSTR)，在这个
    // 项目里有两个问题：Qt 会定义 UNICODE，CreateProcess 实际是 CreateProcessW，
    // 传 LPSTR 根本编不过；就算编过，中文用户名下的 C:\Users\<中文>\ 这类路径
    // 也会被按本地代码页转坏。
    std::vector<wchar_t> cmdLine(shellPath.size() + 1);
    const int copied = shellPath.toWCharArray(cmdLine.data());
    cmdLine[copied] = L'\0';

    // 环境块：每项以 \0 结尾，整体再以一个 \0 收尾。空表示继承父进程环境。
    std::vector<wchar_t> envBlock;
    for (const QString &line : environment) {
        std::vector<wchar_t> item(line.size() + 1);
        const int n = line.toWCharArray(item.data());
        envBlock.insert(envBlock.end(), item.data(), item.data() + n);
        envBlock.push_back(L'\0');
    }
    if (!envBlock.empty())
        envBlock.push_back(L'\0');

    // 工作目录为空退回用户家目录——这是相对上游的本地修改，原因见 VENDORED.md：
    // 上游写死 applicationDirPath()，从开始菜单启动时 shell 会停在程序安装目录。
    const QString workDir = workingDirectory.isEmpty() ? QDir::homePath() : workingDirectory;
    const QString nativeWorkDir = QDir::toNativeSeparators(workDir);
    std::vector<wchar_t> workDirBuf(nativeWorkDir.size() + 1);
    const int workDirLen = nativeWorkDir.toWCharArray(workDirBuf.data());
    workDirBuf[workDirLen] = L'\0';

    // **必须**设 STARTF_USESTDHANDLES，句柄全留 NULL。不设的话，只要父进程自己
    // 有有效的标准句柄（从别的终端/脚本启动，或者本程序是控制台子系统），子进程
    // 会直接继承父进程的 stdin/stdout/stderr，**完全绕开伪控制台**。实测：从 bash
    // 后台启动 tatoterm 时，PowerShell 的版权横幅和提示符是以纯文本(不带任何 VT
    // 转义序列)写进了 tatoterm 被重定向的 stdout 文件里，终端区域一片空白；
    // 随后 PowerShell 从继承来的 stdin 读到 EOF 就退出了。上游没有这一行。
    m_startupInfo.StartupInfo.dwFlags |= STARTF_USESTDHANDLES;

    m_client = PROCESS_INFORMATION{};
    const BOOL ok = CreateProcessW(NULL,                 // 模块名走命令行
                                    cmdLine.data(),       // 命令行（会被就地改写，所以必须是可写缓冲区）
                                    NULL,                 // 进程句柄不可继承
                                    NULL,                 // 线程句柄不可继承
                                    FALSE,                // 不继承句柄
                                    EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                                    envBlock.empty() ? NULL : envBlock.data(),
                                    workDirBuf.data(),
                                    &m_startupInfo.StartupInfo,
                                    &m_client);
    if (!ok) {
        m_lastError = QStringLiteral("ConPty 错误：创建进程失败（%1）").arg(GetLastError());
        closeHandles();
        return false;
    }
    m_pid = m_client.dwProcessId;

    // 挂在 m_buffer 上：它活在 GUI 线程，activated 也就在 GUI 线程里触发。
    m_exitNotifier = new QWinEventNotifier(m_client.hProcess, &m_buffer);
    QObject::connect(m_exitNotifier, &QWinEventNotifier::activated, &m_buffer, [this]() { onClientExited(); });

    // 读线程：只捕获 this。上游按引用捕获了 startProcess() 栈上的
    // PROCESS_INFORMATION/STARTUPINFOEX，而线程比这个函数活得久——清理时访问
    // 的是已经销毁的栈帧。两者现在都是成员。
    m_readThread = QThread::create([this]() {
        for (;;) {
            char chunk[4096];
            DWORD read = 0;
            // ReadFile 在这里是阻塞的。kill() 通过关掉 ConPTY/管道来叫醒它——
            // requestInterruption() 单独用没法把线程从阻塞的 ReadFile 里捞出来。
            const BOOL fRead = ReadFile(m_hPipeIn, chunk, DWORD(sizeof(chunk)), &read, NULL);

            // 上游这里把 ReadFile 的返回值丢了，只拿 read 去 append。shell 退出
            // 后管道进入 ERROR_BROKEN_PIPE，ReadFile 立刻返回 FALSE、read=0，
            // 上游那个 forever 循环就变成 100% CPU 空转、而且永远不结束。
            if (!fRead || read == 0)
                break;

            {
                QMutexLocker locker(&m_bufferMutex);
                m_readBuffer.append(chunk, int(read));
            }
            m_buffer.postReadyRead();

            if (QThread::currentThread()->isInterruptionRequested())
                break;
        }

        // 管道读到头。正常情况下是 onClientExited() 在子进程退出后关掉了伪控制台
        // （或者 kill()），conhost 把剩余输出冲刷完才断开管道，所以走到这里时 shell
        // 最后的输出已经全部交给 libvterm 了。通知出去，TermWidget 才能显示
        // "会话已结束"并给出重连入口（Unix 那边这个信号来自内部 QProcess::finished，
        // ConPTY 没有 QProcess，走 QIODevice::readChannelFinished）。
        m_buffer.postReadChannelFinished();
    });
    m_readThread->setObjectName(QStringLiteral("conpty-read"));
    m_readThread->start();

    return true;
}

bool ConPtyProcess::resize(qint16 cols, qint16 rows)
{
    if (m_ptyHandler == INVALID_HANDLE_VALUE)
        return false;

    if (!SUCCEEDED(m_winContext.resizePseudoConsole(m_ptyHandler, {cols, rows})))
        return false;

    m_size = QPair<qint16, qint16>(cols, rows);
    return true;
}

void ConPtyProcess::closeHandles()
{
    if (m_startupInfo.lpAttributeList) {
        DeleteProcThreadAttributeList(m_startupInfo.lpAttributeList);
        free(m_startupInfo.lpAttributeList);
        m_startupInfo.lpAttributeList = nullptr;
    }
    if (m_client.hThread) {
        CloseHandle(m_client.hThread);
        m_client.hThread = nullptr;
    }
    if (m_client.hProcess) {
        CloseHandle(m_client.hProcess);
        m_client.hProcess = nullptr;
    }
    if (INVALID_HANDLE_VALUE != m_hPipeOut) {
        CloseHandle(m_hPipeOut);
        m_hPipeOut = INVALID_HANDLE_VALUE;
    }
    if (INVALID_HANDLE_VALUE != m_hPipeIn) {
        CloseHandle(m_hPipeIn);
        m_hPipeIn = INVALID_HANDLE_VALUE;
    }
    m_pid = 0;
}

bool ConPtyProcess::kill()
{
    const bool wasRunning = m_ptyHandler != INVALID_HANDLE_VALUE || m_readThread != nullptr;

    // 先摘掉退出监视：下面关伪控制台会结掉子进程，不能再让它回调 onClientExited()。
    if (m_exitNotifier) {
        m_exitNotifier->setEnabled(false);
        delete m_exitNotifier;
        m_exitNotifier = nullptr;
    }

    // 顺序要紧：先关 ConPTY。它会结掉子进程并让写端关闭，读线程阻塞着的
    // ReadFile 因此返回 FALSE 而退出循环——**必须先让线程跑出来，再关
    // m_hPipeIn**，否则就是在线程正读着的句柄上做 CloseHandle，是竞态。
    // 上游的做法是 requestInterruption() + msleep(200) + deleteLater()，既
    // 叫不醒阻塞的读、也没 wait()，200ms 之后照样可能撞上。
    //
    // 伪控制台可能已经被 onClientExited() 关过了（shell 自己退出的情况），这时
    // 只跳过这一步——线程照样要 join、句柄照样要关，不能因为 m_ptyHandler 已经
    // 无效就整个提前返回。
    if (m_ptyHandler != INVALID_HANDLE_VALUE) {
        m_winContext.closePseudoConsole(m_ptyHandler);
        m_ptyHandler = INVALID_HANDLE_VALUE;
    }

    if (m_readThread) {
        m_readThread->requestInterruption();
        m_readThread->wait();
        delete m_readThread;
        m_readThread = nullptr;
    }

    closeHandles();
    return wasRunning;
}

// 子进程(shell)自己退出了。这里只关伪控制台，不 join 线程、不关句柄：
// ClosePseudoConsole 会让 conhost 把还没交出来的输出冲刷完再断开管道——shell
// 退出前打印的最后几行(比如 exit 前的报错)就在这批数据里——读线程把它们读完、
// 读到 EOF 后自己发 readChannelFinished。句柄和线程留给 kill()/析构统一回收。
//
// 不会死锁：老版本 Windows 上 ClosePseudoConsole 会阻塞到输出管道被读空为止，
// 而读线程此刻正在并发地读，读到的数据只是排队投递到 GUI 线程，不需要 GUI
// 线程配合就能继续读下去。
void ConPtyProcess::onClientExited()
{
    if (m_exitNotifier)
        m_exitNotifier->setEnabled(false);
    if (m_ptyHandler != INVALID_HANDLE_VALUE) {
        m_winContext.closePseudoConsole(m_ptyHandler);
        m_ptyHandler = INVALID_HANDLE_VALUE;
    }
}

QString ConPtyProcess::dumpDebugInfo()
{
#ifdef PTYQT_DEBUG
    return QStringLiteral("PID: %1, Type: %2, Cols: %3, Rows: %4")
        .arg(m_pid)
        .arg(int(type()))
        .arg(m_size.first)
        .arg(m_size.second);
#else
    return QStringLiteral("Nothing...");
#endif
}

QByteArray ConPtyProcess::readAll()
{
    QMutexLocker locker(&m_bufferMutex);
    // **取走**，不是看一眼。上游这里只 return m_buffer.m_readBuffer、从不清空，
    // 于是每次 readyRead 都把整个会话从头到尾的输出再交给 libvterm 解析一遍：
    // 屏幕内容会不停重放，开销还是平方级的。Unix 后端(unixptyprocess.cpp 的
    // readAll)就是取走语义，两个后端必须一致。
    QByteArray out;
    out.swap(m_readBuffer);
    return out;
}

qint64 ConPtyProcess::write(const QByteArray &byteArray)
{
    if (m_hPipeOut == INVALID_HANDLE_VALUE)
        return -1;

    DWORD written = 0;
    if (!WriteFile(m_hPipeOut, byteArray.constData(), DWORD(byteArray.size()), &written, NULL))
        return -1;
    return qint64(written);
}

bool ConPtyProcess::isAvailable()
{
#ifdef TOO_OLD_WINSDK
    // 用低于 RS5 的 SDK 编出来的话，上面那些常量是我们自己补的定义，能编过但
    // 跑不起来，这里直接认怂，别让调用方以为可用。
    return false;
#else
    const qint32 buildNumber = QSysInfo::kernelVersion().split(QLatin1Char('.')).last().toInt();
    if (buildNumber < CONPTY_MINIMAL_WINDOWS_VERSION)
        return false;
    return m_winContext.init();
#endif
}
