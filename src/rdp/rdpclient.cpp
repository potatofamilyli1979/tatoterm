#include "rdp/rdpclient.h"
#include "rdp/rdpworker.h"

#include <QClipboard>
#include <QDebug>
#include <QTimer>
#include <QGuiApplication>

#include "remotedisplay/clipboardpolicy.h"

struct RdpClient::Impl
{
    RdpWorker *worker = nullptr;
    // 远端 → 本机写剪贴板时置位，防止 QClipboard::dataChanged 再把同一段
    // 文本发回远端，形成来回循环。
    bool applyingRemoteClipboard = false;
    // 某些 X11/桌面组合下 QClipboard::dataChanged 在本进程收不到别的应用
    // 复制事件；定时轮询兜底，文本变化才入队。500ms 对剪贴板足够，开销可忽略。
    QTimer *clipboardPoll = nullptr;
    QString lastLocalClipboard;
};

RdpClient::RdpClient(QObject *parent) : QObject(parent), d(std::make_unique<Impl>())
{
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this,
            &RdpClient::handleLocalClipboardChanged);
    d->clipboardPoll = new QTimer(this);
    d->clipboardPoll->setInterval(500);
    connect(d->clipboardPoll, &QTimer::timeout, this, &RdpClient::handleLocalClipboardChanged);
    d->clipboardPoll->start();
}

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
    connect(d->worker, &RdpWorker::clipboardTextReceived, this, &RdpClient::handleRemoteClipboardText);
    // BlockingQueuedConnection——见 rdpworker.h 里
    // certificateVerificationRequested() 的注释，worker 线程发这个信号会
    // 一直阻塞，直到这个槽在 GUI 线程跑完并写好 outAccepted。
    connect(d->worker, &RdpWorker::certificateVerificationRequested, this,
            &RdpClient::handleWorkerCertificateVerificationRequested, Qt::BlockingQueuedConnection);
    // 连上之前本机已有的剪贴板内容也先交给 worker，连上后服务端来要就能拿到。
    if (clipboardpolicy::allowLocalToRemote()) {
        d->lastLocalClipboard = QGuiApplication::clipboard()->text();
        d->worker->queueClipboardText(d->lastLocalClipboard);
    }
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

void RdpClient::sendLocalClipboardText()
{
    if (d->worker == nullptr)
        return;
    const QString text = QGuiApplication::clipboard()->text();
    if (text.isEmpty()) {
        qInfo() << "[rdpclient] 手动发送剪贴板：本机剪贴板为空";
        return;
    }
    qInfo() << "[rdpclient] 手动发送剪贴板到远端，字符数" << text.size();
    d->worker->queueUnicodeText(text);
}

void RdpClient::sendKeyEvent(quint32 rdpScancode, bool down)
{
    if (d->worker != nullptr)
        d->worker->queueKeyEvent(rdpScancode, down);
}

void RdpClient::handleLocalClipboardChanged()
{
    if (d->applyingRemoteClipboard || d->worker == nullptr || !clipboardpolicy::allowLocalToRemote())
        return;
    const QString text = QGuiApplication::clipboard()->text();
    if (text == d->lastLocalClipboard)
        return;
    d->lastLocalClipboard = text;
    qInfo() << "[rdpclient] 本机剪贴板变化，交给 worker: chars" << text.size();
    d->worker->queueClipboardText(text);
}

void RdpClient::handleRemoteClipboardText(const QString &text)
{
    if (text.isEmpty() || !clipboardpolicy::allowRemoteToLocal())
        return;
    if (QGuiApplication::clipboard()->text() == text)
        return;
    d->lastLocalClipboard = text;
    d->applyingRemoteClipboard = true;
    QGuiApplication::clipboard()->setText(text);
    d->applyingRemoteClipboard = false;
}

void RdpClient::handleWorkerCertificateVerificationRequested(QString host, quint16 port, QString commonName,
                                                               QString fingerprint, bool *outAccepted)
{
    // 这个槽本身就是在 GUI 线程执行的(BlockingQueuedConnection 保证)，
    // 直接同步 emit 转发给 RdpSession 就行——RdpClient 跟 RdpSession 都在
    // GUI 线程，这一跳是普通 connect()，自动是 DirectConnection。
    emit certificateVerificationRequested(host, port, commonName, fingerprint, outAccepted);
}
