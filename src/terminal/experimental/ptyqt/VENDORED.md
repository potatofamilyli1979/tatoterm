# 来源

从 https://github.com/kafeg/ptyqt 的 `core/` 目录里挑了几个文件直接拷进来(不是
FetchContent 整个仓库、也不是 `add_subdirectory` 它自己的 CMakeLists.txt)：

- `iptyprocess.h` / `ptyqt.h` / `ptyqt.cpp` / `unixptyprocess.h` / `unixptyprocess.cpp`

原因：这个仓库自己的顶层 `CMakeLists.txt` 硬编码 `find_package(Qt5Core REQUIRED)`(跟
这个原型用的 Qt6 直接冲突)，`core/CMakeLists.txt` 里还 `REQUIRED` 了 OpenSSL/BZip2/
ZLIB/PCRE2/double-conversion 这几个库——但实际读过上面这几个源文件的 `#include`，一个
都没真正用到，纯属跟 PTY 本身无关的构建脚本冗余(大概率是从作者别的项目复制粘贴留下的)。
直接拷源文件、用这个原型自己的 CMakeLists.txt 编译(Qt6，不带那些不相关的依赖)比硬啃
它原本的构建系统更省事，也更看得清实际依赖了什么。

`conptyprocess.*`(Windows 后端)在 Windows 移植这一轮补拷了，见下面单独一节。

`winptyprocess.*` **没有拷，也不打算拷**：那条路要额外链一个 winpty 第三方库、还得
随包分发它的 agent exe，而 ConPTY 是系统自带的，我们支持的最低版本 Win10 1809 本来
就有。`ptyqt.cpp` 里 Windows 分支相应只剩 ConPty 一种，"ConPTY 不可用就退回 WinPty"
那段改成了直接返回 ConPtyProcess——它的 `startProcess()` 会失败并把"需要 Windows 10
1809 及以上"放进 `lastError()`，比返回 nullptr 让调用方崩溃好。

MIT 协议，见同目录 `LICENSE`(从原仓库原样拷贝，版权归原作者 Vitaly Petrov)。

版本：拷贝自 2026-09 clone 到的 HEAD(仓库最后一次真实提交是 2022-04，之后没更新过，
见 `docs/ARCHITECTURE.md` 第 8 节里记的"停更"风险)。

# 本地修改（Unix 后端）

拷进来之后对 `unixptyprocess.*` 做过的改动(共两处)。`ptyqt.cpp` 的改动见上面
"winptyprocess 没拷"那一段，`conptyprocess.*` 的改动见文末单独一节；
`iptyprocess.h` 除了 `startProcess()` 的签名(下面第一条)，还删了 `Q_OS_WIN` 下
那句 `#include <QLocalSocket>`——那是给 WinPty 后端(经命名管道跟 winpty-agent 通信)
用的，我们没拷 WinPty，而 ptyqt 只链 Qt6::Core，留着它 Windows 上第一次编译就报
C1083 找不到头文件。

- `startProcess()` 多了个 `workingDirectory` 参数(`iptyprocess.h`/`unixptyprocess.h`
  的签名同步改),`TermWidget::start()` 把它一路透传下来。上游在这一行写死
  `setWorkingDirectory(QCoreApplication::applicationDirPath())`,从 `.desktop`
  启动时 shell 的起始目录就成了程序所在目录(打包安装后是 `/usr/bin`),而不是
  用户家目录;现在空值退回家目录,调用方(本地终端)显式传 `QDir::homePath()`。

- `startProcess()` 里 `QSocketNotifier::activated` 那个 lambda 的读取逻辑。上游是
  阻塞模式 fd 上的 `do { ::read(master, buf, 1024) } while (读到的字节数 == 1024)`,
  可读数据长度正好落在 1024 整边界、且之后不再有新数据时,循环会多读一次并永久
  阻塞——这个槽跑在 GUI 主线程,后果是整个界面彻底没响应。改成一次 `activated`
  只读一次(QSocketNotifier 是电平触发的,还有剩余数据下一轮会再触发),并补上
  `len <= 0` 的处理:上游把 -1 直接传给 `QByteArray(const char *, qsizetype)`,
  会被当成"找 NUL 结尾的 C 字符串",把未初始化的栈内存当作 shell 输出。缘由和
  实测数据写在那段代码的注释里。

  专项复现/回归测试:`qtvt-poc/src/hang_test_main.cpp`(上游版本必然卡死,修复版
  必然跑完);吞吐对照基准:`qtvt-poc/src/bench_main.cpp`。

  往 Windows 挪 `conptyprocess.*` 时注意同样检查一遍它那份读循环有没有相同问题。

# conptyprocess 的本地修改

Windows 移植时补拷的，来源同上(`core/conptyprocess.h`/`.cpp`)。**改动比 Unix 那份大
得多**——上游这个后端看得出没被认真跑过，下面每一条都是会真出问题的，不是风格调整。
对上游做 diff 时按这个清单逐条核对。

1. **`readAll()` 只看不取**。上游是 `return m_buffer.m_readBuffer;`，从来不清空。
   `TermWidget::onPtyReadyRead()` 每次 readyRead 都会把返回的字节全喂给 libvterm，
   于是整个会话的历史输出被反复重放，开销是平方级的，屏幕内容也会不停重画。
   Unix 后端(`unixptyprocess.cpp` 的 `readAll`)是**取走**语义，两个后端必须一致。
   已改成 swap 出来再返回。

2. **读线程按引用捕获了 `startProcess()` 的栈变量**。上游
   `QThread::create([this, &piClient, &startupInfo]{...})` 里那两个是局部变量，线程
   活得比函数久，退出时 `CloseHandle(piClient.hThread)` / `DeleteProcThreadAttributeList`
   访问的是已经销毁的栈帧。已改成成员 `m_client` / `m_startupInfo`，lambda 只捕获
   `this`，清理也移出线程、统一放进 `closeHandles()`。

3. **`ReadFile` 的返回值被丢掉**。上游只拿 `dwBytesRead` 去 append，不看 `fRead`。
   管道断开后(伪控制台被关掉时，见第 10 条)`ReadFile` 立刻返回 FALSE(`ERROR_BROKEN_PIPE`)、读到 0 字节，
   那个 `forever` 循环就成了 100% CPU 空转且永不结束。**这和 Unix 那份"忽略 read
   返回值"是同一类错误**(见上一节)，只是后果从读脏内存变成了空转。已改成
   `if (!fRead || read == 0) break;`。

4. **`kill()` 关不干净，还有竞态**。上游是 `requestInterruption()` + `msleep(200)` +
   `quit()` + `deleteLater()`：`requestInterruption()` 叫不醒阻塞在 `ReadFile` 里的
   线程，也没有 `wait()`，200ms 之后照样可能在线程正读着的句柄上 `CloseHandle`。
   已改成——先 `closePseudoConsole()`(这会结掉子进程、让管道写端关闭，阻塞的
   `ReadFile` 因此返回)，再 `requestInterruption()` + **`wait()`**，最后才关句柄。
   顺带统一了句柄的哨兵值：上游 `resize()` 判 `== nullptr` 而 `kill()` 判
   `== INVALID_HANDLE_VALUE`，两处对不上。

5. **走的是 ANSI 版 `CreateProcess`，且命令行缓冲区泄漏**。上游
   `LPSTR cmdArg = new char[...]` 从不 delete；更要命的是 Qt 会定义 `UNICODE`，
   `CreateProcess` 实际展开成 `CreateProcessW`，传 `LPSTR` 根本编不过。已整条改成宽
   字符(`CreateProcessW` + `CREATE_UNICODE_ENVIRONMENT` + `std::vector<wchar_t>`)——
   这同时修掉了中文用户名下 `C:\Users\<中文>\` 这类路径被按本地代码页转坏的问题。

6. **`emitReadyRead()` 每次都新建一个 `QTimer::singleShot(1, ...)`**。shell 大量输出
   时(`find /` 之类)读线程每 4KB 就通知一次，事件队列里会堆起成千上万个待处理事件，
   GUI 线程光空转这些事件就卡住。已改成 `QMetaObject::invokeMethod(..., QueuedConnection)`
   加一个"已排队就不重复排"的原子标志——语义上也不需要重复，`readAll()` 一次就把缓冲
   区全取走。

7. **`startProcess()` 加 `workingDirectory` 参数**。跟 Unix 后端那条本地修改同源(见
   上一节)：上游给 `CreateProcess` 的 lpCurrentDirectory 传 NULL(继承父进程目录)，
   从开始菜单启动时 shell 会停在程序安装目录。空值现在退回 `QDir::homePath()`。

8. 读线程里那句 `QCoreApplication::processEvents()` 删了——它跑在一个没有事件循环的
   `QThread::create` 线程里，既没用又白烧 CPU。

9. **不设 `STARTF_USESTDHANDLES`，子进程会绕开伪控制台**。上游 `CreateProcess` 前只设了
   `EXTENDED_STARTUPINFO_PRESENT`。只要父进程自己有有效的标准句柄(从别的终端/脚本启动，
   或者本程序是控制台子系统)，子进程就直接继承父进程的 stdin/stdout/stderr。
   实测(从 bash 后台启动、stdout 重定向到文件)：终端区域一片空白，PowerShell 的横幅和
   提示符以**纯文本、不带任何 VT 序列**出现在那个重定向文件里——经 ConPTY 出来的输出
   一定带 VT 序列，据此判断是绕开了伪控制台；随后 PowerShell 从继承来的 stdin 读到 EOF
   就退出了。已设 `STARTF_USESTDHANDLES` 并把三个句柄留 NULL。用同样方式复测：重定向
   文件 0 字节，tatoterm 下挂着 `conhost.exe --headless` 和 `powershell.exe`，终端正常出
   提示符、能执行命令、中文输出正常。

10. **靠读管道 EOF 判断 shell 退出是错的**。客户端进程退出后 conhost 仍握着管道写端，
    管道不会断，要到 `ClosePseudoConsole()` 之后才断——上游和本文件第一版都没考虑到这点，
    实测后果是 shell 早就退了，读线程还阻塞在 `ReadFile` 里，会话一直显示"已连接"。
    已改为用 `QWinEventNotifier` 盯子进程句柄：进程退出 → `onClientExited()` 关伪控制台 →
    conhost 冲刷完剩余输出再断开管道 → 读线程读到 EOF 发 `readChannelFinished`。`kill()`
    相应调整：伪控制台可能已经被这条路径关掉了，线程照样 join、句柄照样关，不能因为
    `m_ptyHandler` 已无效就提前返回。
    端到端已验证：在终端里执行 `exit` 后会话正常结束，tatoterm 下的 conhost 与 powershell
    子进程全部退出。

## 连带改到 ptyqt 目录之外的一处

`TermWidget::start()` 原来靠 `qobject_cast<QProcess *>(m_pty->notifier())` 去接
`QProcess::finished` 来得知"shell 退出了"。**ConPTY 这条路根本没有 QProcess 参与**，
`notifier()` 返回的是 `PtyBuffer`(纯 QIODevice)，那个 cast 在 Windows 上恒为 nullptr，
后果是会话结束提示和重连入口永远不出现。现在 Windows 分支改接
`QIODevice::readChannelFinished`——读线程发现管道读到头时发它(管道何时断开见上面第 10 条：
是子进程退出后由 `onClientExited()` 关掉伪控制台触发的，不是子进程退出本身)。
`termwidget.cpp` 里那处的注释当初就写了"Windows 后端接进来时要确认能不能这样转型，
不能想当然"，这次确认的结果就是不能。
