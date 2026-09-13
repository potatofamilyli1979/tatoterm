#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QVector>
#include <memory>

#include "core/proxyconfig.h"

// 重要:这个头文件绝不能 #include 任何 glib/gobject/spice-client-glib 的头文件。
// GObject 的类型/宏和 Qt 的 moc 混在同一个被 moc 处理的头文件里容易出各种诡异的
// 编译问题,所以这里用 pimpl(Impl 定义在 .cpp 里)把 SpiceSession/SpiceChannel
// 这些 C 结构体完全关在实现文件内部,头文件只暴露纯 Qt 的接口。
// 以后要移植到 Windows,改动也基本只集中在 spiceclient.cpp 这一个文件里。
//
// 从 cmcc-spice-poc 迁移过来，inputs/usbredir/webdav/clipboard/鼠标模式
// 这几块协议逻辑跟画面来源无关，原样保留；display/cursor channel 是新增
// 的——cmcc-spice-poc 那一版画面走独立的 H264/RTMP 视频端口(故意不接
// SPICE 自己的 display channel)，这里改成标准 SPICE 协议本该有的画面
// 通道，不再依赖旁路的视频服务。

class SpiceClient : public QObject
{
    Q_OBJECT

public:
    struct ConnectParams {
        QString host;
        quint16 port = 0;      // 明文 SPICE 端口,0 表示不使用
        quint16 tlsPort = 0;   // TLS SPICE 端口,0 表示不使用
        QString password;      // 一次性票据(ticket)通常就放在这里
        QString caFile;        // 可选,校验服务端证书用

        // 本地目录映射——选填,空字符串表示这次连接完全不共享任何目录(也
        // 不会主动去连 webdav 通道,双重保险,见 setSharedDirectory() 的
        // 注释)。虚拟机那边要能看到,需要装了对应的 agent(Windows 是
        // spice-webdavd,Linux 客户机一般靠 gvfs 的 dav 后端),具体挂载点/
        // 盘符由虚拟机操作系统自己决定,这边控制不了,也没法从客户端这侧
        // 验证有没有真的挂载成功——跟 updateDisplayResolution() 依赖
        // spice-vdagent 是同一类"虚拟机侧要配合"的功能。
        QString sharedDirectory;
        // 默认只读——更安全,用户要明确选择才允许虚拟机写入本地目录。
        bool sharedDirectoryReadOnly = true;

        // 代理。**SPICE 只支持 HTTP 代理**（不用我们的 proxydialer，用
        // spice-gtk 自带的 SpiceSession:proxy 属性，见 spiceclient.cpp 的
        // spiceProxyProblem()）。
        ProxyConfig proxy;
        // 代理密码明文，由调用方从系统密钥链取出（ProxyConfig 里只有 credentialRef）。
        QString proxyPassword;
    };

    explicit SpiceClient(QObject *parent = nullptr);
    ~SpiceClient() override;

    // 发起连接;真正的连接结果通过 connected()/channelEvent()/disconnected() 信号异步通知。
    void connectToHost(const ConnectParams &params);
    void disconnectFromHost();

    bool isInputsChannelReady() const;

    // scancode 必须是 AT Set-1(XT)扫描码,取值 1~0x58 这个基础区(字母、数字、
    // 空格、回车、基本修饰键等),这一档不需要 0xE0 扩展前缀,可以直接用
    // X11 keycode - 8 得到。方向键/小键盘/右 Ctrl/右 Alt 等扩展键见
    // spiceview.cpp 里的扩展扫描码表。
    void sendKeyPress(quint32 xtScancode);
    void sendKeyRelease(quint32 xtScancode);

    // 发一整套组合键(比如 Ctrl+Alt+Delete 这种主机操作系统会拦截、根本
    // 到不了 keyPressEvent 的按键,只能靠这种"菜单按钮直接合成一整套按键
    // 序列"的方式发送)。scancodes 按住的顺序排列,内部按这个顺序依次发
    // press,再按相反顺序发 release。
    //
    // scancode 取值规则跟 sendKeyPress 一样是 Set-1,但这里额外支持扩展键:
    // 按 spice_inputs_channel_key_press() 自己文档的说法——"0xE0 前缀的
    // 扫描码,去掉前缀、再跟 0x100 做或运算"。
    void sendKeySequence(const QVector<quint32> &scancodes);

    // 调整虚拟机侧显示分辨率——对应"跟随窗口大小自动调整虚拟机分辨率"这个
    // 行为。内部调用 spice_main_channel_update_display() + update=TRUE,
    // 库自己会做 1 秒防抖(连续拖拽调整窗口大小时不会每个像素变化都真的
    // 发一次协议消息),不需要我们自己再包一层节流。
    //
    // 这个功能依赖虚拟机侧配合:Windows 客户机需要装了 spice-vdagent(或者
    // QXL WDDM 驱动自己支持接收 MonitorsConfig)。没装的话调用了也不会
    // 报错,只是虚拟机分辨率不会跟着变。
    void updateDisplayResolution(int width, int height);

    // 跳过 updateDisplayResolution() 自带的 1 秒防抖,立即把当前分辨率
    // 发给虚拟机。典型用法:窗口缩放拖拽结束(mouseReleaseEvent)那一刻
    // 调用一次。
    void flushDisplayResolution();

    // 查询虚拟机里的 SPICE agent(spice-vdagent / Windows 下的 SPICE Guest
    // Tools 服务)是不是已经跟这边建立了连接。
    bool isAgentConnected() const;

    // ---- 本地目录映射 ----
    //
    // 用的是 spice-client-glib 自带的 webdav 通道 + libphodav。webdav 通道
    // 不是 SpiceSession 自动连的,得在 onChannelNew() 里显式
    // spice_channel_connect()。只有真正配置了共享目录(非空)才会去连这个
    // 通道,没配置的话通道对象即使被服务端创建出来也不会真正打开。
    void setSharedDirectory(const QString &localPath, bool readOnly = true);
    void clearSharedDirectory();
    QString sharedDirectory() const;
    bool isSharedDirectoryReadOnly() const;
    bool isWebdavChannelReady() const;

    // ---- 剪贴板共享 ----
    //
    // 用的是 SpiceMainChannel 自带的剪贴板信号,这一版只做文本
    // (VD_AGENT_CLIPBOARD_UTF8_TEXT)。不需要额外的公开方法/开关——构造
    // 函数里直接监听 Qt 全局剪贴板,main channel 连上之后自动开始双向同步。
    //
    // x/y 是相对当前渲染区域左上角的绝对坐标(client/absolute 鼠标模式,
    // 需要虚拟机侧有 usb-tablet 设备或 spice-vdagent 才能正常工作)。
    void sendMousePosition(int x, int y, int width, int height, int buttonMask);
    void sendMouseButtonPress(int button, int buttonMask);
    void sendMouseButtonRelease(int button, int buttonMask);
    // 相对鼠标模式(SPICE_MOUSE_MODE_SERVER)下用:dx/dy 是这次移动的増量。
    void sendMouseMotion(int dx, int dy, int buttonMask);

    // 绝对/相对鼠标模式切换——SPICE 协议里叫 client mode(绝对)和 server
    // mode(相对)。真正切没切成功以 mouseModeChanged() 信号为准。
    void requestMouseMode(bool relative);
    bool isRelativeMouseMode() const;

    // ---- USB 重定向 ----
    //
    // UsbDeviceInfo::handle 是内部 SpiceUsbDevice* 转出来的不透明句柄,只能
    // 原样传回 connectUsbDevice()/disconnectUsbDevice()。
    struct UsbDeviceInfo {
        quintptr handle = 0;
        QString description;
        bool isConnected = false;
        bool canRedirect = true;
    };

    bool isUsbRedirectionAvailable() const;
    // **仅供自动化测试**回读 spice-gtk 的 GObject 属性用（比如确认
    // "USB 重定向=自动"这一档真的把设备管理器的 auto-connect 打开了）。
    // 返回的是 SpiceSession*，声明成 void* 是为了不让 spice-gtk 的头文件
    // 顺着这个公开头传染给所有使用者——这个类整体是 pimpl，别开这个口子。
    // 产品代码不要用它。
    void *debugSessionHandle() const;
    QVector<UsbDeviceInfo> listUsbDevices() const;
    void connectUsbDevice(quintptr handle);
    void disconnectUsbDevice(quintptr handle);

signals:
    void connected();
    void disconnected();
    void channelEvent(const QString &channelType, const QString &eventName);
    void errorOccurred(const QString &message);
    void inputsChannelReady(bool ready);
    void webdavChannelReady(bool ready);
    void agentConnected();

    // ---- 画面 ----
    //
    // 每次 display channel 报告有区域失效(display-invalidate)、主 surface
    // 建立(display-primary-create)、或者 mark 事件时都会重新读一次当前
    // primary surface 的完整像素内容并发出这个信号——不是只发变化的那一小
    // 块。跟 QTermWidget 处理终端输出的方式不一样,远程桌面画面没有"增量
    // 追加"的概念,重绘一帧本来就得看到完整画面。发送频率被节流到
    // pumpGlibMainLoop() 的节拍(~120Hz)，多次失效事件会被合并成一次发送，
    // 不会因为画面变化频繁就无节制地拷贝/发送整帧数据。
    void displayFrameChanged(const QImage &frame);

    // 鼠标指针形状变化(image 是 RGBA、直通 alpha 的位图,hotspotX/Y 是
    // 指针热点在这张位图里的像素偏移)。这几个信号只覆盖"客户端/绝对鼠标
    // 模式"——这个模式下协议本身不会推送指针位置,位置完全由本地窗口的
    // 鼠标事件决定,只有"当前应该显示哪个图案"这个信息是从虚拟机侧来的。
    void cursorShapeChanged(const QImage &image, int hotspotX, int hotspotY);
    void cursorHidden();

    // 只在 SPICE_MOUSE_MODE_SERVER(相对鼠标模式)下会触发:client 模式下
    // 是"客户端发位置、服务端发形状",server 模式下反过来是"客户端发相对
    // 位移、服务端发位置 + 形状"。x/y 是虚拟机画面像素坐标系。
    void cursorPositionChanged(int x, int y);

    // 服务端确认过的鼠标模式发生变化。
    void mouseModeChanged(bool relative);

    void usbDeviceListChanged();
    void usbDeviceError(const QString &description, const QString &message);

private slots:
    void pumpGlibMainLoop();
    void handleLocalClipboardChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
