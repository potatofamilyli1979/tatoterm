#pragma once

#include <QObject>
#include <QString>
#include <functional>

// 系统密钥链(Linux libsecret / Windows Credential Manager，通过 qtkeychain
// 统一接口)的薄封装。ConnectionProfile::credentialRef 存的就是这里用的
// key，profile 本身永远不直接存密码明文。
//
// 调用方：connectiondialog.cpp(密码认证时"保存到系统密钥链")；
// RDP/SPICE/VNC 自己实现协议握手，直接调 load() 把密码传给对应协议库；
// SshSession 是 spawn 系统 `ssh` 命令接到 PTY 上(见 terminal/sshsession.h)，
// 不能像协议库那样直接把密码传参——改用 loadSync() + `sshpass -e`(通过
// 环境变量喂给子进程，见 sshsession.cpp)，系统没装 sshpass 时退回原来的
// "ssh 自己在终端里交互式询问"。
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
    // 固定的 service 名字空间——qtkeychain 的 service 参数用来在同一个
    // 系统密钥链里区分不同应用，所有 TatoTerm 的凭据都落在这一个 service
    // 下，靠 key(=credentialRef) 互相区分。
    static const QString kService;
};
