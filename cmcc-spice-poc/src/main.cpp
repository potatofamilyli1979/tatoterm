#include <QApplication>
#include <QByteArray>
#include <QCommandLineParser>
#include <QDebug>
#include <QLabel>

#include <memory>

#include "mainwindow.h"
#include "spiceclient.h"
#include "spiceview.h"
#include "videoclient.h"

namespace {
// token 是 host 侧 auth.h 约定的 40 字节原始二进制,命令行上以十六进制
// 字符串传入(跟联调时手动生成 token 用的方式一致,见 host 侧仓库测试时
// 用的 gen_token.py)。
QByteArray hexToBytes(const QString &hex, bool *ok)
{
    QByteArray raw = QByteArray::fromHex(hex.toUtf8());
    // QByteArray::fromHex 对非法字符是"尽量解析、跳过非法部分"而不是报错,
    // 这里用长度倒推一下是不是解析完整(40 字节的 token 对应 80 个十六进制
    // 字符),避免一个打错的字符导致悄悄发一个错误 token 出去却没有任何提示。
    *ok = (raw.size() * 2 == hex.trimmed().size());
    return raw;
}
} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("cmcc-spice-poc");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "cmcc-spice-poc: SPICE 协议连接 + 键鼠转发 + 视频端口 H264 解码渲染 + "
        "USB重定向 + 本地目录映射,剪贴板/音频这两个还没做(那些是下一步)。");
    parser.addHelpOption();
    QCommandLineOption hostOpt("host", "SPICE 服务器地址", "host");
    QCommandLineOption portOpt("port", "SPICE 明文端口", "port");
    QCommandLineOption tlsPortOpt("tls-port", "SPICE TLS 端口", "tls-port");
    QCommandLineOption passwordOpt("password", "一次性票据/密码", "password");
    QCommandLineOption videoPortOpt(
        "video-port", "host 侧视频端口(cmcc_host_recorder 监听的那个端口,不填就不接视频)",
        "video-port");
    QCommandLineOption videoHostOpt(
        "video-host", "视频端口的地址,不填默认跟 --host 相同(通常就是同一台 host)",
        "video-host");
    QCommandLineOption videoTokenOpt(
        "video-token", "视频端口鉴权 token,80 个字符的十六进制字符串(40 字节),"
        "由 web 后端下发,这里只是原样转发,不需要知道生成它用的密钥",
        "video-token");
    QCommandLineOption sharedDirOpt(
        "shared-dir", "要映射给虚拟机的本地目录(启动时就共享;运行中也可以通过标题栏"
        "\"目录映射\"按钮改)不填就不共享任何目录", "shared-dir");
    QCommandLineOption sharedDirWritableOpt(
        "shared-dir-writable", "允许虚拟机写入这个共享目录(默认只读,更安全)");
    parser.addOption(hostOpt);
    parser.addOption(portOpt);
    parser.addOption(tlsPortOpt);
    parser.addOption(passwordOpt);
    parser.addOption(videoPortOpt);
    parser.addOption(videoHostOpt);
    parser.addOption(videoTokenOpt);
    parser.addOption(sharedDirOpt);
    parser.addOption(sharedDirWritableOpt);
    parser.process(app);

    if (!parser.isSet(hostOpt) || (!parser.isSet(portOpt) && !parser.isSet(tlsPortOpt))) {
        fprintf(stderr,
                "用法: %s --host <ip> --port <port> [--password <ticket>]\n"
                "  (或者用 --tls-port 走加密端口)\n"
                "  [--video-port <port> --video-token <80位十六进制>] [--video-host <ip>]\n"
                "  [--shared-dir <本地目录> [--shared-dir-writable]]\n"
                "例如你本地起了个 QEMU 测试虚拟机: qemu-system-x86_64 ... "
                "-spice port=5930,disable-ticketing=on -device usb-tablet\n"
                "就可以: %s --host 127.0.0.1 --port 5930\n",
                argv[0], argv[0]);
        return 1;
    }

    quint16 videoPort = 0;
    QString videoHost;
    QByteArray videoToken;
    if (parser.isSet(videoPortOpt)) {
        if (!parser.isSet(videoTokenOpt)) {
            fprintf(stderr, "指定了 --video-port 就必须同时指定 --video-token\n");
            return 1;
        }
        videoPort = static_cast<quint16>(parser.value(videoPortOpt).toUInt());
        videoHost = parser.isSet(videoHostOpt) ? parser.value(videoHostOpt) : parser.value(hostOpt);
        bool tokenOk = false;
        videoToken = hexToBytes(parser.value(videoTokenOpt), &tokenOk);
        if (!tokenOk || videoToken.size() != 40) {
            fprintf(stderr, "--video-token 必须是 80 个字符的十六进制字符串(对应 40 字节)\n");
            return 1;
        }
    }

    SpiceClient client;
    VideoClient videoClient;

    MainWindow window(&client);
    window.setWindowTitleText("cmcc-spice-poc");

    SpiceView *view = window.spiceView();

    QLabel *statusLabel = window.statusLabel();
    QLabel *videoStatusLabel = window.videoStatusLabel();
    videoStatusLabel->setText(videoPort != 0 ? "视频: 等待 SPICE 连接" : "视频: 未启用");

    QObject::connect(&client, &SpiceClient::connected, &window,
                      [statusLabel, &videoClient, videoPort, videoHost, videoToken]() {
                          statusLabel->setText("main channel 已连接");
                          // 协议约定:先连 SPICE,连上之后再连视频端口——这里
                          // main channel 一 OPENED 就触发,不等 inputs channel
                          // (视频跟输入转发是否就绪没有先后依赖关系)。
                          if (videoPort != 0) {
                              videoClient.connectToHost(videoHost, videoPort, videoToken);
                          }
                      });
    QObject::connect(&client, &SpiceClient::inputsChannelReady, &window,
                      [statusLabel](bool ready) {
                          statusLabel->setText(ready ? "inputs channel 就绪,可以发键鼠了"
                                                      : "inputs channel 断开");
                      });
    // 启动时的分辨率同步补发——详细原因见 spiceclient.h 里 agentConnected()
    // 信号的注释:SpiceView::resizeEvent() 在窗口刚显示时就会发一次
    // updateDisplayResolution(),但那时候 agent 握手多半还没完成,请求会被
    // 静默丢弃,导致虚拟机停留在"上一次会话结束时"的旧分辨率(比如上次是
    // 全屏 1920x1080,这次窗口化启动只有 1024x768),直到用户手动拖一下
    // 窗口边缘才会纠正过来。这里在 agent 真正就绪的那一刻,用当前
    // SpiceView 的实际尺寸(跟 resizeEvent() 一样做 `& ~1` 偶数化,原因见
    // 那边关于 libx264 4:2:0 编码的注释)主动补发一次,并且用
    // flushDisplayResolution() 跳过 1 秒防抖——这是启动时的一次性纠正,不是
    // 连续拖拽过程中的高频调用,没必要等防抖。
    QObject::connect(&client, &SpiceClient::agentConnected, &window, [&client, view]() {
        client.updateDisplayResolution(view->width() & ~1, view->height() & ~1);
        client.flushDisplayResolution();
    });
    QObject::connect(&client, &SpiceClient::disconnected, &window, [statusLabel]() {
        statusLabel->setText("已断开");
    });
    QObject::connect(&client, &SpiceClient::channelEvent, &window,
                      [statusLabel](const QString &type, const QString &ev) {
                          qDebug() << "[channel-event]" << type << ev;
                      });
    QObject::connect(&client, &SpiceClient::errorOccurred, &window,
                      [statusLabel](const QString &msg) {
                          qWarning() << "[spice-error]" << msg;
                          statusLabel->setText("错误: " + msg);
                      });
    // 鼠标指针叠加渲染:形状从这两个信号拿,位置用 SpiceView 自己已经在
    // 追踪的本地鼠标坐标——见 spiceclient.h 里 cursorShapeChanged 的详细
    // 注释,这是绝对鼠标模式下拿不到服务端广播位置的协议行为决定的。
    QObject::connect(&client, &SpiceClient::cursorShapeChanged, view, &SpiceView::setCursorShape);
    QObject::connect(&client, &SpiceClient::cursorHidden, view, &SpiceView::setCursorHidden);
    // 相对鼠标模式下服务端会推送真实指针位置(见 spiceclient.h 里
    // cursorPositionChanged 的注释,绝对模式下这个信号根本不会触发,接上
    // 没有副作用)。mouseModeChanged 是唯一真正驱动 SpiceView 本地抓取/
    // 相对位移逻辑切换的地方——工具栏按钮只负责发请求
    // (MainWindow::requestRelativeMouseMode()),不直接调
    // SpiceView::setRelativeMouseMode(),必须等服务端确认。
    QObject::connect(&client, &SpiceClient::cursorPositionChanged, view,
                      &SpiceView::setCursorPosition);
    QObject::connect(&client, &SpiceClient::mouseModeChanged, view,
                      &SpiceView::setRelativeMouseMode);

    QObject::connect(&videoClient, &VideoClient::frameReady, view, &SpiceView::setVideoFrame);
    // 用一个 shared_ptr<bool> 标记"是否已经收到过第一帧",第一次收到时把
    // 状态栏文案切到"正常接收中",之后不用每帧都重复 setText 刷状态栏。
    auto firstFrameSeen = std::make_shared<bool>(false);
    QObject::connect(&videoClient, &VideoClient::frameReady, &window,
                      [videoStatusLabel, firstFrameSeen](const QImage &frame) {
                          if (!*firstFrameSeen) {
                              *firstFrameSeen = true;
                              qDebug() << "[video] 首帧解码成功" << frame.width() << "x"
                                       << frame.height();
                              videoStatusLabel->setText(
                                  QString("视频: 接收中 (%1x%2)").arg(frame.width()).arg(frame.height()));
                          }
                      });
    QObject::connect(&videoClient, &VideoClient::connected, &window, [videoStatusLabel, firstFrameSeen]() {
        *firstFrameSeen = false;
        videoStatusLabel->setText("视频: 已连接,等待首帧");
    });
    QObject::connect(&videoClient, &VideoClient::disconnected, &window,
                      [videoStatusLabel](bool willRetry) {
                          // willRetry 为 false 目前只有一种情况:鉴权被明确
                          // 拒绝(常见原因是启动时那份 token 已经过期)——
                          // 这时候不应该再显示"2 秒后自动重连"这种误导性的
                          // 文案,内部已经决定不会再重试了,准确的错误信息
                          // 由紧跟着的 errorOccurred 信号负责展示。
                          if (willRetry) {
                              videoStatusLabel->setText("视频: 已断开,2 秒后自动重连");
                          }
                      });
    QObject::connect(&videoClient, &VideoClient::errorOccurred, &window,
                      [videoStatusLabel](const QString &msg) {
                          qWarning() << "[video-error]" << msg;
                          videoStatusLabel->setText("视频: 错误 " + msg);
                      });

    window.show();

    SpiceClient::ConnectParams params;
    params.host = parser.value(hostOpt);
    if (parser.isSet(portOpt)) {
        params.port = static_cast<quint16>(parser.value(portOpt).toUInt());
    }
    if (parser.isSet(tlsPortOpt)) {
        params.tlsPort = static_cast<quint16>(parser.value(tlsPortOpt).toUInt());
    }
    params.password = parser.value(passwordOpt);
    params.sharedDirectory = parser.value(sharedDirOpt);
    params.sharedDirectoryReadOnly = !parser.isSet(sharedDirWritableOpt);

    client.connectToHost(params);

    return app.exec();
}
