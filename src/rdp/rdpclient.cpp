#include "rdp/rdpclient.h"
#include "rdp/rdpworker.h"

struct RdpClient::Impl
{
    RdpWorker *worker = nullptr;
};

RdpClient::RdpClient(QObject *parent) : QObject(parent), d(std::make_unique<Impl>()) {}

RdpClient::~RdpClient()
{
    disconnectFromHost();
}

void RdpClient::connectToHost(const ConnectParams &params)
{
    disconnectFromHost();

    RdpWorker::ConnectParams workerParams;
    workerParams.host = params.host;
    workerParams.port = params.port;
    workerParams.username = params.username;
    workerParams.domain = params.domain;
    workerParams.password = params.password;
    workerParams.desktopWidth = params.desktopWidth;
    workerParams.desktopHeight = params.desktopHeight;
    workerParams.proxy = params.proxy;
    workerParams.proxyPassword = params.proxyPassword;

    // 不给 QThread 传 parent——跟 VncClient::connectToHost() 同一个理由，
    // 生命周期完全由 disconnectFromHost() 自己的 requestStop()+wait()+
    // delete 管理，不跟 Qt 的父子自动删除混在一起。
    d->worker = new RdpWorker(workerParams);
    connect(d->worker, &RdpWorker::connected, this, &RdpClient::connected);
    connect(d->worker, &RdpWorker::disconnected, this, &RdpClient::disconnected);
    connect(d->worker, &RdpWorker::errorOccurred, this, &RdpClient::errorOccurred);
    connect(d->worker, &RdpWorker::frameChanged, this, &RdpClient::frameChanged);
    connect(d->worker, &RdpWorker::cursorShapeChanged, this, &RdpClient::cursorShapeChanged);
    connect(d->worker, &RdpWorker::cursorHidden, this, &RdpClient::cursorHidden);
    // BlockingQueuedConnection——见 rdpworker.h 里
    // certificateVerificationRequested() 的注释，worker 线程发这个信号会
    // 一直阻塞，直到这个槽在 GUI 线程跑完并写好 outAccepted。
    connect(d->worker, &RdpWorker::certificateVerificationRequested, this,
            &RdpClient::handleWorkerCertificateVerificationRequested, Qt::BlockingQueuedConnection);
    d->worker->start();
}

void RdpClient::disconnectFromHost()
{
    if (d->worker == nullptr)
        return;
    d->worker->requestStop();
    d->worker->wait();
    delete d->worker;
    d->worker = nullptr;
}

void RdpClient::sendMouseEvent(quint16 flags, quint16 x, quint16 y)
{
    if (d->worker != nullptr)
        d->worker->queueMouseEvent(flags, x, y);
}

void *RdpClient::debugSettingsHandle() const
{
    return d->worker != nullptr ? d->worker->debugSettingsHandle() : nullptr;
}

void RdpClient::sendKeyEvent(quint32 rdpScancode, bool down)
{
    if (d->worker != nullptr)
        d->worker->queueKeyEvent(rdpScancode, down);
}

void RdpClient::handleWorkerCertificateVerificationRequested(QString host, quint16 port, QString commonName,
                                                               QString fingerprint, bool *outAccepted)
{
    // 这个槽本身就是在 GUI 线程执行的(BlockingQueuedConnection 保证)，
    // 直接同步 emit 转发给 RdpSession 就行——RdpClient 跟 RdpSession 都在
    // GUI 线程，这一跳是普通 connect()，自动是 DirectConnection。
    emit certificateVerificationRequested(host, port, commonName, fingerprint, outAccepted);
}
