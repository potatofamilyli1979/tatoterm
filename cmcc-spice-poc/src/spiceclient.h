#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QVector>
#include <memory>

// 重要:这个头文件绝不能 #include 任何 glib/gobject/spice-client-glib 的头文件。
// GObject 的类型/宏和 Qt 的 moc 混在同一个被 moc 处理的头文件里容易出各种诡异的
// 编译问题,所以这里用 pimpl(Impl 定义在 .cpp 里)把 SpiceSession/SpiceChannel
// 这些 C 结构体完全关在实现文件内部,头文件只暴露纯 Qt 的接口。
// 以后要移植到 Windows,改动也基本只集中在 spiceclient.cpp 这一个文件里。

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
        // 默认只读——云电脑那边默认不能直接改宿主机文件,更安全,用户要
        // 明确选择才允许虚拟机写入本地目录。
        bool sharedDirectoryReadOnly = true;
    };

    explicit SpiceClient(QObject *parent = nullptr);
    ~SpiceClient() override;

    // 发起连接;真正的连接结果通过 connected()/channelEvent()/disconnected() 信号异步通知。
    void connectToHost(const ConnectParams &params);
    void disconnectFromHost();

    bool isInputsChannelReady() const;

    // scancode 必须是 AT Set-1(XT)扫描码,取值 1~0x58 这个基础区(字母、数字、
    // 空格、回车、基本修饰键等),这一档不需要 0xE0 扩展前缀,可以直接用
    // X11 keycode - 8 得到。方向键/小键盘/右 Ctrl/右 Alt 等扩展键这一版 PoC
    // 还没做,详见 spiceview.cpp 里的说明。
    void sendKeyPress(quint32 xtScancode);
    void sendKeyRelease(quint32 xtScancode);

    // 发一整套组合键(比如 Ctrl+Alt+Delete 这种主机操作系统会拦截、根本
    // 到不了 keyPressEvent 的按键,只能靠这种"菜单按钮直接合成一整套按键
    // 序列"的方式发送)。scancodes 按住的顺序排列,内部按这个顺序依次发
    // press,再按相反顺序发 release(松开顺序通常无所谓,但反过来发更接近
    // 真实按键的习惯,比如先松开最后按下的那个键)。
    //
    // scancode 取值规则跟 sendKeyPress 一样是 Set-1,但这里额外支持扩展键:
    // 按 spice_inputs_channel_key_press() 自己文档的说法——"0xE0 前缀的
    // 扫描码,去掉前缀、再跟 0x100 做或运算",所以 Delete 这种扩展键传
    // 0x53 | 0x100 = 0x153,不是裸的 0x53(0x53 是小键盘句号,不是 Delete)。
    void sendKeySequence(const QVector<quint32> &scancodes);

    // 调整虚拟机侧显示分辨率——对应 virt-viewer 里"跟随窗口大小自动调整
    // 虚拟机分辨率"那个行为。内部调用 spice_main_channel_update_display()
    // + update=TRUE,库自己会做 1 秒防抖(连续拖拽调整窗口大小时不会每个
    // 像素变化都真的发一次协议消息),不需要我们自己再包一层节流。
    //
    // 这个功能依赖虚拟机侧配合:Windows 客户机需要装了 spice-vdagent(或者
    // QXL WDDM 驱动自己支持接收 MonitorsConfig 并调用
    // ChangeDisplaySettings,不同驱动版本行为不完全一样)。没装的话调用了
    // 也不会报错,只是虚拟机分辨率不会跟着变——这不是这边的 bug,先确认一下
    // 虚拟机里有没有装 spice-vdagent/guest tools。
    //
    // 另外要注意:那个"1 秒防抖"是每次调用都会重新打断重置的(查过
    // spice-gtk 0.42 源码 channel-main.c 的 update_display_timer()——每次
    // 调用都先 g_source_remove 掉上一个定时器,再重新排一个新的 1 秒
    // 定时器)。连续拖拽调整窗口大小的过程中,这个方法会被高频反复调用,
    // 真正的 1 秒静默期要等到"最后一次调整"之后才开始算,也就是说实际发送
    // 时间点是"松开鼠标那一刻 + 1 秒",不是"拖拽开始 1 秒后"。如果测试的时候
    // 松开鼠标之后没等够 1 秒就去看虚拟机分辨率,会误以为没生效。想跳过这个
    // 等待,拖拽结束时直接调 flushDisplayResolution()。
    void updateDisplayResolution(int width, int height);

    // 跳过 updateDisplayResolution() 自带的 1 秒防抖,立即把当前分辨率
    // 发给虚拟机——内部直接调 spice_main_channel_send_monitor_config()。
    // 典型用法:窗口缩放拖拽结束(mouseReleaseEvent)那一刻调用一次,不用
    // 再等那个反复被拖拽过程打断重置的定时器。返回值(通过日志打印)
    // 反映库内部这次调用是否真的发送成功——如果是 false,原因通常是
    // agent 没连接,或者虚拟机侧还没有任何一个 display 上报过有效尺寸
    // (参考 channel-main.c 里 timer_set_display() 的两个 g_return 分支)。
    void flushDisplayResolution();

    // 查询虚拟机里的 SPICE agent(spice-vdagent / Windows 下的 SPICE Guest
    // Tools 服务)是不是已经跟这边建立了连接——直接读 SpiceMainChannel 的
    // "agent-connected" 这个 GObject 属性。之所以专门加这个方法,是因为
    // updateDisplayResolution() 用的 spice_main_channel_update_display()
    // 调用本身不会检查/报告 agent 状态,真正决定"要不要真的把新分辨率发给
    // 虚拟机"的是它内部 1 秒防抖后触发的
    // spice_main_channel_send_monitor_config()——查过 spice-gtk 0.42 的
    // 源码(src/channel-main.c),这个函数一开头就是
    // `g_return_val_if_fail(c->agent_connected, FALSE)`,agent 没连接的话
    // 直接静默返回、什么都不发,不会有任何报错或提示。也就是说"调用了
    // updateDisplayResolution() 但虚拟机分辨率没变"这个现象,几乎肯定跟
    // agent 有没有连接直接相关,而不是我们这边发的调用有问题。
    bool isAgentConnected() const;

    // ---- 本地目录映射 ----
    //
    // 用的是 spice-client-glib 自带的 webdav 通道 + libphodav——跟 GTK 版
    // 客户端(SpiceGtkSession)共享目录用的是同一套底层机制,只是
    // SpiceGtkSession 本身依赖 GTK,这个 PoC 没有引入 GTK,所以在
    // SpiceClient 这一层直接对接 SpiceSession 的 "shared-dir"/
    // "share-dir-ro" 这两个 GObject 属性——查过本机装的这份
    // spice-client-glib-2.0(0.42)编译期确实链了 libphodav-3.0(ldd 确认
    // 过),而且这两个属性外加 "webdav-server" 都不在公开头文件里(只有
    // GTK-Doc 注释,没有导出成 C 函数),但用
    // g_object_class_find_property() 实测过确实存在、可以正常
    // g_object_set/get——GObject 属性系统本来就不要求每个属性都导出专门的
    // 存取函数。
    //
    // webdav 通道不是 SpiceSession 自动连的——翻过 spice-gtk 0.42 全部源码
    // 确认过,不像 usbredir 有 usb-device-manager.c、playback/record 有
    // spice-audio.c 各自的自动连接逻辑,webdav 完全没有,得我们自己在
    // onChannelNew() 里显式 spice_channel_connect()。这里做了双重保险:
    // 只有真正配置了共享目录(非空)才会去连这个通道,没配置的话通道对象
    // 即使被服务端创建出来(取决于虚拟机侧有没有配置 webdav 端口,不受这边
    // 控制)也不会真正打开,虚拟机侧看不到任何东西。
    void setSharedDirectory(const QString &localPath, bool readOnly = true);
    // 停止共享——等价于 setSharedDirectory(QString(), false),但语义上更
    // 直接。已经连上的 webdav 通道不会被重新断开(spice-gtk 没有提供反向
    // 断开单个已连接 channel 的公开 API),只是把内容置空,虚拟机那边理论
    // 上会看到共享目录变"空"了,但具体表现(挂载点是不是立刻刷新)取决于
    // 虚拟机侧的实现,这边验证不了,需要接真实虚拟机测试确认。
    void clearSharedDirectory();
    QString sharedDirectory() const;
    bool isSharedDirectoryReadOnly() const;
    // webdav 通道是不是已经建立——只反映"通道对象存在"(跟
    // isInputsChannelReady() 是同一个粒度,不是"用户此刻正在访问这个共享
    // 目录"那种更细的状态)。webdav 通道能不能出现完全取决于虚拟机侧有没有
    // 配置对应的 virtio-serial 端口,不受本地这边的共享目录配置影响。
    bool isWebdavChannelReady() const;

    // ---- 剪贴板共享 ----
    //
    // 用的是 SpiceMainChannel 自带的剪贴板信号(main-clipboard-selection-*
    // 这一组,GTK 版客户端 SpiceGtkSession 的剪贴板功能底层用的也是同一套
    // API,只是它接的是 GtkClipboard,这里接的是 Qt 的
    // QGuiApplication::clipboard())。这一版只做文本
    // (VD_AGENT_CLIPBOARD_UTF8_TEXT)——协议本身还支持图片/文件,但先覆盖
    // 最常用的复制粘贴文字,图片/文件留到以后再加。
    //
    // 不需要额外的公开方法/开关——这个功能是"自动挡"的:构造函数里直接
    // 监听 Qt 全局剪贴板的 QClipboard::dataChanged 信号,main channel 连上
    // 之后就自动开始双向同步(本地复制 -> 虚拟机能粘贴,虚拟机复制 ->
    // 本地能粘贴),不需要 UI 层显式调用任何东西来启用。跟
    // updateDisplayResolution() 一样依赖虚拟机侧配合(spice-vdagent /
    // Windows 下的 SPICE Guest Tools),没装的话这块功能就是静默不生效,不
    // 会报错。
    //
    // 已知限制,留给以后:1) 只做 CLIPBOARD 这一种选择(X11 还有 PRIMARY——
    // 鼠标选中即复制、中键粘贴那种,这个 PoC 不跟着转发);2) 没有实现
    // spice-gtk 里的 max-clipboard 大小限制检查,超大剪贴板内容(比如粘贴
    // 一整个很大的文件内容)理论上会原样转发,没有截断保护;3) 多个
    // SpiceClient 实例同时存在的场景(以后要支持同时连多个云电脑)下,
    // Qt 的全局剪贴板是进程级单例,每个 SpiceClient 各自监听会互相打架
    // (最后连的那个会"抢"到剪贴板同步权)——现在这个 PoC 同一时间只有一个
    // SpiceClient 活着,不受影响,但多连接架构落地时这里需要重新设计成
    // "只有当前聚焦的那个连接才同步剪贴板"。
    //
    // x/y 是相对当前渲染区域左上角的绝对坐标(client/absolute 鼠标模式,
    // 需要虚拟机侧有 usb-tablet 设备或 spice-vdagent 才能正常工作)。
    void sendMousePosition(int x, int y, int width, int height, int buttonMask);
    void sendMouseButtonPress(int button, int buttonMask);
    void sendMouseButtonRelease(int button, int buttonMask);
    // 相对鼠标模式(SPICE_MOUSE_MODE_SERVER)下用:dx/dy 是这次移动的増量,
    // 不是绝对坐标。跟 sendMousePosition() 不一样的是,这个不需要
    // width/height——协议本身就没有"画面尺寸"这个概念,纯粹是相对位移。
    void sendMouseMotion(int dx, int dy, int buttonMask);

    // 绝对/相对鼠标模式切换——SPICE 协议里叫 client mode(绝对,靠虚拟机侧
    // usb-tablet/vdagent 支持)和 server mode(相对,任何虚拟机都支持,
    // 传统 PS/2 风格)。这个不是本地状态,是要发协议消息问服务端"能不能
    // 切"(spice_main_channel_request_mouse_mode()),服务端支不支持取决于
    // 虚拟机侧当前挂了什么输入设备,不保证一定成功——真正切没切成功以
    // mouseModeChanged() 信号为准,不要在调完这个方法之后就假设已经生效。
    void requestMouseMode(bool relative);
    // 当前(服务端已确认、不是我们请求出去但还没回应的那个)是不是相对
    // 模式——还没连接、或者还没收到过服务端汇报的 mouse-mode 之前,默认
    // 当成绝对模式(false),这是最安全的默认值(虚拟机侧目前普遍装了
    // usb-tablet/vdagent,绝对模式应该总是可用)。
    bool isRelativeMouseMode() const;

    // ---- USB 重定向 ----
    //
    // 用的是 spice-client-glib 自带的 SpiceUsbDeviceManager(usb-device-
    // manager.h,libusbredirhost/libusbredirparser 撑起来的那一套,跟
    // usbredir 协议本身是同一个东西,不是我们自己另起炉灶),不需要额外
    // 链接库——pkg-config 出来的 spice-client-glib-2.0 本身就是拿这些库编的
    // (ldd 确认过链了 libusbredirhost.so.1/libusbredirparser.so.1/
    // libusb-1.0.so.0)。usbredir 通道本身是 usb-device-manager.c 内部监听
    // session 的 "channel-new" 自动连的(见 spiceclient.cpp 里
    // spice_usb_device_manager_get() 调用处的注释),不需要在我们自己的
    // onChannelNew() 里再处理一次。
    //
    // UsbDeviceInfo::handle 是内部 SpiceUsbDevice* 转出来的不透明句柄,只能
    // 原样传回 connectUsbDevice()/disconnectUsbDevice(),不能在外部做任何
    // 解读或算术运算——设备拔出(device-removed)之后这个句柄就失效了,
    // 失效后再传进来的话 connectUsbDevice()/disconnectUsbDevice() 会直接
    // 忽略(找不到对应缓存项)。
    struct UsbDeviceInfo {
        quintptr handle = 0;
        QString description;    // spice_usb_device_get_description() 的结果,人类可读
        bool isConnected = false;
        bool canRedirect = true; // false 通常是虚拟机侧没有空闲 usbredir 通道了
    };

    // manager 有没有创建成功——间接反映本机这份 spice-client-glib 编译时是
    // 不是真的带了 usbredir 支持(理论上不会是 false,因为链接期已经确认
    // 依赖库都在,这里只是留一道防线,创建失败时 UI 能给出明确提示而不是
    // 静默显示一个空列表)。
    bool isUsbRedirectionAvailable() const;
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
    // SPICE agent 变为"已连接"状态——对应 SpiceMainChannel 的
    // "agent-connected" GObject 属性从 false 变成 true 的那一刻(只在变成
    // true 时发出,变回 false 不发这个信号,目前用不到那个方向)。
    //
    // 存在这个信号的原因:分辨率同步用的
    // spice_main_channel_send_monitor_config() 内部有
    // `g_return_val_if_fail(c->agent_connected, FALSE)` 这道guard——也就是
    // 说,如果在 agent 就绪之前调 updateDisplayResolution()/
    // flushDisplayResolution(),这次调用会被静默丢弃,不会报错也不会重试。
    // 而 SpiceView::resizeEvent() 里发的第一次分辨率同步请求,时机上正好是
    // "窗口刚显示、连接刚建立"那会儿,agent 握手通常还没完成——于是这第一次
    // 请求就被吃掉了,虚拟机那边会一直停留在"上一次会话结束时的分辨率"
    // (比如上次是全屏 1920x1080),直到用户手动拖一下窗口边缘触发新的
    // resizeEvent() 才会补发一次正确的请求。
    //
    // 用这个信号在 agent 真正就绪的那一刻,主动用当前窗口尺寸补发一次
    // (走 flushDisplayResolution() 跳过 1 秒防抖,因为这是启动时的一次性
    // 补发,不是用户拖拽过程中的连续多次调用),就不用再靠用户手动 resize
    // 才能纠正过来了——具体接线在 main.cpp 里。
    void agentConnected();

    // 鼠标指针形状变化(image 是 RGBA、直通 alpha 的位图,hotspotX/Y 是
    // 指针热点在这张位图里的像素偏移)。
    //
    // 这几个信号只覆盖"客户端/绝对鼠标模式"(mouse-mode == CLIENT,这个
    // PoC 本来就要求虚拟机侧有 usb-tablet/spice-vdagent 才能正常工作,见
    // sendMousePosition() 的注释)——查过 spice-gtk 0.42 自己的参考实现
    // (src/spice-widget.c 的 cursor_set()/cursor_move())确认:在这个模式
    // 下,协议本身根本不会推送"指针位置"(cursor-move 信号不会触发,
    // spice-gtk 官方控件在这个模式下也是直接用 GTK/GDK 原生的窗口光标机制,
    // 让指针永远显示在本地物理鼠标所在的位置,不依赖服务端广播坐标)——
    // 位置完全由本地窗口的鼠标事件决定,只有"当前应该显示哪个图案"这个信息
    // 是从虚拟机侧来的。之前 cmcc_host_recorder 那边试过把光标叠加烘到视频
    // 像素里,结果就是因为拿不到位置更新,指针一直卡在左上角——根源就是这个
    // 协议行为,不是哪里写错了。所以这里改成正确的做法:形状从这几个信号拿,
    // 位置直接用 SpiceView 自己已经在追踪的本地鼠标坐标,两者在 SpiceView
    // 里合成后画在画面上面。
    void cursorShapeChanged(const QImage &image, int hotspotX, int hotspotY);
    void cursorHidden();

    // 只在 SPICE_MOUSE_MODE_SERVER(相对鼠标模式)下会触发——查了
    // channel-main.c 里 "mouse-mode" 属性的官方文档注释确认:client 模式下
    // 是"客户端发位置、服务端发形状",server 模式下反过来是"客户端发相对
    // 位移、服务端发位置 + 形状"。也就是说上面那几个"位置完全靠本地鼠标
    // 坐标决定"的结论只在 client/绝对模式下成立,一旦切到 server/相对模式,
    // 服务端会通过 SpiceCursorChannel 的 "cursor-move" 信号(之前一直没接,
    // 见 cursorShapeChanged 注释里的历史原因)把虚拟机侧实际的指针坐标
    // 推过来。x/y 是虚拟机画面像素坐标系(跟视频帧同一套坐标系,不是
    // widget 本地像素),SpiceView 要按跟 widgetToVmCoords() 相反的比例
    // 换算成 widget 坐标才能拿来画。
    void cursorPositionChanged(int x, int y);

    // 服务端确认过的鼠标模式发生变化——不管是我们自己调
    // requestMouseMode() 请求切换、还是虚拟机侧设备变化导致服务端主动
    // 切换,最终都从这个信号统一通知,SpiceView 只认这个信号来驱动实际
    // 的抓取/相对移动逻辑,不要在调完 requestMouseMode() 之后就自己假设
    // 已经切换成功。
    void mouseModeChanged(bool relative);

    // USB 设备列表发生变化(插入/拔出/连接状态变化)——UI 收到后重新调
    // listUsbDevices() 刷新显示即可,这个信号本身不带具体是哪个设备变了。
    void usbDeviceListChanged();
    // 某个设备重定向失败(连接或断开过程中出错)——description 用
    // spice_usb_device_get_description() 拿到的人类可读名字,方便直接
    // 显示给用户,不用 UI 自己再去反查是哪个设备。
    void usbDeviceError(const QString &description, const QString &message);

private slots:
    void pumpGlibMainLoop();
    // Qt 全局剪贴板内容变化时触发——见上面"剪贴板共享"那段注释。
    void handleLocalClipboardChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
