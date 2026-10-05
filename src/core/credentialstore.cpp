#include "core/credentialstore.h"

#include <QDebug>
#include <QEventLoop>
#include <QUuid>

#ifdef TATOTERM_HAVE_DBUS
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#endif
// Qt6Keychain 的 CMake 包只把 /usr/include 加进 include 路径(不是
// /usr/include/qt6keychain)，头文件必须带上子目录前缀，`#include
// <keychain.h>` 会找不到。
#include <qt6keychain/keychain.h>

const QString CredentialStore::kService = QStringLiteral("tatoterm");

#ifdef TATOTERM_HAVE_DBUS
// ---------------------------------------------------------------------------
// Secret Service 直读兜底（只在 Linux 上编译）
//
// 为什么需要：qtkeychain 在 Linux 上按桌面环境选后端(KDE 用 KWallet，其余用
// Secret Service)。用户换桌面之后，旧密码留在另一个密钥库里，当前后端读不到。
// 这里绕过 qtkeychain 直接按 Secret Service 的 DBus 接口读一次——属性名跟
// qtkeychain 自己写入时用的一致：server=服务名、user=键名(实测它写进
// gnome-keyring 的条目就是这两个属性)。
//
// 只读，不删原条目：用户可能还会切回去，原来的密钥库里留着不碍事。
// ---------------------------------------------------------------------------
struct SecretServiceValue
{
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString contentType;
};

QDBusArgument &operator<<(QDBusArgument &argument, const SecretServiceValue &v)
{
    argument.beginStructure();
    argument << v.session << v.parameters << v.value << v.contentType;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, SecretServiceValue &v)
{
    argument.beginStructure();
    argument >> v.session >> v.parameters >> v.value >> v.contentType;
    argument.endStructure();
    return argument;
}
#endif

CredentialStore::CredentialStore(QObject *parent) : QObject(parent) {}

QString CredentialStore::newCredentialRef()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void CredentialStore::store(const QString &key, const QString &secret,
                             std::function<void(bool ok, QString errorString)> callback)
{
    auto *job = new QKeychain::WritePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    job->setTextData(secret);
    connect(job, &QKeychain::Job::finished, this, [callback](QKeychain::Job *finishedJob) {
        if (callback)
            callback(finishedJob->error() == QKeychain::NoError, finishedJob->errorString());
    });
    job->start();
}

void CredentialStore::load(const QString &key, std::function<void(bool ok, QString secret)> callback)
{
    auto *job = new QKeychain::ReadPasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    connect(job, &QKeychain::Job::finished, this, [this, key, callback](QKeychain::Job *finishedJob) {
        auto *readJob = qobject_cast<QKeychain::ReadPasswordJob *>(finishedJob);
        const bool ok = readJob != nullptr && readJob->error() == QKeychain::NoError;
        if (ok) {
            if (callback)
                callback(true, readJob->textData());
            return;
        }

        // 当前后端里没有——可能是换过桌面环境，密码还留在另一个密钥库里。
        // 见头文件里的说明。
        QString source;
        const QString migrated = readFromOtherKeychain(key, &source);
        if (!migrated.isEmpty()) {
            qInfo() << "[credentials] 当前密钥链里没有这条密码，从" << source << "读到并写回:" << key;
            // fire-and-forget：写回失败也不影响这次取用，下次再试一遍。
            store(key, migrated, [key](bool stored, QString error) {
                if (!stored)
                    qWarning() << "[credentials] 写回当前密钥链失败:" << key << error;
            });
            if (callback)
                callback(true, migrated);
            return;
        }

        qWarning() << "[credentials] 系统密钥链里没有这条连接的密码:" << key
                   << (finishedJob != nullptr ? finishedJob->errorString() : QString());
        if (callback)
            callback(false, QString());
    });
    job->start();
}

// 绕过 qtkeychain，直接问两个密钥库要一条密码：先 Secret Service(gnome-keyring 等)，
// 再 KWallet。两个方向都要有——从 GNOME 切到 KDE 的用户密码在 Secret Service 里，
// 反过来从 KDE 切回 GNOME 的在 KWallet 里。当前后端那一个在这之前已经失败过了，
// 再问一次也只是多一次本机 DBus 调用，不值得为"跳过它"引入桌面环境判断。
//
// 读不到(服务不在、条目不存在、需要弹框解锁)一律返回空字符串，调用方按"没有保存过
// 密码"处理。
QString CredentialStore::readFromOtherKeychain(const QString &key, QString *source)
{
#ifdef TATOTERM_HAVE_DBUS
    const QString fromSecretService = readFromSecretService(key);
    if (!fromSecretService.isEmpty()) {
        if (source != nullptr)
            *source = QStringLiteral("Secret Service");
        return fromSecretService;
    }
    const QString fromKWallet = readFromKWallet(key);
    if (!fromKWallet.isEmpty() && source != nullptr)
        *source = QStringLiteral("KWallet");
    return fromKWallet;
#else
    Q_UNUSED(key);
    Q_UNUSED(source);
    return QString();
#endif
}

// Secret Service(org.freedesktop.secrets)。属性名跟 qtkeychain 自己写入时一致：
// server=服务名、user=键名。
QString CredentialStore::readFromSecretService(const QString &key)
{
#ifdef TATOTERM_HAVE_DBUS
    static const bool registered = []() {
        qDBusRegisterMetaType<SecretServiceValue>();
        // SearchItems 的参数是 a{ss}。QVariantMap(a{sv}) 是 Qt 内置支持的，
        // QMap<QString,QString> 不是，不注册的话 QDBusMarshaller 直接拒绝序列化，
        // 调用会以"参数类型没注册"失败（实测踩过，日志里是
        // "type 'QMap<QString,QString>' is not registered with D-Bus"）。
        qDBusRegisterMetaType<QMap<QString, QString>>();
        return true;
    }();
    Q_UNUSED(registered);

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return QString();
    QDBusInterface service(QStringLiteral("org.freedesktop.secrets"), QStringLiteral("/org/freedesktop/secrets"),
                           QStringLiteral("org.freedesktop.Secret.Service"), bus);
    if (!service.isValid())
        return QString(); // 这台机器上没有 Secret Service(纯 KDE 环境很常见)

    // plain 会话：密码明文经 DBus 传回。dh-ietf1024-sha256-aes128-cbc-pkcs7 那种
    // 加密会话要自己做 DH 协商，而这里本来就是本机会话总线，plain 是 qtkeychain
    // 自己的 libsecret 后端等价的做法。
    QDBusMessage sessionReply =
        service.call(QStringLiteral("OpenSession"), QStringLiteral("plain"),
                     QVariant::fromValue(QDBusVariant(QString())));
    if (sessionReply.type() != QDBusMessage::ReplyMessage || sessionReply.arguments().size() < 2)
        return QString();
    const QDBusObjectPath sessionPath = sessionReply.arguments().at(1).value<QDBusObjectPath>();

    QMap<QString, QString> attributes;
    attributes.insert(QStringLiteral("server"), kService);
    attributes.insert(QStringLiteral("user"), key);
    QDBusMessage searchReply = service.call(QStringLiteral("SearchItems"), QVariant::fromValue(attributes));
    QString secret;
    if (searchReply.type() == QDBusMessage::ReplyMessage && !searchReply.arguments().isEmpty()) {
        const QList<QDBusObjectPath> unlocked =
            qdbus_cast<QList<QDBusObjectPath>>(searchReply.arguments().at(0));
        if (!unlocked.isEmpty()) {
            QDBusInterface item(QStringLiteral("org.freedesktop.secrets"), unlocked.first().path(),
                                QStringLiteral("org.freedesktop.Secret.Item"), bus);
            QDBusMessage secretReply = item.call(QStringLiteral("GetSecret"), QVariant::fromValue(sessionPath));
            if (secretReply.type() == QDBusMessage::ReplyMessage && !secretReply.arguments().isEmpty()) {
                const SecretServiceValue value = qdbus_cast<SecretServiceValue>(secretReply.arguments().at(0));
                secret = QString::fromUtf8(value.value);
            }
        }
        // 锁着的条目这里不处理：解锁要弹系统对话框，发生在连接建立的同步路径上
        // (loadSync)，弹框会把界面卡住。用户解锁过一次之后下次自然能读到。
    }

    QDBusInterface session(QStringLiteral("org.freedesktop.secrets"), sessionPath.path(),
                           QStringLiteral("org.freedesktop.Secret.Session"), bus);
    session.call(QStringLiteral("Close"));
    return secret;
#else
    Q_UNUSED(key);
    return QString();
#endif
}

// KWallet(org.kde.kwalletd6)。qtkeychain 的 KWallet 后端把条目放在以服务名命名的
// 文件夹下，键名就是 credentialRef，所以这里按同样的位置取。
QString CredentialStore::readFromKWallet(const QString &key)
{
#ifdef TATOTERM_HAVE_DBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return QString();
    QDBusInterface wallet(QStringLiteral("org.kde.kwalletd6"), QStringLiteral("/modules/kwalletd6"),
                          QStringLiteral("org.kde.KWallet"), bus);
    if (!wallet.isValid())
        return QString(); // 没有 KWallet(纯 GNOME 环境很常见)

    QDBusReply<QString> nameReply = wallet.call(QStringLiteral("networkWallet"));
    const QString walletName = nameReply.isValid() ? nameReply.value() : QStringLiteral("kdewallet");

    // **钱包没打开就不碰**：open() 在钱包锁着时会弹系统解锁框，而取密码发生在建立
    // 连接的同步路径上(loadSync)，弹框会把界面卡住。跟上面"锁着的 Secret Service
    // 条目不解锁"是同一条原则——用户自己解锁过之后，下次连接自然就读到了。
    QDBusReply<bool> openReply = wallet.call(QStringLiteral("isOpen"), walletName);
    if (!openReply.isValid() || !openReply.value())
        return QString();

    QDBusReply<int> handleReply = wallet.call(QStringLiteral("open"), walletName, qlonglong(0), kService);
    if (!handleReply.isValid() || handleReply.value() < 0)
        return QString();
    const int handle = handleReply.value();

    QString secret;
    QDBusReply<bool> hasFolder = wallet.call(QStringLiteral("hasFolder"), handle, kService, kService);
    if (hasFolder.isValid() && hasFolder.value()) {
        QDBusReply<QString> read = wallet.call(QStringLiteral("readPassword"), handle, kService, key, kService);
        if (read.isValid())
            secret = read.value();
    }
    wallet.call(QStringLiteral("close"), handle, false, kService);
    return secret;
#else
    Q_UNUSED(key);
    return QString();
#endif
}

QString CredentialStore::loadSync(const QString &key)
{
    QString result;
    QEventLoop loop;
    load(key, [&result, &loop](bool ok, QString secret) {
        if (ok)
            result = secret;
        loop.quit();
    });
    loop.exec();
    return result;
}

void CredentialStore::remove(const QString &key)
{
    auto *job = new QKeychain::DeletePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    // fire-and-forget：删除失败(比如条目本来就不存在)不影响调用方，不需要回调。
    job->start();
}
