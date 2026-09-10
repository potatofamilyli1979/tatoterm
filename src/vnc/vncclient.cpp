#include "vnc/vncclient.h"

#include <QSettings>
#include "vnc/vncworker.h"

struct VncClient::Impl
{
    VncWorker *worker = nullptr;
};

VncClient::VncClient(QObject *parent) : QObject(parent), d(std::make_unique<Impl>()) {}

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
    connect(d->worker, &VncWorker::disconnected, this, &VncClient::disconnected);
    connect(d->worker, &VncWorker::errorOccurred, this, &VncClient::errorOccurred);
    connect(d->worker, &VncWorker::frameChanged, this, &VncClient::frameChanged);
    connect(d->worker, &VncWorker::cursorShapeChanged, this, &VncClient::cursorShapeChanged);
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
