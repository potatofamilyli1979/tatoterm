#include "vnc/vncclient.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QSettings>

#include "remotedisplay/clipboardpolicy.h"
#include "vnc/vncworker.h"

struct VncClient::Impl
{
    VncWorker *worker = nullptr;
};

VncClient::VncClient(QObject *parent) : QObject(parent), d(std::make_unique<Impl>())
{
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &VncClient::handleLocalClipboardChanged);
}

void VncClient::handleLocalClipboardChanged()
{
    if (m_applyingRemoteClipboard || d->worker == nullptr)
        return;
    if (!clipboardpolicy::allowLocalToRemote())
        return;
    const QString text = QGuiApplication::clipboard()->text();
    if (text.isEmpty())
        return;
    d->worker->queueClipboardText(text);
}

VncClient::~VncClient()
{
    disconnectFromHost();
}

void VncClient::connectToHost(const ConnectParams &params)
{
    disconnectFromHost();

    VncWorker::ConnectParams workerParams;
    workerParams.host = params.host;
    workerParams.port = params.port;
    workerParams.password = params.password;
    workerParams.proxy = params.proxy;
    workerParams.proxyPassword = params.proxyPassword;
    // 全局默认，不是每条连接单独配——每条连接单独配需要 ConnectionProfile
    // 的 protocolOptions 真的被读取，那是另一件事。
    {
        QSettings settings;
        workerParams.encoding = settings.value(QStringLiteral("remoteDesktop/vncEncoding"),
                                                QStringLiteral("tight")).toString()
                                        == QStringLiteral("zrle")
                                    ? VncWorker::ConnectParams::Encoding::Zrle
                                    : VncWorker::ConnectParams::Encoding::Tight;
        workerParams.viewOnly = settings.value(QStringLiteral("remoteDesktop/vncViewOnly"), false).toBool();
    }

    // 不给 QThread 传 parent(Qt 的父子内存管理跟"线程该在什么时候真正
    // 停下来"是两回事，混在一起容易在 disconnectFromHost() 手动 delete
    // 时跟 Qt 的自动删除撞车)——生命周期完全由这个类自己管:
    // disconnectFromHost() 里 requestStop()+wait() 确认线程真正退出之后
    // 才 delete。
    d->worker = new VncWorker(workerParams);
    connect(d->worker, &VncWorker::connected, this, &VncClient::connected);
    connect(d->worker, &VncWorker::serverDesktopName, this, &VncClient::serverDesktopName);
    connect(d->worker, &VncWorker::disconnected, this, &VncClient::disconnected);
    connect(d->worker, &VncWorker::errorOccurred, this, &VncClient::errorOccurred);
    connect(d->worker, &VncWorker::frameChanged, this, &VncClient::frameChanged);
    connect(d->worker, &VncWorker::cursorShapeChanged, this, &VncClient::cursorShapeChanged);
    // 远端 -> 本机的剪贴板。写不写进本机剪贴板在这里判，worker 只管转消息。
    connect(d->worker, &VncWorker::clipboardTextReceived, this, [this](const QString &text) {
        if (!clipboardpolicy::allowRemoteToLocal() || text.isEmpty())
            return;
        // 防回环：我们自己写进剪贴板会触发 dataChanged，不挡的话会把刚收到的
        // 内容原样再送回远端。跟 SpiceClient 的 applyingRemoteClipboard 是同
        // 一个套路。
        m_applyingRemoteClipboard = true;
        QGuiApplication::clipboard()->setText(text);
        m_applyingRemoteClipboard = false;
    });
    d->worker->start();
}

void VncClient::disconnectFromHost()
{
    if (d->worker == nullptr)
        return;
    d->worker->requestStop();
    d->worker->wait();
    delete d->worker;
    d->worker = nullptr;
}

void VncClient::sendPointerEvent(int x, int y, int buttonMask)
{
    if (d->worker != nullptr)
        d->worker->queuePointerEvent(x, y, buttonMask);
}

void VncClient::sendKeyEvent(quint32 keysym, bool down)
{
    if (d->worker != nullptr)
        d->worker->queueKeyEvent(keysym, down);
}
