#include "update/updateinstaller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>

#include <openssl/evp.h>

#include <cstdio>

#include "update/updateservice.h"

#ifndef TATOTERM_RELEASE_PUBKEY
#define TATOTERM_RELEASE_PUBKEY ""
#endif

namespace
{
QString &publicKeyOverride()
{
    static QString key;
    return key;
}

QStringList &debCommandOverride()
{
    static QStringList command;
    return command;
}

QString updatesDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/updates");
}

QString extensionFor(const QString &packageFormat)
{
    if (packageFormat == QStringLiteral("exe"))
        return QStringLiteral("exe");
    return packageFormat == QStringLiteral("deb") ? QStringLiteral("deb") : QStringLiteral("AppImage");
}
} // namespace

UpdateInstaller::UpdateInstaller(const ReleaseInfo &info, QObject *parent) : QObject(parent), m_info(info)
{
    m_network = new QNetworkAccessManager(this);
    const QString base = QStringLiteral("%1/TatoTerm-%2-%3.%4")
                             .arg(updatesDir(), m_info.version, m_info.platform, extensionFor(m_info.packageFormat));
    m_finalPath = base;
    m_partPath = base + QStringLiteral(".part");
}

UpdateInstaller::~UpdateInstaller()
{
    if (m_reply != nullptr)
        m_reply->abort();
    delete m_file;
}

QString UpdateInstaller::publicKey()
{
    return publicKeyOverride().isEmpty() ? QString::fromLatin1(TATOTERM_RELEASE_PUBKEY) : publicKeyOverride();
}

void UpdateInstaller::setPublicKeyForTesting(const QString &base64)
{
    publicKeyOverride() = base64;
}

void UpdateInstaller::setDebInstallCommandForTesting(const QStringList &program)
{
    debCommandOverride() = program;
}

bool UpdateInstaller::isSupported()
{
    return !publicKey().isEmpty() && UpdateService::installKind() != UpdateService::InstallKind::Unsupported;
}

QByteArray UpdateInstaller::manifest(const QString &version, const QString &platform, const QString &packageFormat,
                                     const QString &sha256Hex)
{
    return QStringLiteral("tatoterm-release-v1\n%1\n%2\n%3\n%4\n")
        .arg(version, platform, packageFormat, sha256Hex.toLower())
        .toUtf8();
}

bool UpdateInstaller::verifySignature(const QString &publicKeyBase64, const QByteArray &message,
                                      const QString &signatureBase64)
{
    const QByteArray key = QByteArray::fromBase64(publicKeyBase64.trimmed().toLatin1(),
                                                  QByteArray::AbortOnBase64DecodingErrors);
    const QByteArray signature = QByteArray::fromBase64(signatureBase64.trimmed().toLatin1(),
                                                        QByteArray::AbortOnBase64DecodingErrors);
    // Ed25519：公钥 32 字节、签名 64 字节。长度不对直接判失败，不交给 OpenSSL
    // 去猜。
    if (key.size() != 32 || signature.size() != 64)
        return false;
    EVP_PKEY *pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
                                                 reinterpret_cast<const unsigned char *>(key.constData()), key.size());
    if (pkey == nullptr)
        return false;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    // Ed25519 是"纯"签名算法：摘要算法传 nullptr，消息整段一次性给
    // EVP_DigestVerify——这也是为什么签的是一小段清单而不是整个安装包。
    const bool ok = ctx != nullptr && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, pkey) == 1
                    && EVP_DigestVerify(ctx, reinterpret_cast<const unsigned char *>(signature.constData()),
                                        static_cast<size_t>(signature.size()),
                                        reinterpret_cast<const unsigned char *>(message.constData()),
                                        static_cast<size_t>(message.size()))
                           == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return ok;
}

void UpdateInstaller::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(state);
}

void UpdateInstaller::fail(const QString &message)
{
    m_error = message;
    setState(State::Failed);
}

void UpdateInstaller::startDownload()
{
    if (m_state == State::Downloading || m_state == State::Installing)
        return;
    m_error.clear();
    if (reuseVerifiedDownload()) {
        setState(State::Ready);
        return;
    }
    if (!QDir().mkpath(updatesDir())) {
        fail(tr("建不了下载目录：%1").arg(updatesDir()));
        return;
    }
    delete m_file;
    m_file = new QFile(m_partPath);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("写不了下载文件：%1").arg(m_file->errorString()));
        return;
    }
    m_hash.reset();

    QNetworkRequest request{QUrl(m_info.assetUrl)};
    // 下载地址先 302 到 /media/ 下的真正文件。只跟随不降低安全性的重定向
    // （不允许 https → http）。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("TatoTerm/%1").arg(UpdateService::currentVersion()));
    m_reply = m_network->get(request);
    setState(State::Downloading);
    connect(m_reply, &QNetworkReply::readyRead, this, [this]() {
        const QByteArray chunk = m_reply->readAll();
        m_hash.addData(chunk);
        m_file->write(chunk);
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        emit downloadProgress(received, total > 0 ? total : m_info.size);
    });
    connect(m_reply, &QNetworkReply::finished, this, &UpdateInstaller::handleDownloadFinished);
}

bool UpdateInstaller::reuseVerifiedDownload()
{
    QFile file(m_finalPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return false;
    file.close();
    const QString sha = QString::fromLatin1(hash.result().toHex());
    // 跟下载完那一刻同样的两层校验。缓存目录是用户可写的，**不能**因为"之前
    // 验过"就信它——中间可能被别的东西换掉了。
    if (sha == m_info.sha256
        && verifySignature(publicKey(), manifest(m_info.version, m_info.platform, m_info.packageFormat, sha),
                           m_info.signature))
        return true;
    QFile::remove(m_finalPath);
    return false;
}

void UpdateInstaller::cancel()
{
    if (m_state != State::Downloading || m_reply == nullptr)
        return;
    m_reply->abort(); // finished 里按"已取消"处理
}

void UpdateInstaller::handleDownloadFinished()
{
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    reply->deleteLater();
    // 被 abort() 掉的请求设备已经关了，再 readAll() 只会打一条
    // "device not open" 警告——只在请求正常结束时收尾剩下的字节。
    if (reply->error() == QNetworkReply::NoError) {
        const QByteArray rest = reply->readAll();
        m_hash.addData(rest);
        m_file->write(rest);
    }
    m_file->close();

    if (reply->error() == QNetworkReply::OperationCanceledError) {
        QFile::remove(m_partPath);
        m_error = tr("已取消");
        setState(State::Idle);
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        QFile::remove(m_partPath);
        fail(tr("下载失败：%1").arg(reply->errorString()));
        return;
    }

    setState(State::Verifying);
    const QString sha = QString::fromLatin1(m_hash.result().toHex());
    if (sha != m_info.sha256) {
        QFile::remove(m_partPath);
        fail(tr("文件校验不一致（下载可能不完整或已损坏），请重试"));
        return;
    }
    // 真正决定"能不能装"的是这一步。清单里的版本号/平台/格式取自服务端的
    // 回答，sha 是**自己算出来的**——服务端没法让一个别的文件蒙混过关。
    const QByteArray message = manifest(m_info.version, m_info.platform, m_info.packageFormat, sha);
    if (!verifySignature(publicKey(), message, m_info.signature)) {
        QFile::remove(m_partPath);
        fail(tr("签名校验失败，已拒绝安装。这个安装包不是由 TatoTerm 发布者签名的。"));
        return;
    }
    QFile::remove(m_finalPath);
    if (!QFile::rename(m_partPath, m_finalPath)) {
        fail(tr("保存下载文件失败"));
        return;
    }
    setState(State::Ready);
}

void UpdateInstaller::install()
{
    if (m_state != State::Ready)
        return;
    switch (UpdateService::installKind()) {
    case UpdateService::InstallKind::AppImage:
        installAppImage();
        break;
    case UpdateService::InstallKind::Deb:
        installDeb();
        break;
    case UpdateService::InstallKind::WindowsInstaller:
        installWindowsSetup();
        break;
    case UpdateService::InstallKind::Unsupported:
        fail(tr("开发构建不能自动安装，安装包在：%1").arg(m_finalPath));
        break;
    }
}

void UpdateInstaller::installAppImage()
{
    setState(State::Installing);
    const QString target = qEnvironmentVariable("APPIMAGE");
    const QFileInfo targetInfo(target);
    if (target.isEmpty() || !targetInfo.exists()) {
        fail(tr("找不到当前运行的 AppImage 文件"));
        return;
    }
    // 先复制到**目标所在目录**再 rename：rename 只有在同一个文件系统里才是
    // 原子的，而下载缓存目录跟 AppImage 所在目录很可能不在一个文件系统上。
    // 原子替换保证任何时刻那个路径上要么是完整的旧版、要么是完整的新版，
    // 不会出现复制到一半、程序再也起不来的情况。
    const QString staging = targetInfo.absolutePath() + QStringLiteral("/.") + targetInfo.fileName()
                            + QStringLiteral(".new");
    QFile::remove(staging);
    if (!QFile::copy(m_finalPath, staging)) {
        fail(tr("没有权限写入 %1，请手动用新文件替换：%2").arg(targetInfo.absolutePath(), m_finalPath));
        return;
    }
    QFile::setPermissions(staging, QFile::permissions(target) | QFileDevice::ExeOwner | QFileDevice::ExeGroup
                                       | QFileDevice::ExeOther | QFileDevice::ReadOwner);
    // QFile::rename 不肯覆盖已存在的目标，只能直接用 POSIX rename()——它在
    // 同一文件系统内原子地替换目标。正在运行的旧版不受影响：它挂载的是旧的
    // inode，直到进程退出。
    if (std::rename(QFile::encodeName(staging).constData(), QFile::encodeName(target).constData()) != 0) {
        QFile::remove(staging);
        fail(tr("替换 %1 失败，请手动用新文件替换：%2").arg(target, m_finalPath));
        return;
    }
    m_restartProgram = target;
    setState(State::Installed);
}

void UpdateInstaller::installDeb()
{
    setState(State::Installing);
    // apt-get 而不是 dpkg -i：新版本多了依赖时 apt 会一起装上，dpkg 只会报错
    // 留下一个半配置的包。pkexec 会弹系统的授权框。
    QStringList command = debCommandOverride();
    if (command.isEmpty())
        command = {QStringLiteral("pkexec"), QStringLiteral("apt-get"), QStringLiteral("install"), QStringLiteral("-y")};
    command << m_finalPath;
    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        const QString output = QString::fromLocal8Bit(m_process->readAll()).trimmed();
        m_process->deleteLater();
        m_process = nullptr;
        if (status != QProcess::NormalExit) {
            fail(tr("安装程序异常退出"));
            return;
        }
        // pkexec：126 = 用户关掉了授权框 / 授权失败，127 = 没通过认证
        if (exitCode == 126 || exitCode == 127) {
            fail(tr("没有获得安装授权，已取消"));
            return;
        }
        if (exitCode != 0) {
            fail(tr("安装失败（退出码 %1）：%2").arg(exitCode).arg(output.right(300)));
            return;
        }
        m_restartProgram = QCoreApplication::applicationFilePath();
        setState(State::Installed);
    });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(tr("启动安装程序失败（没有 pkexec？）"));
    });
    m_process->start(command.takeFirst(), command);
}

void UpdateInstaller::installWindowsSetup()
{
    // Windows 上正在运行的 exe/DLL 被锁着，不能像 AppImage 那样边跑边原子替换，也没有 apt 那种
    // 外部包管理器。交给 Inno Setup 安装器（packaging/windows/tatoterm.iss）：本进程先退出（跟托盘
    // "退出"同一套，有活动会话会先让用户确认，用户取消就什么都不发生，包还留在缓存里），退出前
    // 把安装器拉起来。参数：
    //   /SILENT /SUPPRESSMSGBOXES /SP-  只显示进度，不问任何问题
    //   /NORESTART                      不重启系统
    //   /CLOSEAPPLICATIONS              本进程万一还没退干净，用 Restart Manager 关掉，文件才换得了
    //   /RELAUNCH=1                     装完重新打开 TatoTerm（iss 里的 ShouldRelaunch，只认这个参数）
    //   /ALLUSERS | /CURRENTUSER        跟现有安装保持同一个范围：安装器默认按当前用户装，原来是给
    //                                   所有用户装在 Program Files 下的话，不带 /ALLUSERS 会在另一个
    //                                   目录再装出一份（/ALLUSERS 会弹 UAC）
    const QString appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    bool allUsers = false;
    for (const char *variable : {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"}) {
        const QString dir = QDir::cleanPath(QDir::fromNativeSeparators(qEnvironmentVariable(variable)));
        if (!dir.isEmpty() && dir != QStringLiteral(".")
            && appDir.startsWith(dir + QLatin1Char('/'), Qt::CaseInsensitive))
            allUsers = true;
    }
    m_restartProgram = m_finalPath;
    m_restartArguments = {QStringLiteral("/SILENT"),
                          QStringLiteral("/SUPPRESSMSGBOXES"),
                          QStringLiteral("/SP-"),
                          QStringLiteral("/NORESTART"),
                          QStringLiteral("/CLOSEAPPLICATIONS"),
                          QStringLiteral("/RELAUNCH=1"),
                          allUsers ? QStringLiteral("/ALLUSERS") : QStringLiteral("/CURRENTUSER")};
    UpdateService::instance()->requestRestart(m_restartProgram, m_restartArguments);
}
