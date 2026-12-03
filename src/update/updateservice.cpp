#include "update/updateservice.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <optional>

#include "core/serverurl.h"

namespace
{
constexpr int kFirstCheckDelayMs = 8000; // 启动时别跟连接、同步抢网络
constexpr int kPeriodicIntervalMs = 6 * 60 * 60 * 1000;
constexpr int kRequestTimeoutMs = 15000;

const QString kAutoCheckKey = QStringLiteral("upgrade/autoCheck");
const QString kChannelKey = QStringLiteral("upgrade/channel");
// 设置页"已跳过的版本"一直读的就是这个 key，沿用，不改名。
const QString kSkippedKey = QStringLiteral("upgrade/skippedVersion");
const QString kLastCheckKey = QStringLiteral("upgrade/lastCheckedAt");

std::optional<UpdateService::InstallKind> &installKindOverride()
{
    static std::optional<UpdateService::InstallKind> kind;
    return kind;
}
} // namespace

void UpdateService::setInstallKindForTesting(InstallKind kind)
{
    installKindOverride() = kind;
}

bool UpdateService::isChecking() const
{
    return m_pending != nullptr;
}

void UpdateService::requestRestart(const QString &program, const QStringList &arguments)
{
    emit restartRequested(program, arguments);
}

UpdateService *UpdateService::instance()
{
    static QPointer<UpdateService> service;
    if (service == nullptr)
        service = new UpdateService(QCoreApplication::instance());
    return service;
}

UpdateService::UpdateService(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<ReleaseInfo>();
    m_network = new QNetworkAccessManager(this);
    m_periodic = new QTimer(this);
    m_periodic->setInterval(kPeriodicIntervalMs);
    connect(m_periodic, &QTimer::timeout, this, [this]() {
        if (autoCheckEnabled())
            checkNow(false);
    });
}

UpdateService::InstallKind UpdateService::installKind()
{
    if (installKindOverride().has_value())
        return *installKindOverride();
#ifdef Q_OS_WIN
    // Windows：用 Inno Setup 安装器装的，exe 旁边一定有它的卸载程序 unins000.exe
    // （packaging/windows/tatoterm.iss）。便携版 zip 解压出来的目录、开发构建都没有，归到
    // Unsupported——便携版是用户自己挑的目录，升级不该悄悄把它装成另一份"已安装"的程序。
    if (QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/unins000.exe")))
        return InstallKind::WindowsInstaller;
    return InstallKind::Unsupported;
#else
    // AppImage 运行时会把自己的路径放进 $APPIMAGE——这是 AppImage 规范给的，
    // 也是唯一可靠的判断办法（applicationFilePath() 指向的是挂载出来的临时
    // 目录里的可执行文件，替换它毫无意义）。
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        return InstallKind::AppImage;
    // deb：装在 /usr 下，并且 dpkg 的数据库里确实有这个包。两个条件都要——
    // 光看路径的话，手动 make install 到 /usr/local 也会被当成 deb。
    const QString exe = QCoreApplication::applicationFilePath();
    if (exe.startsWith(QStringLiteral("/usr/bin/")) && QFileInfo::exists(QStringLiteral("/var/lib/dpkg/info/tatoterm.list")))
        return InstallKind::Deb;
    return InstallKind::Unsupported;
#endif
}

QString UpdateService::platformId()
{
#if defined(Q_OS_MACOS)
    // 服务端对应 Platform.MACOS_X86_64 / MACOS_ARM64；QSysInfo 报 x86_64 / arm64。
    return QStringLiteral("macos-%1").arg(QSysInfo::currentCpuArchitecture());
#elif defined(Q_OS_WIN)
    // 原来写死 linux-：Windows 版去查会拿到 Linux 的 AppImage 当成"有新版本"。
    // 服务端对应 server/releases/models.py 的 Platform.WINDOWS_X86_64，只配 exe 格式。
    return QStringLiteral("windows-%1").arg(QSysInfo::currentCpuArchitecture());
#else
    return QStringLiteral("linux-%1").arg(QSysInfo::currentCpuArchitecture());
#endif
}

QString UpdateService::packageFormat()
{
#if defined(Q_OS_MACOS)
    // macOS 发 dmg；自动替换还没做，升级窗口先提供下载。
    return QStringLiteral("dmg");
#elif defined(Q_OS_WIN)
    // Windows 只发安装器。便携版/开发构建也按 exe 去查：至少能告诉用户"有新版本"，升级窗口里
    // 给浏览器下载地址。
    return QStringLiteral("exe");
#else
    // 开发构建没法自动安装，但照样按 AppImage 去查——至少能告诉开发者
    // "服务器上有新版本了"。
    return installKind() == InstallKind::Deb ? QStringLiteral("deb") : QStringLiteral("appimage");
#endif
}

QString UpdateService::currentVersion()
{
    return QCoreApplication::applicationVersion();
}

QString UpdateService::channel() const
{
    const QString value = QSettings().value(kChannelKey, QStringLiteral("stable")).toString();
    return value == QStringLiteral("beta") ? value : QStringLiteral("stable");
}

void UpdateService::setChannel(const QString &channel)
{
    const QString normalized = channel == QStringLiteral("beta") ? channel : QStringLiteral("stable");
    if (normalized == this->channel())
        return;
    QSettings().setValue(kChannelKey, normalized);
    // 换了渠道，之前查到的版本可能已经不适用了（从测试版切回稳定版时尤其如此）
    setAvailable(ReleaseInfo());
    checkNow(false);
}

bool UpdateService::autoCheckEnabled() const
{
    return QSettings().value(kAutoCheckKey, true).toBool();
}

void UpdateService::setAutoCheckEnabled(bool enabled)
{
    QSettings().setValue(kAutoCheckKey, enabled);
    if (enabled) {
        m_periodic->start();
        QTimer::singleShot(1000, this, [this]() { checkNow(false); });
    } else {
        m_periodic->stop();
    }
}

QString UpdateService::skippedVersion() const
{
    return QSettings().value(kSkippedKey).toString();
}

void UpdateService::setSkippedVersion(const QString &version)
{
    QSettings().setValue(kSkippedKey, version);
    if (m_available.version == version && !m_available.mandatory)
        setAvailable(ReleaseInfo());
}

void UpdateService::clearSkippedVersion()
{
    QSettings().remove(kSkippedKey);
    if (autoCheckEnabled())
        checkNow(false);
}

QDateTime UpdateService::lastCheckedAt() const
{
    return QSettings().value(kLastCheckKey).toDateTime();
}

void UpdateService::startAutoChecks()
{
    if (!autoCheckEnabled())
        return;
    m_periodic->start();
    QTimer::singleShot(kFirstCheckDelayMs, this, [this]() {
        if (autoCheckEnabled())
            checkNow(false);
    });
}

void UpdateService::checkNow(bool userInitiated)
{
    if (m_pending != nullptr) {
        // 自动检查还在路上时用户又点了"检查更新"：不另发请求，让这一次的结果
        // 按"用户发起"来汇报。
        if (userInitiated)
            m_pendingUserInitiated = true;
        return;
    }
    QUrl url(serverconfig::baseUrl() + QStringLiteral("/api/releases/check/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("channel"), channel());
    query.addQueryItem(QStringLiteral("platform"), platformId());
    // 参数名是 package 不是 format：format 是 DRF 的保留参数，见
    // server/releases/api.py 里的注释。
    query.addQueryItem(QStringLiteral("package"), packageFormat());
    query.addQueryItem(QStringLiteral("current"), currentVersion());
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setTransferTimeout(kRequestTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("TatoTerm/%1").arg(currentVersion()));
    m_pendingUserInitiated = userInitiated;
    QNetworkReply *reply = m_network->get(request);
    m_pending = reply;
    emit checkStarted(userInitiated);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() { handleReply(reply); });
}

void UpdateService::handleReply(QNetworkReply *reply)
{
    reply->deleteLater();
    m_pending = nullptr;
    const bool userInitiated = m_pendingUserInitiated;
    m_pendingUserInitiated = false;
    QSettings().setValue(kLastCheckKey, QDateTime::currentDateTime());

    const QByteArray body = reply->readAll();
    const QJsonObject obj = QJsonDocument::fromJson(body).object();
    if (reply->error() != QNetworkReply::NoError) {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString detail = obj.value(QStringLiteral("detail")).toString();
        emit checkFailed(status > 0 ? tr("服务器返回 %1%2")
                                          .arg(status)
                                          .arg(detail.isEmpty() ? QString() : QStringLiteral("：") + detail)
                                    : reply->errorString(),
                         userInitiated);
        return;
    }
    if (obj.isEmpty()) {
        emit checkFailed(tr("服务器返回的内容无法解析"), userInitiated);
        return;
    }
    if (!obj.value(QStringLiteral("update_available")).toBool()) {
        setAvailable(ReleaseInfo());
        emit upToDate(userInitiated);
        return;
    }

    ReleaseInfo info;
    info.version = obj.value(QStringLiteral("version")).toString();
    info.channel = obj.value(QStringLiteral("channel")).toString();
    info.notes = obj.value(QStringLiteral("notes")).toString();
    info.publishedAt = QDateTime::fromString(obj.value(QStringLiteral("published_at")).toString(), Qt::ISODateWithMs);
    info.mandatory = obj.value(QStringLiteral("mandatory")).toBool();
    const QJsonObject asset = obj.value(QStringLiteral("asset")).toObject();
    info.assetId = asset.value(QStringLiteral("id")).toString();
    info.assetUrl = asset.value(QStringLiteral("url")).toString();
    info.platform = asset.value(QStringLiteral("platform")).toString();
    info.packageFormat = asset.value(QStringLiteral("format")).toString();
    info.size = static_cast<qint64>(asset.value(QStringLiteral("size")).toDouble());
    info.sha256 = asset.value(QStringLiteral("sha256")).toString().toLower();
    info.signature = asset.value(QStringLiteral("signature")).toString();
    // 缺哈希或签名的包后面根本没法校验，与其提示一个装不上的版本，不如直接
    // 当成检查失败。
    if (!info.isValid() || info.assetUrl.isEmpty() || info.signature.isEmpty() || info.sha256.size() != 64) {
        emit checkFailed(tr("服务器返回的升级信息不完整"), userInitiated);
        return;
    }
    if (!userInitiated && !info.mandatory && info.version == skippedVersion()) {
        setAvailable(ReleaseInfo());
        emit upToDate(false);
        return;
    }
    setAvailable(info);
    emit updateAvailable(info, userInitiated);
}

void UpdateService::setAvailable(const ReleaseInfo &info)
{
    const bool wasValid = m_available.isValid();
    m_available = info;
    if (wasValid != info.isValid())
        emit availabilityChanged(info.isValid());
}
