#pragma once

#include <QObject>
#include <QString>
#include <functional>

// 系统密钥链(Linux libsecret / Windows Credential Manager，通过 qtkeychain
// 统一接口)的薄封装。ConnectionProfile::credentialRef 存的就是这里用的
// key，profile 本身永远不直接存密码明文。
//
// 现在唯一的调用方是 connectiondialog.cpp(密码认证时"保存到系统密钥链"）。
// SSH 会话本身不走这个类——SshSession 是直接 spawn 系统 `ssh` 命令接到
// PTY 上(见 terminal/sshsession.h)，密码/私钥口令认证交给 ssh 自己在
// 终端里交互式询问，不需要(也没办法干净地)由程序主动把密码喂给一个
// 已经在跑的交互式子进程。RDP/SPICE/VNC(Phase 2-4)是我们自己实现协议
// 握手，到时候才会真正调 load() 把密码传给对应协议库——这里先把存取
// 这一层基础设施建好。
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

private:
    // 固定的 service 名字空间——qtkeychain 的 service 参数用来在同一个
    // 系统密钥链里区分不同应用，所有 TatoTerm 的凭据都落在这一个 service
    // 下，靠 key(=credentialRef) 互相区分。
    static const QString kService;
};
