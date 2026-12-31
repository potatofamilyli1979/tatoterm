#include "rdp/rdpclient.h"
#include "rdp/rdpworker.h"

#include <QClipboard>
#include <QDebug>
#include <QTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>

#include "remotedisplay/clipboardpolicy.h"

namespace
{
QByteArray imageSignature(const QImage &image)
{
    return QByteArrayLiteral("image:") + QByteArray::number(image.width()) + QByteArrayLiteral("x")
           + QByteArray::number(image.height()) + QByteArrayLiteral(":")
           + QByteArray::number(quint64(image.cacheKey()));
}

QByteArray textSignature(const QString &text)
{
    return QByteArrayLiteral("text:") + text.toUtf8();
}
} // namespace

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
    QByteArray lastLocalClipboardSignature;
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
    connect(d->worker, &RdpWorker::clipboardImageReceived, this, &RdpClient::handleRemoteClipboardImage);
    connect(d->worker, &RdpWorker::clipboardFilesReceived, this, &RdpClient::handleRemoteClipboardFiles);
    // BlockingQueuedConnection——见 rdpworker.h 里
    // certificateVerificationRequested() 的注释，worker 线程发这个信号会
    // 一直阻塞，直到这个槽在 GUI 线程跑完并写好 outAccepted。
    connect(d->worker, &RdpWorker::certificateVerificationRequested, this,
            &RdpClient::handleWorkerCertificateVerificationRequested, Qt::BlockingQueuedConnection);
    // 连上之前本机已有的剪贴板内容也先交给 worker，连上后服务端来要就能拿到。
    if (clipboardpolicy::allowLocalToRemote()) {
        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        QStringList files;
        if (mime != nullptr && mime->hasUrls()) {
            for (const QUrl &url : mime->urls()) {
                if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
                    files.append(url.toLocalFile());
            }
        }
        if (!files.isEmpty()) {
            d->worker->queueClipboardFiles(files);
            d->lastLocalClipboardSignature = QByteArrayLiteral("files:") + files.join(QLatin1Char('\n')).toUtf8();
        } else if (mime != nullptr && mime->hasImage()) {
            const QImage image = qvariant_cast<QImage>(mime->imageData());
            d->worker->queueClipboardImage(image);
            d->lastLocalClipboardSignature = imageSignature(image);
        } else {
            d->lastLocalClipboard = QGuiApplication::clipboard()->text();
            d->worker->queueClipboardText(d->lastLocalClipboard);
            d->lastLocalClipboardSignature = textSignature(d->lastLocalClipboard);
        }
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

void RdpClient::requestDesktopSize(int width, int height, int scaleFactor)
{
    if (d->worker != nullptr)
        d->worker->requestDesktopSize(width, height, scaleFactor);
}

bool RdpClient::displayControlAvailable() const
{
    return d->worker != nullptr && d->worker->hasDisplayControlChannel();
}

void RdpClient::handleLocalClipboardChanged()
{
    if (d->applyingRemoteClipboard || d->worker == nullptr || !clipboardpolicy::allowLocalToRemote())
        return;
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    QStringList files;
    if (mime != nullptr && mime->hasUrls()) {
        for (const QUrl &url : mime->urls()) {
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
                files.append(url.toLocalFile());
        }
    }
    if (!files.isEmpty()) {
        const QByteArray signature = QByteArrayLiteral("files:") + files.join(QLatin1Char('\n')).toUtf8();
        if (signature == d->lastLocalClipboardSignature)
            return;
        d->lastLocalClipboardSignature = signature;
        d->lastLocalClipboard.clear();
        qInfo() << "[rdpclient] 本机剪贴板文件，交给 worker:" << files.size();
        d->worker->queueClipboardFiles(files);
        return;
    }
    if (mime != nullptr && mime->hasImage()) {
        const QImage image = qvariant_cast<QImage>(mime->imageData());
        if (image.isNull())
            return;
        // 用图片尺寸 + cacheKey 做去重；cacheKey 对同一 QImage 稳定，轮询
        // 不会每 500ms 重发一次。
        const QByteArray signature = imageSignature(image);
        if (signature == d->lastLocalClipboardSignature)
            return;
        d->lastLocalClipboardSignature = signature;
        d->lastLocalClipboard.clear();
        qInfo() << "[rdpclient] 本机剪贴板图片，交给 worker:" << image.size();
        d->worker->queueClipboardImage(image);
        return;
    }

    const QString text = QGuiApplication::clipboard()->text();
    const QByteArray signature = textSignature(text);
    if (signature == d->lastLocalClipboardSignature)
        return;
    d->lastLocalClipboardSignature = signature;
    if (text == d->lastLocalClipboard)
        return;
    d->lastLocalClipboard = text;
    qInfo() << "[rdpclient] 本机剪贴板变化，交给 worker: chars" << text.size();
    d->worker->queueClipboardText(text);
}

void RdpClient::handleRemoteClipboardImage(const QImage &image)
{
    if (image.isNull() || !clipboardpolicy::allowRemoteToLocal())
        return;
    d->applyingRemoteClipboard = true;
    QGuiApplication::clipboard()->setImage(image);
    d->applyingRemoteClipboard = false;
    // 读回实际写进剪贴板的 QImage 再算签名，避免桌面环境复制 QImage 后
    // cacheKey 变化，下一次轮询把同一张图又发回远端。
    const QMimeData *current = QGuiApplication::clipboard()->mimeData();
    const QImage actual = current != nullptr && current->hasImage()
                              ? qvariant_cast<QImage>(current->imageData())
                              : image;
    d->lastLocalClipboardSignature = imageSignature(actual);
    d->lastLocalClipboard.clear();
    qInfo() << "[rdpclient] 远端图片已写入本机剪贴板:" << image.size();
}

void RdpClient::handleRemoteClipboardFiles(const QStringList &paths)
{
    if (paths.isEmpty() || !clipboardpolicy::allowRemoteToLocal())
        return;
    QList<QUrl> urls;
    for (const QString &path : paths)
        urls.append(QUrl::fromLocalFile(path));
    auto *mime = new QMimeData;
    mime->setUrls(urls);
    d->applyingRemoteClipboard = true;
    QGuiApplication::clipboard()->setMimeData(mime);
    d->applyingRemoteClipboard = false;
    d->lastLocalClipboardSignature = QByteArrayLiteral("files:") + paths.join(QLatin1Char('\n')).toUtf8();
    d->lastLocalClipboard.clear();
    qInfo() << "[rdpclient] 远端文件已写入本机剪贴板:" << paths.size();
}

void RdpClient::handleRemoteClipboardText(const QString &text)
{
    if (text.isEmpty() || !clipboardpolicy::allowRemoteToLocal())
        return;
    if (QGuiApplication::clipboard()->text() == text)
        return;
    d->lastLocalClipboard = text;
    d->lastLocalClipboardSignature = textSignature(text);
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
