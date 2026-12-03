#include "unixptyprocess.h"
#include <QStandardPaths>

#include <termios.h>
#include <errno.h>
#if defined(Q_OS_MACOS)
#include <util.h> // openpty；macOS 没有 posix_openpt/grantpt/unlockpt
#endif
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_FREEBSD)
#include <utmpx.h>
#endif
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <stdlib.h>
#include <QDir>
#include <QFileInfo>
#include <QCoreApplication>

UnixPtyProcess::UnixPtyProcess()
    : IPtyProcess()
    , m_readMasterNotify(0)
{
    m_shellProcess.setWorkingDirectory(QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
}

UnixPtyProcess::~UnixPtyProcess()
{
    kill();
}

bool UnixPtyProcess::startProcess(const QString &shellPath, QStringList environment, qint16 cols, qint16 rows,
                                 const QString &workingDirectory)
{
    if (!isAvailable())
    {
        m_lastError = QString("UnixPty Error: unavailable");
        return false;
    }

    if (m_shellProcess.state() == QProcess::Running)
        return false;

    QFileInfo fi(shellPath);
    if (fi.isRelative() || !QFile::exists(shellPath))
    {
        //todo add auto-find executable in PATH env var
        m_lastError = QString("UnixPty Error: shell file path must be absolute");
        return false;
    }

    m_shellPath = shellPath;
    m_size = QPair<qint16, qint16>(cols, rows);

    int rc = 0;

#if defined(Q_OS_MACOS)
    // macOS 的 pty 分配只有 openpty 这一条路：posix_openpt/grantpt/unlockpt/
    // ptsname 都是 Linux/glibc 的扩展，macOS 的 libc 里没有。openpty 一次把
    // master/slave 两个 fd 和 slave 名字都给出来，后面的 fcntl/termios 设置
    // 跟 Linux 分支完全一致。
    char slaveName[256] = {0};
    int masterFd = -1;
    int slaveFd = -1;
    rc = ::openpty(&masterFd, &slaveFd, slaveName, nullptr, nullptr);
    if (rc != 0 || masterFd < 0 || slaveFd < 0)
    {
        m_lastError = QString("UnixPty Error: openpty failed -> %1").arg(strerror(errno));
        kill();
        return false;
    }
    m_shellProcess.m_handleMaster = masterFd;
    m_shellProcess.m_handleSlave = slaveFd;
    m_shellProcess.m_handleSlaveName = QString::fromLocal8Bit(slaveName);
#else
    m_shellProcess.m_handleMaster = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (m_shellProcess.m_handleMaster <= 0)
    {
        m_lastError = QString("UnixPty Error: unable to open master -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    m_shellProcess.m_handleSlaveName = ptsname(m_shellProcess.m_handleMaster);
    if ( m_shellProcess.m_handleSlaveName.isEmpty())
    {
        m_lastError = QString("UnixPty Error: unable to get slave name -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    rc = grantpt(m_shellProcess.m_handleMaster);
    if (rc != 0)
    {
        m_lastError = QString("UnixPty Error: unable to change perms for slave -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    rc = unlockpt(m_shellProcess.m_handleMaster);
    if (rc != 0)
    {
        m_lastError = QString("UnixPty Error: unable to unlock slave -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    m_shellProcess.m_handleSlave = ::open(m_shellProcess.m_handleSlaveName.toLatin1().data(), O_RDWR | O_NOCTTY);
    if (m_shellProcess.m_handleSlave < 0)
    {
        m_lastError = QString("UnixPty Error: unable to open slave -> %1").arg(strerror(errno));
        kill();
        return false;
    }
#endif

    rc = fcntl(m_shellProcess.m_handleMaster, F_SETFD, FD_CLOEXEC);
    if (rc == -1)
    {
        m_lastError = QString("UnixPty Error: unable to set flags for master -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    rc = fcntl(m_shellProcess.m_handleSlave, F_SETFD, FD_CLOEXEC);
    if (rc == -1)
    {
        m_lastError = QString("UnixPty Error: unable to set flags for slave -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    struct ::termios ttmode;
    rc = tcgetattr(m_shellProcess.m_handleMaster, &ttmode);
    if (rc != 0)
    {
        m_lastError = QString("UnixPty Error: termios fail -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    ttmode.c_iflag = ICRNL | IXON | IXANY | IMAXBEL | BRKINT;
#if defined(IUTF8)
    ttmode.c_iflag |= IUTF8;
#endif

    ttmode.c_oflag = OPOST | ONLCR;
    ttmode.c_cflag = CREAD | CS8 | HUPCL;
    ttmode.c_lflag = ICANON | ISIG | IEXTEN | ECHO | ECHOE | ECHOK | ECHOKE | ECHOCTL;

    ttmode.c_cc[VEOF] = 4;
    ttmode.c_cc[VEOL] = -1;
    ttmode.c_cc[VEOL2] = -1;
    ttmode.c_cc[VERASE] = 0x7f;
    ttmode.c_cc[VWERASE] = 23;
    ttmode.c_cc[VKILL] = 21;
    ttmode.c_cc[VREPRINT] = 18;
    ttmode.c_cc[VINTR] = 3;
    ttmode.c_cc[VQUIT] = 0x1c;
    ttmode.c_cc[VSUSP] = 26;
    ttmode.c_cc[VSTART] = 17;
    ttmode.c_cc[VSTOP] = 19;
    ttmode.c_cc[VLNEXT] = 22;
    ttmode.c_cc[VDISCARD] = 15;
    ttmode.c_cc[VMIN] = 1;
    ttmode.c_cc[VTIME] = 0;

#if (__APPLE__)
    ttmode.c_cc[VDSUSP] = 25;
    ttmode.c_cc[VSTATUS] = 20;
#endif

    cfsetispeed(&ttmode, B38400);
    cfsetospeed(&ttmode, B38400);

    rc = tcsetattr(m_shellProcess.m_handleMaster, TCSANOW, &ttmode);
    if (rc != 0)
    {
        m_lastError = QString("UnixPty Error: unabble to set associated params -> %1").arg(strerror(errno));
        kill();
        return false;
    }

    m_readMasterNotify = new QSocketNotifier(m_shellProcess.m_handleMaster, QSocketNotifier::Read, &m_shellProcess);
    m_readMasterNotify->setEnabled(true);
    m_readMasterNotify->moveToThread(m_shellProcess.thread());
    QObject::connect(m_readMasterNotify, &QSocketNotifier::activated, [this](int socket)
    {
        Q_UNUSED(socket)

        // 这一段是相对上游 ptyqt 的本地修改,见 VENDORED.md 的"本地修改"一节。
        //
        // 上游原本是 `do { len = ::read(master, buf, 1024); } while (读到的字节数 == 1024)`
        // 这样一个排空循环。master fd 从创建到销毁都没设过 O_NONBLOCK,所以只要
        // 某一次 read 恰好把当前可读数据取到 1024 字节的整边界上,循环就会判定
        // "还没读完"再读一次——而这次没有数据可读,于是永久阻塞在 read() 里。
        // 这个 lambda 是 QSocketNotifier 的槽、跑在 GUI 主线程上,一旦阻塞整个
        // 界面彻底没响应(不是变慢,是死掉)。真实触发过:连着跑几次 history
        // (每次约 50 次 read),1/1024 的边界概率很快就撞上,gdb 三次采样主线程
        // 都停在这个 read() 上。专项复现见 qtvt-poc/src/hang_test_main.cpp。
        //
        // 注意触发还有个隐含前提:那次阻塞之后不能再有新数据到达,否则阻塞的
        // read 会被唤醒,只表现成一次看不见的卡顿。用户是在 history 跑完、shell
        // 安静下来之后卡死的,正好落在这一种。
        //
        // 改成一次 activated 只读一次。QSocketNotifier(Read) 是电平触发的,fd 上
        // 还有剩余数据的话事件循环下一轮会立刻再触发一次,既不会漏数据,也永远
        // 不会阻塞(能触发就说明有数据可读)。
        //
        // 一度担心"每读一段就绕一圈事件循环"会掉吞吐,还写过一版带 poll(timeout=0)
        // 守卫的排空循环。实测下来三个版本没有区别——`seq 1 20000` 到屏幕的耗时
        // 中位数:上游阻塞循环 298ms / poll 守卫排空 301ms / 一次一读 304ms(各跑
        // 5 轮,见 qtvt-poc/src/bench_main.cpp)。既然吞吐一样,就取最简单、最容易
        // 往 Windows 后端复刻的那个写法。
        //
        // (那个"掉 3 倍吞吐"的结论是拿 regress_test 量出来的,而它的完成判定是
        // 50ms 一次的轮询,粒度太粗,同一个二进制反复跑能出 124~342ms 的读数——
        // 教训:别拿采样粒度跟被测量级同数量级的工具下性能结论。)
        char nativeBuffer[8192];
        const int len = ::read(m_shellProcess.m_handleMaster, nativeBuffer, sizeof(nativeBuffer));
        if (len <= 0)
        {
            // 上游这里不判返回值,直接 QByteArray(nativeBuffer, len):len 为 -1 时
            // 这个构造函数会把 -1 理解成"传进来的是 C 字符串,自己找 NUL 结尾",
            // 于是把一段未初始化的栈内存当成 shell 输出塞进终端——另一个真实的
            // bug,顺手一起修了。
            if (len < 0 && (errno == EAGAIN || errno == EINTR))
                return; // 假唤醒或被信号打断,等下次 activated
            // len == 0 是 EOF,len < 0 且非上述两种基本是子进程退出后的 EIO。
            // 不关掉通知器的话,它会在这个已经没数据的 fd 上无限触发,空转烧 CPU。
            m_readMasterNotify->setEnabled(false);
            return;
        }

        m_shellReadBuffer.append(nativeBuffer, len);
        m_shellProcess.emitReadyRead();
    });

    QStringList defaultVars;

    defaultVars.append("TERM=xterm-256color");
    defaultVars.append("ITERM_PROFILE=Default");
    defaultVars.append("XPC_FLAGS=0x0");
    defaultVars.append("XPC_SERVICE_NAME=0");
    defaultVars.append("LANG=en_US.UTF-8");
    defaultVars.append("LC_ALL=en_US.UTF-8");
    defaultVars.append("LC_CTYPE=UTF-8");
    defaultVars.append("INIT_CWD=" + QCoreApplication::applicationDirPath());
    defaultVars.append("COMMAND_MODE=unix2003");
    defaultVars.append("COLORTERM=truecolor");

    QStringList varNames;
    foreach (QString line, environment)
    {
        varNames.append(line.split("=").first());
    }

    //append default env vars only if they don't exists in current env
    foreach (QString defVar, defaultVars)
    {
        if (!varNames.contains(defVar.split("=").first()))
            environment.append(defVar);
    }

    QProcessEnvironment envFormat;
    foreach (QString line, environment)
    {
        envFormat.insert(line.split("=").first(), line.split("=").last());
    }
    // 上游这里写死 QCoreApplication::applicationDirPath()，后果是从 .desktop 启动
    // 时 shell 的起始目录变成程序所在目录(/usr/bin)，而不是用户家目录。改成
    // 优先用调用方给的工作目录，没给(空)就退回家目录——这也是本文件构造函数里
    // 那个默认值的语义。
    QString cwd = workingDirectory;
    if (cwd.isEmpty())
        cwd = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    if (cwd.isEmpty())
        cwd = QDir::homePath();
    m_shellProcess.setWorkingDirectory(cwd);
    m_shellProcess.setProcessEnvironment(envFormat);
    m_shellProcess.setReadChannel(QProcess::StandardOutput);
    m_shellProcess.start(m_shellPath, QStringList());
    m_shellProcess.waitForStarted();

    m_pid = m_shellProcess.processId();

    resize(cols, rows);

    return true;
}

bool UnixPtyProcess::resize(qint16 cols, qint16 rows)
{
    struct winsize winp;
    winp.ws_col = cols;
    winp.ws_row = rows;
    winp.ws_xpixel = 0;
    winp.ws_ypixel = 0;

    bool res =  ( (ioctl(m_shellProcess.m_handleMaster, TIOCSWINSZ, &winp) != -1) && (ioctl(m_shellProcess.m_handleSlave, TIOCSWINSZ, &winp) != -1) );

    if (res)
    {
        m_size = QPair<qint16, qint16>(cols, rows);
    }

    return res;
}

bool UnixPtyProcess::kill()
{
    m_shellProcess.m_handleSlaveName = QString();
    if (m_shellProcess.m_handleSlave >= 0)
    {
        ::close(m_shellProcess.m_handleSlave);
        m_shellProcess.m_handleSlave = -1;
    }
    if (m_shellProcess.m_handleMaster >= 0)
    {
        ::close(m_shellProcess.m_handleMaster);
        m_shellProcess.m_handleMaster = -1;
    }

    if (m_shellProcess.state() == QProcess::Running)
    {
        m_readMasterNotify->disconnect();
        m_readMasterNotify->deleteLater();

        m_shellProcess.terminate();
        m_shellProcess.waitForFinished(1000);

        if (m_shellProcess.state() == QProcess::Running)
        {
            QProcess::startDetached( QString("kill -9 %1").arg( pid() ) );
            m_shellProcess.kill();
            m_shellProcess.waitForFinished(1000);
        }

        return (m_shellProcess.state() == QProcess::NotRunning);
    }
    return false;
}

IPtyProcess::PtyType UnixPtyProcess::type()
{
    return IPtyProcess::UnixPty;
}

QString UnixPtyProcess::dumpDebugInfo()
{
#ifdef PTYQT_DEBUG
    return QString("PID: %1, In: %2, Out: %3, Type: %4, Cols: %5, Rows: %6, IsRunning: %7, Shell: %8, SlaveName: %9")
            .arg(m_pid).arg(m_shellProcess.m_handleMaster).arg(m_shellProcess.m_handleSlave).arg(type())
            .arg(m_size.first).arg(m_size.second).arg(m_shellProcess.state() == QProcess::Running)
            .arg(m_shellPath).arg(m_shellProcess.m_handleSlaveName);
#else
    return QString("Nothing...");
#endif
}

QIODevice *UnixPtyProcess::notifier()
{
    return &m_shellProcess;
}

QByteArray UnixPtyProcess::readAll()
{
    QByteArray tmpBuffer =  m_shellReadBuffer;
    m_shellReadBuffer.clear();
    return tmpBuffer;
}

qint64 UnixPtyProcess::write(const QByteArray &byteArray)
{
    int result = ::write(m_shellProcess.m_handleMaster, byteArray.constData(), byteArray.size());
    Q_UNUSED(result)

    return byteArray.size();
}

bool UnixPtyProcess::isAvailable()
{
	//todo check something more if required
    return true;
}

void UnixPtyProcess::moveToThread(QThread *targetThread)
{
    m_shellProcess.moveToThread(targetThread);
}

void ShellProcess::doSetupChildProcess()
{
    dup2(m_handleSlave, STDIN_FILENO);
    dup2(m_handleSlave, STDOUT_FILENO);
    dup2(m_handleSlave, STDERR_FILENO);

    pid_t sid = setsid();
    ioctl(m_handleSlave, TIOCSCTTY, 0);
    tcsetpgrp(m_handleSlave, sid);

#if !defined(Q_OS_ANDROID) && !defined(Q_OS_FREEBSD)
    // on Android imposible to put record to the 'utmp' file
    struct utmpx utmpxInfo;
    memset(&utmpxInfo, 0, sizeof(utmpxInfo));

    strncpy(utmpxInfo.ut_user, qgetenv("USER"), sizeof(utmpxInfo.ut_user));

    QString device(m_handleSlaveName);
    if (device.startsWith("/dev/"))
        device = device.mid(5);

    const char *d = device.toLatin1().constData();

    strncpy(utmpxInfo.ut_line, d, sizeof(utmpxInfo.ut_line));

    strncpy(utmpxInfo.ut_id, d + strlen(d) - sizeof(utmpxInfo.ut_id), sizeof(utmpxInfo.ut_id));

    struct timeval tv;
    gettimeofday(&tv, 0);
    utmpxInfo.ut_tv.tv_sec = tv.tv_sec;
    utmpxInfo.ut_tv.tv_usec = tv.tv_usec;

    utmpxInfo.ut_type = USER_PROCESS;
    utmpxInfo.ut_pid = getpid();

    utmpxname(_PATH_UTMPX);
    setutxent();
    pututxline(&utmpxInfo);
    endutxent();

#if !defined(Q_OS_UNIX)
    updwtmpx(_PATH_UTMPX, &loginInfo);
#endif

#endif
}
