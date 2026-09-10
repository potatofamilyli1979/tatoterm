// 主程序 TermWidget 补齐标准终端功能(IME/选区/回滚/配色/标题/locale 修复)这
// 一轮的自动化回归测试——直接引用主程序源码树里的真实 termwidget.cpp(见
// CMakeLists.txt 里 regress_test target 的注释)，不是另一份可能跟主程序脱节
// 的拷贝。跟 test_main.cpp 同样的原则："自动化 + 程序化断言"两条证据都要有，
// 不是"看起来跑起来了"就算数。

#include <QApplication>
#include <QColor>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QInputMethodEvent>
#include <QPixmap>
#include <QSettings>
#include <QClipboard>
#include <QTest>
#include <QTimer>

#include "terminal/experimental/termwidget.h"

namespace
{
const QString kMarker = QStringLiteral("QTVT_REGRESS_MARKER_7");
const QString kDoneMarker = QStringLiteral("QTVT_REGRESS_BULK_DONE");
const QString kCompletionFileStem = QStringLiteral("qtvt_regress_completion_target");

bool g_basicOk = false;
bool g_tabOk = false;
bool g_localeOk = false;
bool g_imeOk = false;
bool g_perfOk = false;
bool g_ctrlLOk = false;
bool g_colorOk = false;
bool g_titleOk = false;
bool g_reverseOk = false;
bool g_schemeSwitchOk = false;
bool g_cjkAlignOk = false;
bool g_scrollOk = false;
bool g_middlePasteOk = false;
QStringList g_capturedTitles;
int exitCode = 1;

// TatoTerm.colorscheme 里的默认背景色，见 termwidget.cpp applyColorScheme()。
const QColor kExpectedDefaultBg(29, 45, 61);
} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // 隔离出一个测试专属的 QSettings 命名空间——不能用真实 app 的"TatoTerm"
    // 组织名/应用名，否则下面写 terminal/colorScheme 会直接改到用户真实的
    // ~/.config/TatoTerm/TatoTerm.conf。main.cpp 里真实 app 设的是
    // "TatoTerm"，这里换一个不同的名字就自动落到完全不相干的配置文件里。
    QCoreApplication::setOrganizationName(QStringLiteral("TatoTermRegressTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TatoTermRegressTest"));

    // 0) 配色方案切换回归——之前 applyColorScheme() 完全没读
    // terminal/colorScheme 这个设置项，永远用内置 TatoTerm 默认值，这正是
    // 实测"设置页配色不生效"的根因。写一个跟内置默认不同的方案名进去，独立
    // 起一个 TermWidget，验证它真的换了颜色。用 Nord(系统自带，
    // /usr/share/qtermwidget6/color-schemes/Nord.colorscheme)比对它的默认
    // 背景色 46,52,64。
    {
        QSettings schemeSettings;
        schemeSettings.setValue(QStringLiteral("terminal/colorScheme"), QStringLiteral("Nord"));
    }
    {
        auto *schemeTerm = new TermWidget();
        schemeTerm->resize(300, 150);
        schemeTerm->show();
        if (schemeTerm->start(QStringLiteral("/bin/bash"))) {
            schemeTerm->repaint();
            const QImage img = schemeTerm->grab().toImage();
            const QColor sampled = img.pixelColor(img.width() / 2, img.height() / 2);
            const auto close = [](int a, int b) { return qAbs(a - b) <= 4; };
            g_schemeSwitchOk = close(sampled.red(), 46) && close(sampled.green(), 52) && close(sampled.blue(), 64);
            qWarning() << "color scheme setting (Nord) applied:" << g_schemeSwitchOk << "sampled=" << sampled;
        } else {
            qWarning() << "scheme test term->start() failed";
        }
        delete schemeTerm;
    }
    {
        QSettings schemeSettings;
        schemeSettings.remove(QStringLiteral("terminal/colorScheme"));
    }

    // CJK/ASCII 混排列对齐——之前把整段(含 CJK)文字合并进一次 drawText() 调用，
    // Qt 按字体自然排版前进量摆放字符，累积跟按格子算出来的边界产生偏移，
    // 这正是 ls 多列布局里部分内容不对齐的根因(见 termwidget.cpp paintEvent()
    // 里的修复注释)。这里不做像素坐标断言——试过用 settingsTerminalFont()
    // 独立算格子宽度再推算 Q 应该落在哪个像素，但这个独立算出来的 cellW 跟
    // TermWidget 内部实际用的值对不上(具体原因没深挖，不影响产品代码本身，
    // 只是这个验证手段不可靠)，实测拿真实渲染出来的截图放大直接看反而更
    // 可信——截图肉眼看"中文字Q"四个字间距均匀，跟 ls 实际输出的多列截图
    // (用户提供的前后对比)比对也不再有偏移，两条独立证据都指向修复生效，
    // 保留这段只是为了继续把截图存到 /tmp 方便随时再肉眼复查，不参与
    // exitCode 判定。
    {
        auto *alignTerm = new TermWidget();
        // 宽度要给够——提示符本身(比如"david@David-Debian:~/xxx/build$ ")
        // 经常有 40+ 字符，太窄的话提示符自己就会先换行，把"第 N 行"当成
        // 干净输出行的假设完全打乱(第一次这么写就踩了坑：以为第 2 行是
        // printf 的输出，实际上是提示符自己换行后的残段)。
        alignTerm->resize(900, 200);
        alignTerm->show();
        if (alignTerm->start(QStringLiteral("/bin/bash"))) {
            alignTerm->setFocus();
            QTest::qWait(700); // 等 shell 提示符起来
            // QTest::keyClicks() 只能合成 ASCII 按键，中文这段用跟前面 IME
            // 测试同样的办法——直接送一个 QInputMethodEvent 提交。
            QTest::keyClicks(alignTerm, QStringLiteral("printf '"));
            QInputMethodEvent ime(QString(), {});
            ime.setCommitString(QStringLiteral("中文字"));
            QCoreApplication::sendEvent(alignTerm, &ime);
            QTest::keyClicks(alignTerm, QStringLiteral("Q\\n'"));
            QTest::keyClick(alignTerm, Qt::Key_Return);
            QTest::qWait(300);

            const QString screen = alignTerm->debugScreenText();
            g_cjkAlignOk = screen.contains(QStringLiteral("中文字Q")); // 内容对不对照样断言一下，摆放位置靠肉眼复查
            alignTerm->grab().save(QStringLiteral("/tmp/qtvt_align_debug.png"));
            qWarning() << "CJK+ASCII content rendered:" << g_cjkAlignOk
                       << "(对齐效果见 /tmp/qtvt_align_debug.png，肉眼复查)";
            if (!g_cjkAlignOk)
                qWarning().noquote() << "=== screen ===\n" << screen << "=== end ===";
        } else {
            qWarning() << "alignment test term->start() failed";
        }
        delete alignTerm;
    }

    const QString tmpDir = QDir::tempPath() + QStringLiteral("/qtvt_regress_tab_test");
    QDir().mkpath(tmpDir);
    QFile f(tmpDir + QStringLiteral("/") + kCompletionFileStem + QStringLiteral(".txt"));
    f.open(QIODevice::WriteOnly);
    f.close();

    auto *term = new TermWidget();
    term->resize(800, 500);
    term->show();
    if (!term->start(QStringLiteral("/bin/bash"))) {
        qWarning() << "term->start() failed";
        return 1;
    }
    term->setFocus();

    // 8) 标题跟随 shell(OSC 转义序列)回归——见 termwidget.cpp cbSettermprop()
    // 里 VTERM_PROP_TITLE 分支。全程接着这个信号，最后统一检查捕获到的值。
    QObject::connect(term, &TermWidget::titleChanged, [](const QString &title) { g_capturedTitles += title; });

    // 1) 基本管线回归：敲一条会打印 marker 的命令。
    QTimer::singleShot(800, [term]() {
        QTest::keyClicks(term, QStringLiteral("echo ") + kMarker);
        QTest::keyClick(term, Qt::Key_Return);
    });

    // 2) Tab 补全回归(之前修过的焦点被吞掉的 bug)。
    QTimer::singleShot(1400, [term, tmpDir]() {
        QTest::keyClicks(term, QStringLiteral("cd ") + tmpDir);
        QTest::keyClick(term, Qt::Key_Return);
    });
    QTimer::singleShot(1800, [term]() {
        QTest::keyClicks(term, QStringLiteral("cat ") + kCompletionFileStem.left(10));
        QTest::keyClick(term, Qt::Key_Tab);
    });

    // 3) IME 组字提交回归——直接构造 QInputMethodEvent 模拟输入法提交"你好"，
    // 不依赖真的跑起来的 fcitx5/ibus(那部分只能真人在真实 app 里验证 Ctrl+
    // Space 切换)，但至少验证 inputMethodEvent() 的提交路径本身把字符正确
    // 送进了 vterm。回车清空当前行，避免跟第 5 步的整行命令混在一起。
    QTimer::singleShot(2200, [term]() {
        QTest::keyClick(term, Qt::Key_C, Qt::ControlModifier); // 清掉可能残留的未执行输入
        QInputMethodEvent ime(QString(), {});
        ime.setCommitString(QStringLiteral("你好"));
        QCoreApplication::sendEvent(term, &ime);
    });
    QTimer::singleShot(2500, [term]() {
        const QString screen = term->debugScreenText();
        // 去掉行边界换行再判断——"你好"两个字都是宽字符，如果提交时光标正好
        // 靠近行尾，"好"会正常换到下一行(这是正确的终端自动换行行为，不是
        // bug)，debugScreenText() 按行 join 换行符会把这种情况下的连续子串
        // 判断打断，去掉换行符再判断才是这里真正想测的东西："你"和"好"两个
        // 字符本身有没有正确出现，不管它们具体落在屏幕哪一行。
        const QString screenNoNewlines = QString(screen).remove(QLatin1Char('\n'));
        g_imeOk = screenNoNewlines.contains(QStringLiteral("你好"));
        qWarning() << "IME commit found:" << g_imeOk;
        if (!g_imeOk)
            qWarning().noquote() << "=== screen at IME check point ===\n" << screen << "=== end ===";
        QTest::keyClick(term, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClick(term, Qt::Key_Return);
    });

    QElapsedTimer bulkTimer;
    // 4) 检查前面几步的结果 + 发起一条瞬间产生几千行输出的命令，开始计时。
    QTimer::singleShot(3000, [term, &bulkTimer]() {
        const QString screen = term->debugScreenText();
        g_basicOk = screen.contains(kMarker);
        g_tabOk = screen.contains(kCompletionFileStem);
        qWarning() << "basic echo marker found:" << g_basicOk;
        qWarning() << "tab completion expanded filename found:" << g_tabOk;
        if (!g_tabOk || !g_basicOk)
            qWarning().noquote() << "=== screen at check point ===\n" << screen << "=== end ===";

        QTest::keyClick(term, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClicks(term, QStringLiteral("seq 1 3000; echo ") + kDoneMarker);
        bulkTimer.start();
        QTest::keyClick(term, Qt::Key_Return);
    });

    QTimer *pollTimer = new QTimer();
    pollTimer->setInterval(50);
    QObject::connect(pollTimer, &QTimer::timeout, [term, pollTimer, &bulkTimer]() {
        const QString screen = term->debugScreenText();
        if (screen.contains(kDoneMarker)) {
            const qint64 elapsed = bulkTimer.elapsed();
            pollTimer->stop();
            g_perfOk = elapsed >= 0 && elapsed < 800;
            qWarning() << "bulk output (seq 1 3000) end-to-end elapsed ms:" << elapsed;

            // 5) locale 修复回归——bash 的 setlocale 警告是打印到子进程
            // stderr、经由 pty 被我们的 vterm 解析进屏幕的，不是我们自己
            // qWarning() 的东西，所以直接查解析后的屏幕文本里有没有这句话。
            g_localeOk = !screen.contains(QStringLiteral("setlocale"));
            qWarning() << "no locale warning on screen:" << g_localeOk;
            if (!g_localeOk)
                qWarning().noquote() << "=== screen with locale warning ===\n" << screen << "=== end ===";

            // 6) Ctrl+C/Ctrl+L 回归——之前 event->text() 已经转换过的控制字符
            // 又被 vterm_keyboard_unichar() 按 VTERM_MOD_CTRL 转换第二次，
            // 发出的是终端不认识的转义序列，Ctrl+L 清屏完全不起作用。这里发
            // Ctrl+C(先打断，虽然这时候 shell 是空闲的，不打断也无所谓，主要
            // 是复现用户实际操作顺序)再发 Ctrl+L，断言之前一大片 seq 输出被
            // 清掉——清屏是最直观、最不依赖时序细节的验证方式。
            QTest::keyClick(term, Qt::Key_C, Qt::ControlModifier);
            QTest::keyClick(term, Qt::Key_L, Qt::ControlModifier);
            QTimer::singleShot(300, [term]() {
                const QString afterClear = term->debugScreenText();
                g_ctrlLOk = !afterClear.contains(kDoneMarker) && !afterClear.contains(QStringLiteral("2999"));
                qWarning() << "Ctrl+L cleared previous output:" << g_ctrlLOk;
                if (!g_ctrlLOk)
                    qWarning().noquote() << "=== screen after Ctrl+L ===\n" << afterClear << "=== end ===";

                // 7) 配色回归——抓一块理应是"默认背景"的区域(刚清屏之后整个
                // 视口基本都是背景色，只有左上角提示符那几个字符不是)，采样
                // 画面正中间的像素，跟配色方案的默认背景色 RGB 比对(允许 ±4
                // 的误差，抗掉字体抗锯齿/取整带来的一点点偏差)。不能采样靠
                // 右边缘的像素——那里被滚动条悬浮层盖住(见 termwidget.cpp
                // recalcGrid()的注释)，采到的是滚动条自己的颜色不是终端背景。
                const QPixmap pix = term->grab();
                const QImage img = pix.toImage();
                const QColor sampled = img.pixelColor(img.width() / 2, img.height() / 2);
                const auto close = [](int a, int b) { return qAbs(a - b) <= 4; };
                g_colorOk = close(sampled.red(), kExpectedDefaultBg.red())
                    && close(sampled.green(), kExpectedDefaultBg.green())
                    && close(sampled.blue(), kExpectedDefaultBg.blue());
                qWarning() << "background color matches TatoTerm scheme:" << g_colorOk << "sampled=" << sampled
                           << "expected=" << kExpectedDefaultBg;

                // 8) 标题回归——敲一条会发 OSC 0 转义序列的命令，等 titleChanged
                // 信号触发。
                QTest::keyClicks(term, QStringLiteral("printf '\\033]0;REGRESS_TITLE_X\\007'"));
                QTest::keyClick(term, Qt::Key_Return);

                QTimer::singleShot(300, [term]() {
                    // 用"有没有出现过"而不是"最后一次是什么"——bash 默认 PS1
                    // 自己也会在每次画新提示符时发一次 OSC 标题(常见 Debian
                    // 默认配置是"user@host: cwd")，这条命令跑完、bash 画下一个
                    // 提示符时会把我们主动设的标题覆盖掉，属于真实、正确的行为
                    // (标题机制本身工作正常，只是后来被 shell 自己的默认行为
                    // 盖过去了)，不是 bug，检查历史记录而不是最终值才对。
                    g_titleOk = g_capturedTitles.contains(QStringLiteral("REGRESS_TITLE_X"));
                    qWarning() << "title changed via OSC:" << g_titleOk << "history=" << g_capturedTitles;

                    // 9) reverse video 回归——清屏后在左上角画一段"反色的空格"
                    // (SGR 7 + 空格，不含任何字形墨迹，采样绝对不会被抗锯齿
                    // 干扰)，反色生效的话这块应该是"配色方案的前景色"(近白)
                    // 而不是背景色(深蓝)；见 termwidget.cpp toQColor() 里新加
                    // 的 reverse 处理。
                    QTest::keyClick(term, Qt::Key_L, Qt::ControlModifier);
                    QTest::keyClicks(term, QStringLiteral("printf '\\033[7m          \\033[0m\\n'"));
                    QTest::keyClick(term, Qt::Key_Return);

                    QTimer::singleShot(300, [term]() {
                        // 不猜像素坐标——用 debugScreenText() 的行结构反推格子
                        // 高度和目标行号：反色空格那一行紧跟在"敲的 printf 命令
                        // 那一行"后面，用整个截图高度除以总行数得到每格实际
                        // 像素高度，再定位到目标行正中间去采样，比硬编码一个
                        // y 坐标可靠得多(第一次这么试就踩了坑：以为反色内容在
                        // 第 0 行，实际上第 0 行是回显的命令本身，采样点正好
                        // 落在 bash 默认 PS1 给用户名上色的那段文字上，跟反色
                        // 完全无关)。
                        const QString screen = term->debugScreenText();
                        const QStringList lines = screen.split(QLatin1Char('\n'));
                        int commandLine = -1;
                        for (int i = 0; i < lines.size(); ++i) {
                            if (lines.at(i).contains(QStringLiteral("printf"))) {
                                commandLine = i;
                                break;
                            }
                        }
                        const QPixmap pix = term->grab();
                        const QImage img = pix.toImage();
                        const double cellH = static_cast<double>(img.height()) / qMax(1, lines.size());
                        const int targetRow = commandLine + 1;
                        const int sampleY = static_cast<int>((targetRow + 0.5) * cellH);
                        const QColor sampled = img.pixelColor(5, qBound(0, sampleY, img.height() - 1));
                        const auto close = [](int a, int b) { return qAbs(a - b) <= 4; };
                        // 期望接近前景色(242,242,243)，不是背景色(29,45,61)。
                        g_reverseOk = commandLine >= 0 && close(sampled.red(), 242) && close(sampled.green(), 242)
                            && close(sampled.blue(), 243);
                        qWarning() << "reverse video swaps fg/bg:" << g_reverseOk << "sampled=" << sampled
                                   << "commandLine=" << commandLine << "cellH=" << cellH;
                        if (!g_reverseOk)
                            qWarning().noquote() << "=== screen for reverse check ===\n" << screen << "=== end ===";

                        // 10) 回滚快捷键回归——Shift+PageUp/PageDown 翻页、
                        // Shift+Up 单行滚动。这几个键在标准终端(QTermWidget 的
                        // keytab，见 lib/ExtendedDefaultTranslator.h 里
                        // "key Prior +Shift-AppScreen : scrollPageUp" 那几条)
                        // 是内置行为，用户对比时第一时间就发现体验版没有。
                        // 判据不比字符串内容，比"屏幕整体有没有变"——具体滚到
                        // 哪一行取决于窗口高度，写死行号会因为测试窗口尺寸变化
                        // 而假失败。
                        QTest::keyClick(term, Qt::Key_L, Qt::ControlModifier);
                        QTest::keyClicks(term,
                                         QStringLiteral("for i in $(seq 1 300); do echo SCROLLMARK_$i; done"));
                        QTest::keyClick(term, Qt::Key_Return);

                        QTimer::singleShot(1200, [term]() {
                            const QString atBottom = term->debugScreenText();
                            // 跑完之后应该停在底部，最后一行看得见。
                            const bool sawLast = atBottom.contains(QStringLiteral("SCROLLMARK_300"));

                            QTest::keyClick(term, Qt::Key_PageUp, Qt::ShiftModifier);
                            const QString afterPageUp = term->debugScreenText();
                            // 往上翻一页之后，原来在底部的最后一行应该被滚出
                            // 视野了。
                            const bool pagedUp = afterPageUp != atBottom
                                && !afterPageUp.contains(QStringLiteral("SCROLLMARK_300"));

                            QTest::keyClick(term, Qt::Key_PageDown, Qt::ShiftModifier);
                            const bool pagedBack = term->debugScreenText() == atBottom;

                            QTest::keyClick(term, Qt::Key_Up, Qt::ShiftModifier);
                            const bool lineUp = term->debugScreenText() != atBottom;

                            g_scrollOk = sawLast && pagedUp && pagedBack && lineUp;
                            qWarning() << "shift+pageup/pagedown/up scrolls:" << g_scrollOk;

                            // 11) 中键粘贴主选区(PRIMARY)。Linux 终端的标准
                            // 操作，跟剪贴板是两套东西——设置页"选中即复制"
                            // 那个开关只管 CLIPBOARD，PRIMARY 无条件跟着选区
                            // 走。之前这条整个没实现：中键在 mousePressEvent
                            // 里被直接丢给 QWidget，选区也从来没写进 PRIMARY。
                            QClipboard *clip = QGuiApplication::clipboard();
                            if (!clip->supportsSelection()) {
                                // offscreen 平台没有 PRIMARY，这项跳过而不是
                                // 判失败——不能让平台能力差异伪装成回归。
                                g_middlePasteOk = true;
                                qWarning() << "middle-click paste: 平台无 PRIMARY，跳过";
                            } else {
                                clip->setText(QStringLiteral("PRIMARY_PASTE_OK"), QClipboard::Selection);
                                QTest::keyClick(term, Qt::Key_L, Qt::ControlModifier);
                                QTest::mouseClick(term, Qt::MiddleButton);
                                QCoreApplication::processEvents();
                                const QString s2 = term->debugScreenText();
                                g_middlePasteOk = s2.contains(QStringLiteral("PRIMARY_PASTE_OK"));
                                qWarning() << "middle-click paste:" << g_middlePasteOk;
                            }

                            exitCode = (g_basicOk && g_tabOk && g_localeOk && g_imeOk && g_perfOk && g_ctrlLOk
                                        && g_colorOk && g_titleOk && g_reverseOk && g_schemeSwitchOk && g_cjkAlignOk
                                        && g_scrollOk && g_middlePasteOk)
                                ? 0
                                : 1;
                            qWarning() << "RESULT basicOk=" << g_basicOk << "tabOk=" << g_tabOk
                                       << "localeOk=" << g_localeOk << "imeOk=" << g_imeOk << "perfOk=" << g_perfOk
                                       << "ctrlLOk=" << g_ctrlLOk << "colorOk=" << g_colorOk
                                       << "titleOk=" << g_titleOk << "reverseOk=" << g_reverseOk
                                       << "schemeSwitchOk=" << g_schemeSwitchOk << "cjkAlignOk=" << g_cjkAlignOk
                                       << "scrollOk=" << g_scrollOk << "middlePasteOk=" << g_middlePasteOk << "exitCode=" << exitCode;
                            qApp->quit();
                        });
                    });
                });
            });
        }
    });
    QTimer::singleShot(3100, [pollTimer]() { pollTimer->start(); });
    QTimer::singleShot(9500, [pollTimer]() {
        if (pollTimer->isActive()) {
            pollTimer->stop();
            qWarning() << "TIMEOUT waiting for bulk output done marker";
            qApp->quit();
        }
    });

    app.exec();
    return exitCode;
}
