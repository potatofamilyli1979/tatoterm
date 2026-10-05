#pragma once

#include <QObject>
#include <QString>
#include <functional>

// 系统密钥链(Linux 的 Secret Service/KWallet、Windows 的凭据管理器，通过
// qtkeychain 统一接口)的薄封装。ConnectionProfile::credentialRef 存的就是这里
// 用的 key，profile 本身永远不直接存密码明文。
//
// 调用方：connectiondialog.cpp(密码认证时"保存到系统密钥链")；各协议客户端
// (SSH/RDP/SPICE/VNC)在建立连接前用 load()/loadSync() 取出密码传给协议库。
//
// **Linux 上后端是按桌面环境选的，换桌面会读不到旧密码**：qtkeychain 检测到
// KDE 就用 KWallet，其余桌面用 Secret Service(gnome-keyring 等)。用户从 GNOME
// 切到 KDE 之后，之前存在 gnome-keyring 里的密码在 KWallet 里并不存在，load()
// 会返回空——而调用方把"空密码"当成"没保存过密码"原样发给服务器，界面上只看到
// 一句笼统的"认证失败"(实测：切到 KDE 后所有 SSH 连接都认证失败)。
// 所以 load() 在当前后端读不到时，会直接用 DBus 问另外那个密钥库(Secret Service 与
// KWallet 两个方向都查)，读到就顺手写回当前后端(首次使用即完成迁移)，并记进日志。
class CredentialStore : public QObject
{
    Q_OBJECT

public:
    explicit CredentialStore(QObject *parent = nullptr);

    // 生成一个新的、随机的 credentialRef——ConnectionProfile 新建时如果要
    // 保存密码，用这个分配 key，而不是用 profile 名字/host 这种会变的值
    // (改名字/host 不该导致密钥链条目对不上)。
    static QString newCredentialRef();

    // 都是异步的(qtkeychain 底层是 job 队列)，callback 在 job 完成时于
    // Qt 事件循环里回调，不阻塞调用线程。
    void store(const QString &key, const QString &secret, std::function<void(bool ok, QString errorString)> callback);
    void load(const QString &key, std::function<void(bool ok, QString secret)> callback);
    void remove(const QString &key);

    // load() 的同步版本——SessionWindow::createSessionForProfile() 现在是
    // 一条同步调用链(建 SessionView 立刻返回，没有"异步建完再回填"这种
    // 结构)，SSH 密码认证要在这条链路中间就拿到密码传给 SshConnectParams，
    // 改成异步链会牵动 connectToProfile()/restoreSessions()/connectAgain()
    // 好几处调用方。本地系统密钥链访问不涉及网络，本来就是毫秒级，用一个
    // 内嵌的 QEventLoop 等 job 完成再返回，代价可以接受；跟数据库层
    // ProfileStore 的同步 API 是同一个道理。查不到/密钥链未解锁被拒绝等
    // 情况统一返回空字符串，调用方按"没有保存密码"处理，不单独报错。
    QString loadSync(const QString &key);

private:
    // 另一个密钥库里的直读兜底，见上面的说明：先 Secret Service 后 KWallet，两个方向
    // 都覆盖。读不到返回空字符串；非 Linux 构建里是永远返回空的桩。
    // source 回填读到密码的那个密钥库名字，只用于日志（日志写死成某一个的话，
    // 排查时会把来源看反——实测反方向那次就被写成了 Secret Service）。
    static QString readFromOtherKeychain(const QString &key, QString *source);
    static QString readFromSecretService(const QString &key);
    static QString readFromKWallet(const QString &key);

    // 固定的 service 名字空间——qtkeychain 的 service 参数用来在同一个
    // 系统密钥链里区分不同应用，所有 TatoTerm 的凭据都落在这一个 service
    // 下，靠 key(=credentialRef) 互相区分。
    static const QString kService;
};
