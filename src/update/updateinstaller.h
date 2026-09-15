#pragma once

#include <QCryptographicHash>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include "update/releaseinfo.h"

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QProcess;

// 下载 → 校验 → 安装 一个升级包。
//
// **校验是两层，缺一不可**：
//   1. 边下载边算 SHA-256，跟服务端给的对比——防的是传输损坏；
//   2. 用**内置在客户端里的公钥**验 Ed25519 签名（签的是"版本号+平台+格式+
//      sha256"清单，格式见 server/releases/signing.py）——防的是被篡改。
//      服务端给的 sha256 本身是服务端说了算的，只有第 2 层才真正挡得住服务器
//      被攻破或者中间人（服务器现在只有 HTTP）。签名不过**绝不安装**。
//
// 内置公钥来自构建参数 TATOTERM_RELEASE_PUBKEY（见 CMakeLists.txt）。没配公钥
// 的构建不做程序内安装（isSupported() 返回 false），升级窗口退回"用浏览器
// 下载"——宁可麻烦一点，也不装一个没法验证来源的可执行文件。
class UpdateInstaller : public QObject
{
    Q_OBJECT

public:
    enum class State { Idle, Downloading, Verifying, Ready, Installing, Installed, Failed };
    Q_ENUM(State)

    explicit UpdateInstaller(const ReleaseInfo &info, QObject *parent = nullptr);
    ~UpdateInstaller() override;

    // 这份构建能不能在程序内完成升级：要有内置公钥，而且安装方式是 AppImage、
    // deb 或 Windows 安装器（开发构建、Windows 便携版不行）。
    static bool isSupported();
    // 内置的公钥（base64）。测试可以用 setPublicKeyForTesting() 换掉。
    static QString publicKey();
    static void setPublicKeyForTesting(const QString &base64);
    // deb 的安装命令。默认 pkexec apt-get install -y <文件>；测试替换成不需要
    // root 的命令。
    static void setDebInstallCommandForTesting(const QStringList &program);

    // 被签名的那段清单。**必须跟 server/releases/signing.py 的 manifest()、
    // packaging/release/sign-release.py 逐字节一致**。
    static QByteArray manifest(const QString &version, const QString &platform, const QString &packageFormat,
                               const QString &sha256Hex);
    static bool verifySignature(const QString &publicKeyBase64, const QByteArray &message,
                                const QString &signatureBase64);

    State state() const { return m_state; }
    QString errorString() const { return m_error; }
    QString downloadedPath() const { return m_finalPath; }
    // 装完之后该启动哪个程序（AppImage 是被替换的那个文件，deb 是 /usr/bin 下
    // 那个）。
    QString restartProgram() const { return m_restartProgram; }
    QStringList restartArguments() const { return m_restartArguments; }

    void startDownload();
    void cancel(); // 只在下载中有效；安装一旦开始不能取消
    void install();

signals:
    void stateChanged(UpdateInstaller::State state);
    void downloadProgress(qint64 received, qint64 total);

private:
    void setState(State state);
    void fail(const QString &message);
    void handleDownloadFinished();
    // 缓存里已经有这个版本的包：重新算哈希、重新验签，都过了就直接进入
    // "可以安装"，不再下载一遍（用户点了"稍后"再打开升级窗口的情况）。
    // 任何一项不过就删掉它、重新下载。
    bool reuseVerifiedDownload();
    void installAppImage();
    void installDeb();
    void installWindowsSetup();

    ReleaseInfo m_info;
    State m_state = State::Idle;
    QString m_error;
    QString m_partPath;
    QString m_finalPath;
    QString m_restartProgram;
    QStringList m_restartArguments;

    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QFile *m_file = nullptr;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    QProcess *m_process = nullptr;
};
